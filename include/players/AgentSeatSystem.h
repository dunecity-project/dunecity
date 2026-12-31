// What the agent seat needs from the operating system, on Windows, macOS and Linux: a child process
// (the Python bridge or one harness command) and the loopback connection the bridge plays over.
// The frame loop never waits on either: every call here returns at once.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace AgentSeat::System {

/// Changes to the game's own environment for a child: `set` NAME=value pairs (Windows compares
/// names without case), then `remove` names.
struct Environment {
    std::vector<std::pair<std::string, std::string>> set;
    std::vector<std::string> remove;
};

/// A child process in its own process group (Windows: its own job), so stopping it stops what it
/// started too. Call stopLater() to arrange cleanup away from the frame loop.
class Process {
public:
    Process() = default;
    Process(Process&& other) noexcept;
    Process& operator=(Process&& other) noexcept;
    ~Process();
    /// Starts argv[0], a path (PATH is not searched), in `directory` (empty: the game's). Its stdin
    /// holds `input` and then ends; that must fit a pipe's buffer. With `log` set, stdout and stderr
    /// append to that file; otherwise both are captured for read(). Throws std::runtime_error.
    static Process start(const std::vector<std::string>& argv, const Environment& environment,
                         const std::string& directory, const std::string& input, const std::string& log);
    /// True once the process exited; reaps it without blocking.
    bool exited();
    /// Once exited(): its exit code, or -1 when a signal ended it.
    int exitCode() const { return code; }
    /// Once exited(): "exited with status N" or "was stopped by signal N".
    std::string ending() const;
    /// Appends what captured stdout (1) or stderr (2) holds; false once that output ended.
    bool read(int stream, std::string& text);
    void closeOutputs();
    /// Off the frame loop: when the process still runs after `askAfterMs` it is asked to stop
    /// (SIGTERM to its group; Windows has no such request), after `killAfterMs` its group or job is
    /// killed. Takes the process.
    void stopLater(int askAfterMs, int killAfterMs);
private:
    void release();
    std::intptr_t process = -1;     // POSIX pid, Windows process handle
    std::intptr_t job = -1;         // Windows job handle
    std::intptr_t outputs[2] = {-1, -1};
    bool done = false;
    int code = -1, signal = 0;
};

/// Hands the keyboard and the front of the screen from this game to the window of another process, the
/// match a person asked to watch; when they are busy in another program it stays where it is. False: it has
/// no window yet, ask again. Linux leaves this to the window itself.
bool bringToFront(int pid);

/// The game's end of one bridge connection: a TCP listener on 127.0.0.1 that accepts the first
/// client whose first line is token(), then reads and writes it without blocking.
class Channel {
public:
    Channel();
    ~Channel();
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    int port() const { return listeningPort; }
    /// The secret the bridge sends first (it gets it in its environment, not its arguments).
    const std::string& token() const { return secret; }
    /// True once a client sent the token.
    bool connected() const { return verified; }
    /// Accepts the bridge if it has not connected yet and appends what it sent to `inbox`.
    /// False once the connection closed.
    bool receive(std::string& inbox);
    /// Sends what the connection takes now from the front of `outbox`, nothing before the bridge
    /// connected. False once the connection closed.
    bool send(std::string& outbox);
private:
    void closePeer();
    std::intptr_t listener = -1, peer = -1;
    int listeningPort = 0;
    bool verified = false, closed = false;
    std::string secret, greeting;
};

} // namespace AgentSeat::System
