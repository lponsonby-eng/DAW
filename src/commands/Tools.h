#pragma once

#include "commands/Command.h"

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace livedaw::commands
{
/** One input field of a tool. The JSON Schema Claude sees and the validation of its tool calls
    both come from these, so they can't drift apart. */
struct Field
{
    enum class Type { number, integer, boolean, string, stepList, choice, noteList, stringList };

    std::string name;
    Type type = Type::number;
    bool required = true;
    double min = 0.0, max = 0.0;      // number, integer; string length; noteList: step range
    std::vector<std::string> choices; // choice
    std::string description;
};

struct ToolDefinition
{
    std::string name;
    std::string description;
    std::vector<Field> fields;
};

const std::vector<ToolDefinition>& toolDefinitions();

/** A tool's input_schema (JSON Schema, type object). */
nlohmann::json inputSchema (const ToolDefinition&);

/** All tools in the shape the Claude Messages API expects (name, description, input_schema). */
nlohmann::json toolsForApi();

struct ToolOutcome
{
    enum class Kind { edit, undo, query, error };  // query: valid, answered by the app, changes nothing
    Kind kind = Kind::error;
    std::vector<Command> commands;  // edit
    std::string label;              // edit: what the change is called in undo history and the UI
    std::string message;            // error: what was wrong, for Claude to fix and retry; query: a short label
};

/** Validates one tool call and turns it into commands, checked against the song as it will be
    once queued edits land. Pure: changes nothing. Content tools work on the section their input
    names, or else on defaultSection (the one the musician is editing; "" for the first). */
ToolOutcome planToolCall (std::string_view name, const nlohmann::json& input, const Song& song, std::string_view defaultSection = {});
}
