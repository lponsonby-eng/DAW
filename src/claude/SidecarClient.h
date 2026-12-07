#pragma once

#include "claude/LocalSocket.h"
#include "plugins/ChildProcess.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace livedaw::claude
{
/** Starts the sidecar so it connects back to the app. Swappable so tests can stand in for it. */
class Launcher
{
public:
    virtual ~Launcher() = default;
    /** Throws std::runtime_error if it can't be started. */
    virtual void start (int port, const std::filesystem::path& tokenFile) = 0;
    virtual bool isRunning() = 0;
    virtual void stop() noexcept = 0;
};

/** Runs command + "--port N --token-file F", e.g. { python, ".../sidecar/run.py" }. */
class ProcessLauncher final : public Launcher
{
public:
    explicit ProcessLauncher (std::vector<std::string> command) : commandLine (std::move (command)) {}
    void start (int port, const std::filesystem::path& tokenFile) override;
    bool isRunning() override { return process.isRunning(); }
    void stop() noexcept override { process.kill(); }

private:
    std::vector<std::string> commandLine;
    ChildProcess process;
};

enum class SidecarState { stopped, starting, ready, failed };

struct SidecarEvent
{
    enum class Kind { state, text, message, error };
    Kind kind = Kind::state;
    int id = 0;                 // text, message, error: the request
    std::string text;           // text: the next piece of reply; error, failed state: what went wrong
    nlohmann::json message;     // message: the whole reply (content, stop_reason, usage...)
    std::string errorKind;      // error: auth, rate-limit, connection, api, cancelled, bad-tool-input, internal, sidecar
    bool retryable = false;     // error
    SidecarState state = SidecarState::stopped;  // state
};

/** Which sidecar this is, for the messages the musician sees. */
struct SidecarInfo
{
    std::string name = "Claude sidecar";  // "The Claude sidecar stopped."
    std::string setupHint = "Is Python 3.11 with the sidecar's requirements installed? See sidecar/README.md.";
    std::string tokenPrefix = "livedaw-claude";
};

/**
 * The app's end of the link to a Python sidecar: the Claude sidecar (docs/phase6-claude-panel.md,
 * Wire protocol) or the analysis sidecar (docs/phase7-sound-match.md), which share a protocol.
 *
 * request() and cancel() are called on the message thread and never wait: the sidecar is started,
 * connected and read on a background thread, and everything it says comes back through poll().
 * The first request starts the sidecar; if it dies, the next request starts it again.
 * Each request ends with exactly one message or error event.
 */
class SidecarClient
{
public:
    static constexpr int protocolVersion = 1;
    static constexpr int startTimeoutMs = 20000;

    /** configure: the "configure" message (model, effort, system, tools), sent after hello; null
        sends none. tempDir: where the one-time token file goes. */
    SidecarClient (std::unique_ptr<Launcher>, nlohmann::json configure, std::filesystem::path tempDir, SidecarInfo = {});
    ~SidecarClient();

    /** Sends a request; returns its id. body: an object, sent with "type":"request" and "id" added
        (e.g. {"op":"match","file":...}). */
    int send (nlohmann::json body);
    /** Sends a conversation to Claude: send ({"messages": messages}). */
    int request (const nlohmann::json& messages);
    void cancel (int id);
    /** Stops the sidecar; requests in flight end with an error. */
    void stop();

    /** Message thread: the next event, if any. */
    bool poll (SidecarEvent&);
    SidecarState state() const noexcept { return currentState.load(); }

    SidecarClient (const SidecarClient&) = delete;
    SidecarClient& operator= (const SidecarClient&) = delete;

private:
    void ensureRunning();
    void run();
    void readLoop (net::Socket& connection);
    bool handleLine (const std::string& line);  // false: drop the connection
    void send (const std::string& line);
    void push (SidecarEvent);
    void setState (SidecarState, const std::string& why = {});
    void failInFlight (const std::string& kind, const std::string& why);

    std::unique_ptr<Launcher> launcher;
    const nlohmann::json configureMessage;
    const std::filesystem::path tempDir;
    const SidecarInfo info;

    std::mutex mutex;  // guards everything below, and writes to the connection
    std::deque<SidecarEvent> events;
    std::vector<std::pair<int, std::string>> outbox;  // requests waiting for the connection, by id
    std::set<int> inFlight;
    net::Socket* connection = nullptr;  // owned by run(); set while connected
    net::Socket* listener = nullptr;    // owned by run(); set while waiting for the sidecar
    bool connected = false;
    bool greeted = false;      // worker thread only
    std::string expectedToken; // worker thread only

    std::thread worker;
    std::atomic<bool> stopping { false };
    std::atomic<SidecarState> currentState { SidecarState::stopped };
    int nextId = 0;
};
}
