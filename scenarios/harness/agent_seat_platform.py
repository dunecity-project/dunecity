"""What the agent harness does differently on Windows: file locks, process groups, finding commands and long prompts.

macOS and Linux lock with flock and end a process group with SIGTERM, then SIGKILL. Windows has
neither: it locks a byte with msvcrt.locking and ends a process tree with taskkill, which cannot ask
politely, so a request to stop ends the tree at once. Windows also caps a command line at 32,767
characters (and .cmd launchers at 8,191) and Linux one argument at 131,072 bytes, so long CLI prompts
move to a file and standard input.
"""
import contextlib
import errno
import os
from pathlib import Path
import shlex
import shutil
import subprocess

WINDOWS = os.name == 'nt'

# Popen arguments for a child that gets its own process group, so end() reaches what it starts too.
NEW_GROUP = (dict(creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW) if WINDOWS
             else dict(start_new_session=True))
ARGUMENT_BYTES = 100_000  # The longest argument of a command, well under what Linux takes.
# The same for a child that outlives this process and the game (Windows: outside the game's job).
DETACHED = dict(creationflags=NEW_GROUP['creationflags'] | subprocess.CREATE_BREAKAWAY_FROM_JOB) if WINDOWS else NEW_GROUP


def lock(handle):
    """Block until this process holds the exclusive lock of an open file (a file object or descriptor).
    Closing the file releases it."""
    descriptor = handle if isinstance(handle, int) else handle.fileno()
    if not WINDOWS:
        import fcntl
        fcntl.flock(descriptor, fcntl.LOCK_EX)
        return
    import msvcrt
    os.lseek(descriptor, 0, os.SEEK_SET)  # The lock covers the first byte, whatever the file holds.
    while True:
        try:
            msvcrt.locking(descriptor, msvcrt.LK_LOCK, 1)
            return
        except OSError as error:
            if error.errno not in (errno.EACCES, errno.EDEADLK):
                raise
            # LK_LOCK gives up after ten seconds; the other holder may hold it longer.


def try_lock(handle):
    """lock() without waiting: False while another process holds it."""
    try:
        if not WINDOWS:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        else:
            import msvcrt
            os.lseek(handle.fileno(), 0, os.SEEK_SET)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
    except OSError:
        return False
    return True


def end(process, force=False):
    """Stop a process started with NEW_GROUP and everything it started: SIGTERM to its group, or
    SIGKILL with force. Windows ends the whole tree either way. A group that has gone is no error."""
    if WINDOWS:
        if process.poll() is None:
            taskkill = os.path.join(os.environ.get('SystemRoot', r'C:\Windows'), 'System32', 'taskkill.exe')
            subprocess.run([taskkill, '/T', '/F', '/PID', str(process.pid)], stdin=subprocess.DEVNULL,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           creationflags=subprocess.CREATE_NO_WINDOW)
        return
    import signal
    try:
        os.killpg(process.pid, signal.SIGKILL if force else signal.SIGTERM)
    except (ProcessLookupError, PermissionError):
        pass


def split(text):
    """The words of a command line someone typed. On Windows a backslash is part of a path, not an escape."""
    words = shlex.shlex(text, posix=True)
    words.whitespace_split, words.commenters = True, ''
    if WINDOWS:
        words.escape = ''
    return list(words)


def command(words):
    """A command line Popen can start: on Windows the program resolves through PATH and PATHEXT, so the
    .cmd launchers npm installs (claude.cmd, codex.cmd) start as well."""
    if WINDOWS and words:
        found = shutil.which(words[0])
        if found:
            return [found, *words[1:]]
    return list(words)


@contextlib.contextmanager
def long_arguments(engine, words, stdin, system_path, *, windows=None):
    """Keep long prompts off the command line: all of them on Windows (CreateProcessW caps it at 32,767 chars
    and .cmd launchers at 8,191), elsewhere those of ARGUMENT_BYTES or more.

    For claude, moves --system-prompt text into system_path (--system-prompt-file) and moves the
    trailing prompt onto stdin. For codex, replaces the trailing prompt with '-' and moves it onto
    stdin. Removes any temporary system-prompt file when the block exits.
    """
    short = not (WINDOWS if windows is None else windows) and all(len(word.encode()) < ARGUMENT_BYTES for word in words)
    if short or stdin is not None or len(words) < 2:
        yield list(words), stdin
        return
    call = list(words)
    written = None
    try:
        if engine == 'claude':
            for index in range(len(call) - 1):
                if call[index] == '--system-prompt':
                    written = Path(system_path)
                    written.parent.mkdir(parents=True, exist_ok=True)
                    written.write_text(call[index + 1], encoding='utf-8')
                    call[index:index + 2] = ['--system-prompt-file', str(written)]
                    break
            prompt = call.pop()
            yield call, prompt
        elif engine == 'codex':
            prompt = call.pop()
            call.append('-')
            yield call, prompt
        else:
            yield call, stdin
    finally:
        if written is not None:
            with contextlib.suppress(OSError):
                written.unlink()
