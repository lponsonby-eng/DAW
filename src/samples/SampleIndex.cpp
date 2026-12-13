#include "samples/SampleIndex.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace livedaw::samples
{
using nlohmann::json;

namespace
{
    std::string str (const json& j, const char* key)
    {
        const auto it = j.find (key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    }

    std::vector<std::string> words (std::string_view text)
    {
        // Lower-case runs of letters, digits and '#', split between letters and digits as the
        // indexer does ("BD909" -> "bd", "909").
        std::vector<std::string> out;
        std::string w;
        int last = 0;  // 1 letter, 2 digit
        for (const char ch : text)
        {
            const auto c = static_cast<unsigned char> (ch);
            const int type = std::isalpha (c) || c == '#' ? 1 : std::isdigit (c) ? 2 : 0;
            if (type == 0 || (last != 0 && type != last))
            {
                if (! w.empty())
                    out.push_back (w);
                w.clear();
            }
            if (type != 0)
                w += static_cast<char> (std::tolower (c));
            last = type;
        }
        if (! w.empty())
            out.push_back (w);
        return out;
    }

    bool startsWith (const std::string& word, const std::string& prefix)
    {
        return word.size() >= prefix.size() && word.compare (0, prefix.size(), prefix) == 0;
    }

    // Words people use for roles, so "open hat" matches a sample named "OH 01" in a "Hats" folder.
    const char* roleAlias (const std::string& w)
    {
        static const std::pair<const char*, const char*> aliases[] = {
            { "bd", "kick" }, { "kik", "kick" }, { "kicks", "kick" }, { "sd", "snare" }, { "snares", "snare" },
            { "hh", "hat" }, { "hats", "hat" }, { "hihat", "hat" }, { "hihats", "hat" }, { "cymbals", "cymbal" },
            { "crash", "cymbal" }, { "ride", "cymbal" }, { "claps", "clap" }, { "percussion", "perc" },
            { "vox", "vocal" }, { "vocals", "vocal" }, { "chords", "chord" }, { "stab", "chord" }, { "pad", "chord" },
            { "sub", "bass" }, { "drum", "drums" }, { "break", "drums" }, { "breaks", "drums" }, { "beat", "drums" }, { "effect", "fx" }, { "effects", "fx" }, { "riser", "fx" },
        };
        for (const auto& [from, to] : aliases)
            if (w == from)
                return to;
        return nullptr;
    }

    // Short forms sample packs use: "open" matches "OH", "closed" matches "CH".
    bool synonym (const std::string& queryWord, const std::string& word)
    {
        static const std::pair<const char*, const char*> pairs[] = {
            { "open", "oh" }, { "open", "ohh" }, { "closed", "ch" }, { "closed", "chh" }, { "rimshot", "rim" },
        };
        for (const auto& [q, w] : pairs)
            if (queryWord == q && word == w)
                return true;
        return false;
    }

    double nearestTempoError (double bpm, double wanted)
    {
        double best = 1e9;
        for (const double f : { 0.5, 1.0, 2.0 })
            best = std::min (best, std::abs (bpm * f - wanted) / wanted);
        return best;
    }
}

std::optional<Index> parseIndex (std::string_view text, std::string& error)
{
    json j;
    try
    {
        j = json::parse (text);
    }
    catch (const json::parse_error&)
    {
        error = "the sample index isn't valid JSON";
        return std::nullopt;
    }
    if (! j.is_object() || str (j, "format") != "livedaw-sample-index")
    {
        error = "that isn't a sample index";
        return std::nullopt;
    }
    if (! j.contains ("version") || ! j["version"].is_number_integer() || j["version"].get<int>() != 1)
    {
        error = "the sample index was written by a different version: scan again";
        return std::nullopt;
    }
    Index index;
    index.scanned = str (j, "scanned");
    if (j.contains ("folders") && j["folders"].is_array())
        for (const auto& f : j["folders"])
            if (f.is_string())
                index.folders.push_back (f.get<std::string>());
    if (j.contains ("skipped") && j["skipped"].is_array())
        index.skipped = static_cast<int> (j["skipped"].size());
    if (j.contains ("samples") && j["samples"].is_array())
        for (const auto& e : j["samples"])
        {
            if (! e.is_object() || str (e, "path").empty())
                continue;
            Sample s;
            s.path = str (e, "path");
            s.name = str (e, "name");
            s.folder = str (e, "folder");
            s.role = str (e, "role");
            if (s.role.empty())
                s.role = "other";
            s.roleFromName = str (e, "roleFrom") != "sound";
            s.loop = str (e, "kind") == "loop";
            s.seconds = e.contains ("seconds") && e["seconds"].is_number() ? e["seconds"].get<double>() : 0.0;
            s.peakDb = e.contains ("peakDb") && e["peakDb"].is_number() ? e["peakDb"].get<double>() : 0.0;
            if (e.contains ("bpm") && e["bpm"].is_number())
                s.bpm = e["bpm"].get<double>();
            s.key = str (e, "key");
            s.note = str (e, "note");
            index.samples.push_back (std::move (s));
        }
    return index;
}

std::vector<const Sample*> search (const Index& index, const Query& q)
{
    const auto queryWords = words (q.text);
    std::vector<std::pair<double, const Sample*>> scored;
    for (const auto& s : index.samples)
    {
        if (! q.role.empty() && s.role != q.role)
            continue;
        if (q.loop && s.loop != *q.loop)
            continue;
        const auto nameWords = words (s.name);
        const auto folderWords = words (s.folder);
        const auto keyWords = words (s.key);
        double score = 0.0;
        bool all = true;
        for (const auto& w : queryWords)
        {
            double best = 0.0;
            const char* alias = roleAlias (w);
            if (w == s.role || (alias != nullptr && s.role == alias))
                best = 2.0;
            for (const auto& n : nameWords)
                best = std::max (best, n == w ? 3.0 : startsWith (n, w) || synonym (w, n) ? 2.0 : (alias != nullptr && n == alias) ? 2.0 : 0.0);
            for (const auto& f : folderWords)
                best = std::max (best, f == w ? 1.5 : startsWith (f, w) || synonym (w, f) ? 1.0 : (alias != nullptr && f == alias) ? 1.0 : 0.0);
            for (const auto& k : keyWords)
                best = std::max (best, k == w ? 1.0 : 0.0);
            if (w == "loop" || w == "loops")
                best = std::max (best, s.loop ? 2.0 : 0.0);
            if (w == "oneshot" || w == "shot" || w == "hit")
                best = std::max (best, s.loop ? 0.0 : 1.0);
            if (best == 0.0)
            {
                all = false;
                break;
            }
            score += best;
        }
        if (! all)
            continue;
        if (q.bpm && s.bpm)
            score += 2.0 * std::max (0.0, 1.0 - 10.0 * nearestTempoError (*s.bpm, *q.bpm));
        if (! q.key.empty() && s.key == q.key)
            score += 1.5;
        if (s.roleFromName)
            score += 0.25;  // a name is a surer guess than the sound
        scored.emplace_back (score, &s);
    }
    std::stable_sort (scored.begin(), scored.end(), [] (const auto& a, const auto& b) {
        if (a.first != b.first)
            return a.first > b.first;
        return a.second->name < b.second->name;
    });
    std::vector<const Sample*> out;
    for (std::size_t i = 0; i < scored.size() && i < q.limit; ++i)
        out.push_back (scored[i].second);
    return out;
}

nlohmann::json resultsForClaude (const std::vector<const Sample*>& results)
{
    auto list = json::array();
    for (const auto* s : results)
    {
        json e = { { "path", s->path }, { "name", s->name }, { "folder", s->folder }, { "role", s->role },
                   { "kind", s->loop ? "loop" : "one-shot" }, { "seconds", std::round (s->seconds * 100) / 100 } };
        if (s->bpm)
            e["bpm"] = *s->bpm;
        if (! s->key.empty())
            e["key"] = s->key;
        if (! s->note.empty())
            e["note"] = s->note;
        list.push_back (e);
    }
    return list;
}

std::string describe (const Sample& s)
{
    char seconds[32];
    std::snprintf (seconds, sizeof seconds, "%.1f s", s.seconds);
    std::string out = s.name + "  \xc2\xb7  " + s.role;
    if (s.loop)
    {
        out += "  \xc2\xb7  loop";
        if (s.bpm)
        {
            char bpm[32];
            std::snprintf (bpm, sizeof bpm, " %g BPM", std::round (*s.bpm * 10) / 10);
            out += bpm;
        }
    }
    out += std::string ("  \xc2\xb7  ") + seconds;
    if (! s.key.empty())
        out += "  \xc2\xb7  " + s.key;
    else if (! s.note.empty())
        out += "  \xc2\xb7  " + s.note;
    return out;
}
}
