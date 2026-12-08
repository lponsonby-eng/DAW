#include "claude/SidecarClient.h"

#include <chrono>
#include <fstream>
#include <random>
#include <stdexcept>

namespace livedaw::claude
{
using nlohmann::json;

void ProcessLauncher::start (int port, const std::filesystem::path& tokenFile)
{
    if (commandLine.empty())
        throw std::runtime_error ("no command to start the sidecar with");
    std::vector<std::string> args (commandLine.begin() + 1, commandLine.end());
    args.insert (args.end(), { "--port", std::to_string (port), "--token-file", tokenFile.string() });
    process.start (commandLine.front(), args);
}

namespace
{
    std::string randomHex (int bytes)
    {
        std::random_device rd;
        static constexpr char digits[] = "0123456789abcdef";
        std::string out;
        for (int i = 0; i < bytes; ++i)
        {
            const auto b = rd() & 0xFFu;
            out.push_back (digits[b >> 4]);
            out.push_back (digits[b & 0xFu]);
        }
        return out;
    }

    /** Readable by this user only (the temp folder is per user on Windows anyway). */
    bool writeTokenFile (const std::filesystem::path& file, const std::string& token)
    {
        namespace fs = std::filesystem;
        {
            std::ofstream create (file, std::ios::binary | std::ios::trunc);
            if (! create)
                return false;
        }
        std::error_code ec;
        fs::permissions (file, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
        std::ofstream out (file, std::ios::binary | std::ios::trunc);
        out << token;
        return static_cast<bool> (out.flush());
    }

}

SidecarClient::SidecarClient (std::unique_ptr<Launcher> l, json configure, std::filesystem::path temp, SidecarInfo i)
    : launcher (std::move (l)), configureMessage (std::move (configure)), tempDir (std::move (temp)), info (std::move (i))
{
}

SidecarClient::~SidecarClient() { stop(); }

int SidecarClient::request (const json& messages)
{
    json body = json::object();
    body["messages"] = messages;
    return send (std::move (body));
}

int SidecarClient::send (json body)
{
    if (! body.is_object())
        body = json::object();
    int id = 0;
    {
        const std::lock_guard lock (mutex);
        id = ++nextId;
        inFlight.insert (id);
        body["type"] = "request";
        body["id"] = id;
        auto line = body.dump() + "\n";
        if (connected && connection != nullptr)
            connection->sendAll (line);  // a failure shows up as the connection closing
        else
            outbox.emplace_back (id, std::move (line));
    }
    ensureRunning();
    return id;
}

void SidecarClient::cancel (int id)
{
    const std::lock_guard lock (mutex);
    if (inFlight.count (id) == 0)
        return;
    if (connected && connection != nullptr)
    {
        connection->sendAll (json { { "type", "cancel" }, { "id", id } }.dump() + "\n");
        return;
    }
    // Not sent yet: drop it here.
    std::erase_if (outbox, [id] (const auto& o) { return o.first == id; });
    inFlight.erase (id);
    SidecarEvent e;
    e.kind = SidecarEvent::Kind::error;
    e.id = id;
    e.errorKind = "cancelled";
    e.text = "Stopped.";
    events.push_back (std::move (e));
}

void SidecarClient::ensureRunning()
{
    const auto s = currentState.load();
    if (s == SidecarState::starting || s == SidecarState::ready)
        return;
    if (worker.joinable())
        worker.join();  // it has finished (stopped or failed)
    stopping = false;
    setState (SidecarState::starting);
    worker = std::thread ([this] { run(); });
}

void SidecarClient::stop()
{
    stopping = true;
    {
        const std::lock_guard lock (mutex);
        if (listener != nullptr)
            listener->shutdown();
        if (connection != nullptr)
            connection->shutdown();
    }
    if (worker.joinable())
        worker.join();
    launcher->stop();
    {
        const std::lock_guard lock (mutex);
        outbox.clear();
    }
    if (currentState.load() != SidecarState::stopped)
        setState (SidecarState::stopped);
}

bool SidecarClient::poll (SidecarEvent& e)
{
    const std::lock_guard lock (mutex);
    if (events.empty())
        return false;
    e = std::move (events.front());
    events.pop_front();
    return true;
}

void SidecarClient::push (SidecarEvent e)
{
    const std::lock_guard lock (mutex);
    events.push_back (std::move (e));
}

void SidecarClient::setState (SidecarState s, const std::string& why)
{
    currentState = s;
    SidecarEvent e;
    e.kind = SidecarEvent::Kind::state;
    e.state = s;
    e.text = why;
    push (std::move (e));
}

void SidecarClient::failInFlight (const std::string& kind, const std::string& why)
{
    const std::lock_guard lock (mutex);
    for (const int id : inFlight)
    {
        SidecarEvent e;
        e.kind = SidecarEvent::Kind::error;
        e.id = id;
        e.errorKind = kind;
        e.text = why;
        events.push_back (std::move (e));
    }
    inFlight.clear();
    outbox.clear();
}

void SidecarClient::run()
{
    const auto finish = [this] (SidecarState s, const std::string& why) {
        launcher->stop();
        if (stopping)
            failInFlight ("cancelled", "Stopped.");
        else
            failInFlight ("sidecar", why);
        setState (s, why);
    };

    std::string error;
    int port = 0;
    net::Socket listen = net::Socket::listenLocal (port, error);
    if (! listen.valid())
        return finish (SidecarState::failed, "Couldn't open a local port for the " + info.name + ": " + error);

    expectedToken = randomHex (32);
    greeted = false;
    const auto tokenFile = tempDir / (info.tokenPrefix + "-" + randomHex (8) + ".token");
    if (! writeTokenFile (tokenFile, expectedToken))
        return finish (SidecarState::failed, "Couldn't write " + tokenFile.string());

    const auto removeTokenFile = [&tokenFile] {
        std::error_code ec;
        std::filesystem::remove (tokenFile, ec);  // the sidecar normally deletes it after reading
    };

    try
    {
        launcher->start (port, tokenFile);
    }
    catch (const std::exception& e)
    {
        removeTokenFile();
        return finish (SidecarState::failed, "Couldn't start the " + info.name + ": " + e.what());
    }

    {
        const std::lock_guard lock (mutex);
        listener = &listen;
    }
    net::Socket conn;
    std::string why;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (startTimeoutMs);
    while (! stopping)
    {
        conn = listen.accept (100);
        if (conn.valid())
            break;
        if (! launcher->isRunning())
        {
            why = "The " + info.name + " exited while starting. " + info.setupHint;
            break;
        }
        if (std::chrono::steady_clock::now() > deadline)
        {
            why = "The " + info.name + " didn't connect within " + std::to_string (startTimeoutMs / 1000) + " s.";
            break;
        }
    }
    {
        const std::lock_guard lock (mutex);
        listener = nullptr;
    }
    listen.close();
    removeTokenFile();
    if (! conn.valid())
        return finish (SidecarState::failed, stopping ? std::string ("Stopped.") : why);

    {
        const std::lock_guard lock (mutex);
        connection = &conn;
    }
    if (! stopping)
        readLoop (conn);
    const bool wasReady = greeted;
    {
        const std::lock_guard lock (mutex);
        connection = nullptr;
        connected = false;
    }
    conn.close();
    if (wasReady)
        finish (SidecarState::stopped, "The " + info.name + " stopped.");
    else
        finish (SidecarState::failed, "The " + info.name + " didn't identify itself.");
}

void SidecarClient::readLoop (net::Socket& conn)
{
    static constexpr std::size_t maxLine = 64u << 20;
    std::string buffer;
    std::vector<char> chunk (64 * 1024);
    while (! stopping)
    {
        if (! conn.waitReadable (100))
            continue;  // check stopping: on Windows, stop()'s shutdown doesn't wake receive()
        const long n = conn.receive (chunk.data(), chunk.size());
        if (n <= 0)
            return;
        buffer.append (chunk.data(), static_cast<std::size_t> (n));
        std::size_t start = 0;
        for (auto nl = buffer.find ('\n', start); nl != std::string::npos; nl = buffer.find ('\n', start))
        {
            const auto line = buffer.substr (start, nl - start);
            start = nl + 1;
            if (! handleLine (line))
                return;
        }
        buffer.erase (0, start);
        if (buffer.size() > maxLine)
            return;
    }
}

bool SidecarClient::handleLine (const std::string& line)
{
    if (line.find_first_not_of (" \t\r") == std::string::npos)
        return true;
    const auto m = json::parse (line, nullptr, false);
    if (! m.is_object())
        return greeted;  // garbage before hello: not our sidecar
    const auto type = m.value ("type", std::string());

    if (! greeted)
    {
        if (type != "hello" || m.value ("version", 0) != protocolVersion || m.value ("token", std::string()) != expectedToken)
            return false;
        greeted = true;
        const std::lock_guard lock (mutex);
        connected = true;
        if (! configureMessage.is_null())
            connection->sendAll (configureMessage.dump() + "\n");
        for (auto& [id, request] : outbox)
            connection->sendAll (request);
        outbox.clear();
        currentState = SidecarState::ready;
        SidecarEvent e;
        e.kind = SidecarEvent::Kind::state;
        e.state = SidecarState::ready;
        events.push_back (std::move (e));
        return true;
    }

    SidecarEvent e;
    e.id = m.contains ("id") && m["id"].is_number_integer() ? m["id"].get<int>() : 0;
    if (type == "text")
    {
        e.kind = SidecarEvent::Kind::text;
        e.text = m.value ("text", std::string());
    }
    else if (type == "message" && m.contains ("message") && m["message"].is_object())
    {
        e.kind = SidecarEvent::Kind::message;
        e.message = m["message"];
    }
    else if (type == "error")
    {
        e.kind = SidecarEvent::Kind::error;
        e.errorKind = m.value ("kind", std::string ("internal"));
        e.text = m.value ("message", std::string ("Unknown error"));
        e.retryable = m.value ("retryable", false);
    }
    else
    {
        return true;  // something newer than us: ignore it
    }

    const std::lock_guard lock (mutex);
    if (e.kind != SidecarEvent::Kind::text)
    {
        // Each request ends with one message or error; anything after that is stale.
        if (inFlight.erase (e.id) == 0 && e.id != 0)
            return true;
    }
    else if (inFlight.count (e.id) == 0)
    {
        return true;
    }
    events.push_back (std::move (e));
    return true;
}
}
