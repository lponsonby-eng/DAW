#pragma once

#include <nlohmann/json.hpp>

#include <string>

namespace livedaw::json
{
using Json = nlohmann::ordered_json;

/** Whole numbers as integers; floats by their shortest exact decimal (0.9f is written 0.9). */
Json number (double v);
Json number (float v);

/** The fixed layout of every file the app writes: two-space indent, keys in insertion order,
    arrays of plain values on one line, small flat objects inside arrays on one line. Ends with
    a newline. Files written this way round-trip byte for byte and diff cleanly. */
std::string print (const Json&);
}
