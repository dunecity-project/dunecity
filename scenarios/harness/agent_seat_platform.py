"""What the agent harness does differently on Windows: file locks, process groups and finding commands.

macOS and Linux lock with flock and end a process group with SIGTERM, then SIGKILL. Windows has
neither: it locks a byte with msvcrt.locking and ends a process tree with taskkill, which cannot ask
politely, so a request to stop ends the tree at once.
"""
import errno
import os
import shutil
import subprocess

WINDOWS = os.name == 'nt'

# Popen arguments for a child that gets its own process group, so end() reaches what it starts too.
NEW_GROUP = (dict(creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW) if WINDOWS
             else dict(start_new_session=True))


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


def command(words):
    """A command line Popen can start: on Windows the program resolves through PATH and PATHEXT, so the
    .cmd launchers npm installs (claude.cmd, codex.cmd) start as well."""
    if WINDOWS and words:
        found = shutil.which(words[0])
        if found:
            return [found, *words[1:]]
    return list(words)
