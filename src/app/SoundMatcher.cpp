#include "app/SoundMatcher.h"

#include "app/FindPython.h"
#include "plugins/Presets.h"

namespace livedaw
{
namespace
{
    juce::File appFolder() { return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory(); }

    juce::String analysisPython (const juce::String& configured)
    {
        if (configured.isNotEmpty())
            return configured;
        const auto venv = appFolder().getChildFile ("analysis").getChildFile (".venv");
        for (const auto& f : { venv.getChildFile ("Scripts").getChildFile ("python.exe"), venv.getChildFile ("bin").getChildFile ("python") })
            if (f.existsAsFile())
                return f.getFullPathName();
        return findPython ({});
    }
}

SoundMatcher::SoundMatcher (juce::PropertiesFile& settings)
{
    const auto python = analysisPython (settings.getValue ("analysisPython"));
    const auto runPy = appFolder().getChildFile ("analysis").getChildFile ("run.py");
    if (python.isEmpty())
        setupProblem = "Python 3.11 wasn't found. Install it with analysis/requirements.txt, or set analysisPython in the settings file.";
    else if (! runPy.existsAsFile())
        setupProblem = "The analysis sidecar isn't next to the app (" + runPy.getFullPathName() + ").";

    const std::vector<std::string> command { python.toStdString(), runPy.getFullPathName().toStdString() };
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getFullPathName().toStdString();
    client = std::make_unique<claude::SidecarClient> (
        std::make_unique<claude::ProcessLauncher> (command), nullptr, temp,
        claude::SidecarInfo { "analysis sidecar",
                              "Is Python 3.11 with analysis/requirements.txt (numpy, librosa) installed? Set analysisPython in the settings file to choose one.",
                              "livedaw-analysis" });
}

bool SoundMatcher::match (const juce::File& audio, int count)
{
    if (setupProblem.isNotEmpty())
        return false;
    const auto id = client->send (soundmatch::matchRequest (presets::pathFromUtf8 (audio.getFullPathName().toStdString()), count));
    pending[id] = audio;
    return true;
}

bool SoundMatcher::scan (const juce::StringArray& folders, const juce::File& index)
{
    if (setupProblem.isNotEmpty())
        return false;
    nlohmann::json body = { { "op", "scan" }, { "folders", nlohmann::json::array() }, { "index", index.getFullPathName().toStdString() } };
    for (const auto& f : folders)
        body["folders"].push_back (f.toStdString());
    const auto id = client->send (body);
    pending[id] = index;
    ops[id] = Op::scan;
    return true;
}

bool SoundMatcher::recreate (const juce::File& song, const juce::File& folder, bool stems)
{
    if (setupProblem.isNotEmpty())
        return false;
    const nlohmann::json body = { { "op", "recreate" }, { "file", song.getFullPathName().toStdString() },
                                  { "out", folder.getFullPathName().toStdString() }, { "stems", stems } };
    const auto id = client->send (body);
    pending[id] = song;
    ops[id] = Op::recreate;
    return true;
}

int SoundMatcher::freesound (const nlohmann::json& body)
{
    if (setupProblem.isNotEmpty())
        return 0;
    const auto id = client->send (body);
    pending[id] = juce::File();
    ops[id] = Op::freesound;
    return id;
}

bool SoundMatcher::poll (Reply& reply)
{
    claude::SidecarEvent e;
    while (client->poll (e))
    {
        if (e.kind != claude::SidecarEvent::Kind::message && e.kind != claude::SidecarEvent::Kind::error)
            continue;
        const auto it = pending.find (e.id);
        if (it == pending.end())
            continue;
        reply = {};
        reply.file = it->second;
        reply.id = e.id;
        reply.errorKind = e.errorKind;
        pending.erase (it);
        if (const auto op = ops.find (e.id); op != ops.end())
        {
            reply.scan = op->second == Op::scan;
            reply.recreate = op->second == Op::recreate;
            reply.freesound = op->second == Op::freesound;
            ops.erase (op);
            if (e.kind == claude::SidecarEvent::Kind::error)
                reply.error = juce::String::fromUTF8 (e.text.c_str());
            else
                reply.summary = e.message;
            return true;
        }
        if (e.kind == claude::SidecarEvent::Kind::error)
        {
            reply.error = juce::String::fromUTF8 (e.text.c_str());
            return true;
        }
        std::string error;
        reply.result = soundmatch::parseMatchReply (e.message, error);
        if (! reply.result)
            reply.error = juce::String::fromUTF8 (error.c_str());
        else if (reply.result->matches.empty())
            reply.error = "No presets in the library matched.";
        return true;
    }
    return false;
}

juce::String SoundMatcher::statusText() const
{
    if (setupProblem.isNotEmpty())
        return "Sound match: " + setupProblem;
    switch (client->state())
    {
        case claude::SidecarState::starting: return "Sound match: starting the analysis sidecar...";
        case claude::SidecarState::ready: return busy() ? "Sound match: listening..." : "Sound match: ready";
        case claude::SidecarState::failed: return "Sound match: the analysis sidecar failed; it restarts on the next match";
        case claude::SidecarState::stopped: break;
    }
    return "Sound match: starts on first use";
}
}
