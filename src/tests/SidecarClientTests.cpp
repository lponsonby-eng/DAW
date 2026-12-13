// The app's end of a sidecar link: start, token check, framing, failures, restart.
// A fake sidecar in a thread stands in for the Python one; the last tests use the real Claude
// sidecar in scripted mode (no API calls) when Python is available, and the real analysis
// sidecar when its venv is set up.

#include <catch2/catch_test_macros.hpp>

#include "claude/SidecarClient.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <mutex>
#include <thread>

using namespace livedaw;
using namespace livedaw::claude;
using nlohmann::json;
using Kind = SidecarEvent::Kind;

namespace
{
std::filesystem::path tempDir()
{
    auto d = std::filesystem::temp_directory_path() / "livedaw-sidecar-tests";
    std::filesystem::create_directories (d);
    return d;
}

const json configure = { { "type", "configure" }, { "model", "claude-opus-5-5" }, { "effort", "low" }, { "system", "sys" }, { "tools", json::array() } };

/** Plays the sidecar's part over a real local socket. */
class FakeSidecar final : public Launcher
{
public:
    using Handler = std::function<void (const json& line, net::Socket&)>;

    struct Shared
    {
        std::vector<json> received;
        std::mutex mutex;
        int starts = 0;
        bool wrongToken = false;
        bool neverConnect = false;
        Handler handler;
    };

    explicit FakeSidecar (std::shared_ptr<Shared> s) : shared (std::move (s)) {}
    ~FakeSidecar() override { stop(); }

    void start (int port, const std::filesystem::path& tokenFile) override
    {
        stop();
        ++shared->starts;
        alive = true;
        thread = std::thread ([this, port, tokenFile] {
            if (shared->neverConnect)
            {
                alive = false;  // as if the process exited at once
                return;
            }
            std::string token;
            std::ifstream (tokenFile) >> token;
            std::filesystem::remove (tokenFile);
            std::string error;
            {
                const std::lock_guard lock (socketMutex);
                socket = net::Socket::connectLocal (port, error);
            }
            if (shared->wrongToken)
                token = "not-the-token";
            socket.sendAll (json { { "type", "hello" }, { "version", 1 }, { "token", token } }.dump() + "\n");
            std::string buffer;
            char chunk[4096];
            while (! stopRequested)
            {
                if (! socket.waitReadable (50))
                    continue;  // as the client does: shutdown doesn't wake receive() on Windows
                const long n = socket.receive (chunk, sizeof chunk);
                if (n <= 0)
                    break;
                buffer.append (chunk, static_cast<std::size_t> (n));
                for (auto nl = buffer.find ('\n'); nl != std::string::npos; nl = buffer.find ('\n'))
                {
                    const auto line = json::parse (buffer.substr (0, nl));
                    buffer.erase (0, nl + 1);
                    {
                        const std::lock_guard lock (shared->mutex);
                        shared->received.push_back (line);
                    }
                    if (shared->handler)
                        shared->handler (line, socket);
                }
            }
            alive = false;
        });
    }

    bool isRunning() override { return alive; }

    void stop() noexcept override
    {
        stopRequested = true;
        {
            const std::lock_guard lock (socketMutex);
            socket.shutdown();
        }
        if (thread.joinable())
            thread.join();
        socket.close();
        alive = false;
        stopRequested = false;
    }

private:
    std::shared_ptr<Shared> shared;
    std::thread thread;
    std::mutex socketMutex;
    std::atomic<bool> stopRequested { false };
    net::Socket socket;
    std::atomic<bool> alive { false };
};

void sendLine (net::Socket& s, const json& j) { s.sendAll (j.dump() + "\n"); }

/** Answers each request with a little text and an end_turn message. */
void replyToRequests (const json& line, net::Socket& s)
{
    if (line["type"] != "request")
        return;
    const int id = line["id"];
    sendLine (s, { { "type", "text" }, { "id", id }, { "text", "Kick on " } });
    sendLine (s, { { "type", "text" }, { "id", id }, { "text", "every beat." } });
    sendLine (s, { { "type", "message" }, { "id", id },
                   { "message", { { "stop_reason", "end_turn" }, { "content", { { { "type", "text" }, { "text", "Kick on every beat." } } } } } } });
}

struct Rig
{
    std::shared_ptr<FakeSidecar::Shared> shared = std::make_shared<FakeSidecar::Shared>();
    SidecarClient client { std::make_unique<FakeSidecar> (shared), configure, tempDir() };
    std::vector<SidecarEvent> events;

    /** Polls until an event matches (or 10 s pass); keeps every event in `events`. */
    const SidecarEvent* waitFor (const std::function<bool (const SidecarEvent&)>& match)
    {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (10);
        while (std::chrono::steady_clock::now() < until)
        {
            SidecarEvent e;
            while (client.poll (e))
            {
                events.push_back (e);
                if (match (events.back()))
                    return &events.back();
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        return nullptr;
    }

    const SidecarEvent* waitForEnd (int id)
    {
        return waitFor ([id] (const SidecarEvent& e) { return e.id == id && (e.kind == Kind::message || e.kind == Kind::error); });
    }

    std::vector<json> received()
    {
        const std::lock_guard lock (shared->mutex);
        return shared->received;
    }
};
}

TEST_CASE ("the first request starts the sidecar, configures it, and streams the reply back", "[sidecar]")
{
    Rig rig;
    rig.shared->handler = replyToRequests;
    CHECK (rig.client.state() == SidecarState::stopped);
    const json messages = json::array ({ { { "role", "user" }, { "content", "kick on every beat" } } });
    const int id = rig.client.request (messages);  // returns at once
    // Starting is passed through, but the fake sidecar can connect and say hello before this
    // thread runs again, so the state may already be ready here: check the order of the state
    // events below rather than the state at this instant.
    CHECK (rig.client.state() != SidecarState::stopped);

    const auto* end = rig.waitForEnd (id);
    REQUIRE (end != nullptr);
    REQUIRE (end->kind == Kind::message);
    CHECK (end->message["stop_reason"] == "end_turn");
    CHECK (rig.client.state() == SidecarState::ready);
    std::vector<SidecarState> states;
    for (const auto& e : rig.events)
        if (e.kind == Kind::state)
            states.push_back (e.state);
    CHECK (states == std::vector<SidecarState> { SidecarState::starting, SidecarState::ready });

    std::string text;
    for (const auto& e : rig.events)
        if (e.kind == Kind::text)
            text += e.text;
    CHECK (text == "Kick on every beat.");

    const auto got = rig.received();
    REQUIRE (got.size() == 2);
    CHECK (got[0] == configure);
    CHECK ((got[1]["type"] == "request" && got[1]["id"] == id && got[1]["messages"] == messages));

    // A second request goes straight out on the open connection.
    const int id2 = rig.client.request (messages);
    CHECK (id2 != id);
    REQUIRE (rig.waitForEnd (id2) != nullptr);
    CHECK (rig.shared->starts == 1);
}

TEST_CASE ("a sidecar with the wrong token is dropped", "[sidecar]")
{
    Rig rig;
    rig.shared->wrongToken = true;
    rig.shared->handler = replyToRequests;
    const int id = rig.client.request (json::array());
    const auto* end = rig.waitForEnd (id);
    REQUIRE (end != nullptr);
    CHECK ((end->kind == Kind::error && end->errorKind == "sidecar"));
    CHECK (rig.waitFor ([] (const SidecarEvent& e) { return e.kind == Kind::state && e.state == SidecarState::failed; }) != nullptr);
    CHECK (rig.received().empty());  // it was never told anything
}

TEST_CASE ("a sidecar that exits while starting fails fast with a hint", "[sidecar]")
{
    Rig rig;
    rig.shared->neverConnect = true;
    const auto start = std::chrono::steady_clock::now();
    const int id = rig.client.request (json::array());
    const auto* end = rig.waitForEnd (id);
    REQUIRE (end != nullptr);
    CHECK (end->errorKind == "sidecar");
    CHECK (end->text.find ("sidecar/README.md") != std::string::npos);
    CHECK (std::chrono::steady_clock::now() - start < std::chrono::seconds (3));
}

TEST_CASE ("lines split across reads and joined in one read are both handled", "[sidecar]")
{
    Rig rig;
    rig.shared->handler = [] (const json& line, net::Socket& s) {
        if (line["type"] != "request")
            return;
        const int id = line["id"];
        const auto a = json { { "type", "text" }, { "id", id }, { "text", "one" } }.dump() + "\n";
        const auto b = json { { "type", "text" }, { "id", id }, { "text", "two" } }.dump() + "\n";
        const auto c = json { { "type", "message" }, { "id", id }, { "message", { { "stop_reason", "end_turn" }, { "content", json::array() } } } }.dump() + "\n";
        s.sendAll (a.substr (0, 5));
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
        s.sendAll (a.substr (5) + b + c.substr (0, 10));
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
        s.sendAll (c.substr (10));
    };
    const int id = rig.client.request (json::array());
    REQUIRE (rig.waitForEnd (id) != nullptr);
    std::vector<std::string> texts;
    for (const auto& e : rig.events)
        if (e.kind == Kind::text)
            texts.push_back (e.text);
    CHECK (texts == std::vector<std::string> { "one", "two" });
}

TEST_CASE ("if the sidecar dies mid-reply the request fails, and the next one starts it again", "[sidecar]")
{
    Rig rig;
    rig.shared->handler = [] (const json& line, net::Socket& s) {
        if (line["type"] == "request")
        {
            sendLine (s, { { "type", "text" }, { "id", line["id"] }, { "text", "Kick" } });
            s.shutdown();  // crash
        }
    };
    const int id = rig.client.request (json::array());
    const auto* end = rig.waitForEnd (id);
    REQUIRE (end != nullptr);
    CHECK ((end->kind == Kind::error && end->errorKind == "sidecar"));
    REQUIRE (rig.waitFor ([] (const SidecarEvent& e) { return e.kind == Kind::state && e.state == SidecarState::stopped; }) != nullptr);

    rig.shared->handler = replyToRequests;
    const int id2 = rig.client.request (json::array());
    const auto* end2 = rig.waitForEnd (id2);
    REQUIRE (end2 != nullptr);
    CHECK (end2->kind == Kind::message);
    CHECK (rig.shared->starts == 2);
}

TEST_CASE ("cancel goes to the sidecar; stop ends what's in flight", "[sidecar]")
{
    Rig rig;
    rig.shared->handler = [] (const json& line, net::Socket& s) {
        if (line["type"] == "cancel")
            sendLine (s, { { "type", "error" }, { "id", line["id"] }, { "kind", "cancelled" }, { "message", "Stopped." }, { "retryable", false } });
        // requests are never answered
    };
    const int id = rig.client.request (json::array());
    REQUIRE (rig.waitFor ([] (const SidecarEvent& e) { return e.kind == Kind::state && e.state == SidecarState::ready; }) != nullptr);
    rig.client.cancel (id);
    const auto* end = rig.waitForEnd (id);
    REQUIRE (end != nullptr);
    CHECK (end->errorKind == "cancelled");

    const int id2 = rig.client.request (json::array());
    rig.client.stop();
    const auto* end2 = rig.waitForEnd (id2);
    REQUIRE (end2 != nullptr);
    CHECK (end2->errorKind == "cancelled");
    CHECK (rig.client.state() == SidecarState::stopped);
}

TEST_CASE ("stale replies for finished requests are ignored", "[sidecar]")
{
    Rig rig;
    rig.shared->handler = [] (const json& line, net::Socket& s) {
        if (line["type"] != "request")
            return;
        const int id = line["id"];
        sendLine (s, { { "type", "error" }, { "id", id }, { "kind", "connection" }, { "message", "Lost the connection" }, { "retryable", true } });
        sendLine (s, { { "type", "text" }, { "id", id }, { "text", "late" } });
        sendLine (s, { { "type", "message" }, { "id", id }, { "message", { { "stop_reason", "end_turn" } } } });
        sendLine (s, { { "type", "something-new" } });
    };
    const int id = rig.client.request (json::array());
    const auto* end = rig.waitForEnd (id);
    REQUIRE (end != nullptr);
    CHECK ((end->errorKind == "connection" && end->retryable));
    std::this_thread::sleep_for (std::chrono::milliseconds (100));
    SidecarEvent e;
    while (rig.client.poll (e))
        CHECK (e.kind == Kind::state);
}

/** Polls until request `id` ends (or `seconds` pass). */
SidecarEvent waitForEnd (SidecarClient& client, int id, int seconds = 10)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (seconds);
    while (std::chrono::steady_clock::now() < until)
    {
        SidecarEvent e;
        while (client.poll (e))
            if (e.id == id && (e.kind == Kind::message || e.kind == Kind::error))
                return e;
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    }
    return {};
}

const SidecarInfo analysisInfo { "analysis sidecar", "Set up analysis/.venv.", "livedaw-analysis" };

TEST_CASE ("any request body can be sent, and configure is optional", "[sidecar]")
{
    auto shared = std::make_shared<FakeSidecar::Shared>();
    shared->handler = [] (const json& line, net::Socket& s) {
        if (line["type"] == "request")
            sendLine (s, { { "type", "message" }, { "id", line["id"] }, { "message", { { "matches", json::array() } } } });
    };
    SidecarClient client (std::make_unique<FakeSidecar> (shared), nullptr, tempDir(), analysisInfo);
    json body = json::object();
    body["op"] = "match";
    body["file"] = "C:/songs/bass.wav";
    body["count"] = 5;
    body["type"] = "something else";  // replaced
    const int id = client.send (body);

    const auto end = waitForEnd (client, id);
    REQUIRE (end.kind == Kind::message);
    CHECK (end.message["matches"] == json::array());
    const std::lock_guard lock (shared->mutex);
    REQUIRE (shared->received.size() == 1);  // no configure
    CHECK (shared->received[0] == json { { "type", "request" }, { "id", id }, { "op", "match" }, { "file", "C:/songs/bass.wav" }, { "count", 5 } });
}

TEST_CASE ("failure messages name the sidecar and say how to set it up", "[sidecar]")
{
    auto shared = std::make_shared<FakeSidecar::Shared>();
    shared->neverConnect = true;
    SidecarClient client (std::make_unique<FakeSidecar> (shared), nullptr, tempDir(), analysisInfo);
    const auto end = waitForEnd (client, client.send (json::object()));
    REQUIRE (end.kind == Kind::error);
    CHECK (end.errorKind == "sidecar");
    CHECK (end.text == "The analysis sidecar exited while starting. Set up analysis/.venv.");
}

#ifdef LIVEDAW_ANALYSIS_PYTHON
TEST_CASE ("end to end with the real analysis sidecar", "[sidecar][python]")
{
    // A 1 s saw at A2, as a 16-bit WAV.
    const auto wav = tempDir() / "saw.wav";
    {
        constexpr std::uint32_t sr = 44100, n = sr;
        std::ofstream out (wav, std::ios::binary | std::ios::trunc);
        const auto put32 = [&out] (std::uint32_t v) { out.write (reinterpret_cast<const char*> (&v), 4); };
        const auto put16 = [&out] (std::uint16_t v) { out.write (reinterpret_cast<const char*> (&v), 2); };
        out << "RIFF";
        put32 (36 + n * 2);
        out << "WAVEfmt ";
        put32 (16); put16 (1); put16 (1); put32 (sr); put32 (sr * 2); put16 (2); put16 (16);
        out << "data";
        put32 (n * 2);
        for (std::uint32_t i = 0; i < n; ++i)
        {
            const double phase = std::fmod (110.0 * i / sr, 1.0);
            put16 (static_cast<std::uint16_t> (static_cast<std::int16_t> ((phase * 2.0 - 1.0) * 8000)));
        }
    }
    const std::string runPy = std::string (LIVEDAW_ANALYSIS_DIR) + "/run.py";
    SidecarClient client (std::make_unique<ProcessLauncher> (std::vector<std::string> { LIVEDAW_ANALYSIS_PYTHON, runPy }), nullptr, tempDir(), analysisInfo);
    json body = json::object();
    body["op"] = "match";
    body["file"] = wav.string();
    body["count"] = 3;
    const auto end = waitForEnd (client, client.send (body), 60);
    INFO (end.text);
    REQUIRE (end.kind == Kind::message);
    CHECK (end.message["query"]["soundingNote"] == 45);
    CHECK (end.message["matches"].size() == 3);
    client.stop();
}
#endif

#ifdef LIVEDAW_PYTHON
TEST_CASE ("end to end with the real sidecar in scripted mode (no API calls)", "[sidecar][python]")
{
    const auto script = tempDir() / "script.json";
    {
        std::ofstream out (script, std::ios::binary | std::ios::trunc);
        out << json { { "replies", { { { "content", { { { "type", "text" }, { "text", "Tempo is now 124." } } } }, { "stop_reason", "end_turn" } } } } }.dump();
    }
    const std::string runPy = std::string (LIVEDAW_SIDECAR_DIR) + "/run.py";
    SidecarClient client (std::make_unique<ProcessLauncher> (std::vector<std::string> { LIVEDAW_PYTHON, runPy, "--script", script.string() }),
                          configure, tempDir());
    const int id = client.request (json::array ({ { { "role", "user" }, { "content", "124 bpm" } } }));

    std::string text;
    const SidecarEvent* end = nullptr;
    std::vector<SidecarEvent> events;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (30);
    while (end == nullptr && std::chrono::steady_clock::now() < until)
    {
        SidecarEvent e;
        while (end == nullptr && client.poll (e))
        {
            events.push_back (e);
            if (e.kind == Kind::text)
                text += e.text;
            if (e.id == id && (e.kind == Kind::message || e.kind == Kind::error))
                end = &events.back();
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
    }
    REQUIRE (end != nullptr);
    INFO (end->text);
    REQUIRE (end->kind == Kind::message);
    CHECK (end->message["stop_reason"] == "end_turn");
    CHECK (text == "Tempo is now 124.");
    client.stop();
}
#endif
