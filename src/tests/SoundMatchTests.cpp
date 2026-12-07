#include <catch2/catch_test_macros.hpp>

#include "soundmatch/SoundMatch.h"

using namespace livedaw::soundmatch;
using nlohmann::json;

namespace
{
json reply()
{
    return json::parse (R"({"query": {"start": 4.2, "seconds": 1.8, "soundingNote": 45},
        "matches": [{"id": "Basses/Bass 1.fxp", "name": "Bass 1", "category": "Basses", "score": 0.823},
                    {"id": "../evil.fxp", "name": "Evil", "category": "X", "score": 0.9},
                    {"id": "Pads/Pad 1.fxp", "name": "Pad 1", "category": "Pads", "score": 1.7}]})");
}
}

TEST_CASE ("a match reply becomes results; unusable ids are dropped", "[soundmatch]")
{
    std::string error;
    const auto r = parseMatchReply (reply(), error);
    INFO (error);
    REQUIRE (r);
    CHECK (r->start == 4.2);
    CHECK (r->seconds == 1.8);
    CHECK (r->soundingNote == 45);
    REQUIRE (r->matches.size() == 2);
    CHECK (r->matches[0].id == "Basses/Bass 1.fxp");
    CHECK (r->matches[1].score == 1.0);  // clamped
    CHECK (describeQuery (*r) == "1.8 s from 0:04.2, sounding A2");
    CHECK (menuLabel (r->matches[0]) == "Bass 1  ·  Basses  ·  82 %");
}

TEST_CASE ("malformed replies are errors", "[soundmatch]")
{
    std::string error;
    auto r = reply();
    r["query"].erase ("seconds");
    CHECK_FALSE (parseMatchReply (r, error));
    CHECK (error == "The analysis sidecar's reply is malformed: query.start and query.seconds must be numbers.");
    r = reply();
    r["matches"][0].erase ("score");
    CHECK_FALSE (parseMatchReply (r, error));
    r = reply();
    r["query"]["soundingNote"] = "A2";
    CHECK_FALSE (parseMatchReply (r, error));
    CHECK_FALSE (parseMatchReply (json::array(), error));
    r = reply();
    r["query"]["soundingNote"] = nullptr;
    REQUIRE (parseMatchReply (r, error));
    CHECK (describeQuery (*parseMatchReply (r, error)).ends_with ("no clear pitch"));
}

TEST_CASE ("names, times, paths and the request", "[soundmatch]")
{
    CHECK (noteName (60) == "C4");
    CHECK (noteName (61) == "C#4");
    CHECK (noteName (21) == "A0");
    MatchResult r;
    r.start = 75.2;
    r.seconds = 2.5;
    CHECK (describeQuery (r) == "2.5 s from 1:15.2, no clear pitch");
    CHECK (presetFile ("/patches", "Basses/Bass 1.fxp") == std::filesystem::path ("/patches") / "Basses" / "Bass 1.fxp");
    const auto body = matchRequest ("/songs/a/bass.wav", 8);
    CHECK (body == json { { "op", "match" }, { "file", "/songs/a/bass.wav" }, { "count", 8 } });
}
