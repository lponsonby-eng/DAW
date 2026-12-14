#pragma once

#include "commands/Command.h"
#include "commands/Tools.h"

#include <set>
#include <string>
#include <vector>

namespace livedaw::commands
{
/** Show mode (docs/phase19-show-mode.md): what Claude may change while the song is performed. */
struct ShowState
{
    std::set<std::string> claudeSections;  // made by Claude in show mode, not launched yet
    std::string playing, launched;         // section ids ("" for none)
};

/** "" if a tool call's commands are allowed in show mode, else why not (for Claude). */
std::string showModeVeto (const std::vector<Command>&, const ShowState&);

/** The ids of sections the commands add (add_section, duplicate_section). */
std::vector<std::string> sectionsMade (const std::vector<Command>&);

/** The switch and Claude's sections, as the app keeps them. Message thread. */
class ShowGuard
{
public:
    bool on() const noexcept { return isOn; }
    /** Turning show mode off forgets Claude's sections: in rehearsal it can edit anything. */
    void setOn (bool);

    /** For the session's vetoTool: undo is refused in show mode, edits by showModeVeto. */
    std::string veto (const ToolOutcome&, const std::string& playing, const std::string& launched) const;
    /** After Claude's edit went through: the sections it made are its own. */
    void applied (const std::vector<Command>&);
    /** A section was launched (or removed): it's the musician's now. */
    void release (const std::string& id) { mine.erase (id); }
    /** Forgets sections the song no longer has (undone, removed). */
    void keepOnly (const Song&);

    const std::set<std::string>& sections() const noexcept { return mine; }

private:
    bool isOn = false;
    std::set<std::string> mine;
};
}
