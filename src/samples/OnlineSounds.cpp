#include "samples/OnlineSounds.h"

#include "commands/Command.h"

namespace livedaw::samples
{
using nlohmann::json;

json resultsForClaude (const json& reply)
{
    json out = json::array();
    if (! reply.contains ("results") || ! reply["results"].is_array())
        return out;
    for (const auto& r : reply["results"])
    {
        if (! r.is_object())
            continue;
        json s = r;
        s.erase ("previewFile");
        s.erase ("previewUrl");
        out.push_back (std::move (s));
    }
    return out;
}

std::string resultsLine (const json& reply)
{
    const auto n = resultsForClaude (reply).size();
    return n == 0 ? std::string ("Nothing found.") : std::to_string (n) + " found.";
}

commands::ToolOutcome planUse (const json& input, const json& reply, const commands::Song& song, const std::string& editedSection)
{
    using Kind = commands::ToolOutcome::Kind;
    const auto fail = [] (std::string why) { return commands::ToolOutcome { Kind::error, {}, {}, std::move (why) }; };
    if (! reply.is_object() || ! reply.contains ("file") || ! reply["file"].is_string())
        return fail ("The download didn't say where the sound went.");
    const auto file = reply["file"].get<std::string>();
    const auto trackId = input.value ("track_id", std::string());
    const auto* track = song.findTrack (trackId);
    if (track == nullptr)
        return fail ("The track \"" + trackId + "\" is gone.");

    commands::ToolOutcome plan;
    if (track->type == commands::TrackType::drum)
        plan = commands::planToolCall ("set_drum_sample", { { "track_id", trackId }, { "file", file } }, song, editedSection);
    else
    {
        json clip = { { "track_id", trackId }, { "file", file }, { "bar", input.value ("bar", 1) } };
        for (const auto* key : { "loop_bars", "section" })
            if (input.contains (key))
                clip[key] = input[key];
        // A loop follows the song's tempo from the start; a loop with no key found (drums) keeps its pitch.
        if (reply.value ("kind", std::string()) == "loop")
        {
            if (reply.contains ("bpm") && reply["bpm"].is_number() && reply["bpm"].get<double>() >= 20.0)
                clip["source_bpm"] = reply["bpm"];
            if (! reply.contains ("key") || ! reply["key"].is_string() || reply["key"].get<std::string>().empty())
                clip["follow_key"] = false;
        }
        plan = commands::planToolCall ("add_clip", clip, song, editedSection);
    }
    if (plan.kind != Kind::edit)
        return plan;

    commands::Credit credit;
    if (reply.contains ("credit") && reply["credit"].is_object())
    {
        const auto& c = reply["credit"];
        credit.file = file;
        credit.title = c.value ("title", std::string());
        credit.author = c.value ("author", std::string());
        credit.licence = c.value ("licence", std::string());
        credit.url = c.value ("url", std::string());
    }
    if (! credit.title.empty())
    {
        plan.commands.push_back (commands::AddCredit { credit });
        plan.label += " (Freesound: " + credit.title + (credit.author.empty() ? "" : " by " + credit.author) + ")";
    }
    return plan;
}

std::string errorText (const std::string& kind, const std::string& message)
{
    if (kind == "freesound-key")
        return "Freesound refused the key. Check it in Samples... > Online.";
    if (kind == "freesound-offline")
        return "Freesound can't be reached: is the computer online?";
    if (kind == "freesound-busy")
        return "Freesound is busy (too many requests): try again in a minute.";
    if (kind == "freesound-missing")
        return "That sound isn't on Freesound any more.";
    return message.empty() ? std::string ("Freesound didn't work.") : message;
}
}
