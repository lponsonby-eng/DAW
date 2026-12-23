#include "commands/ShowMode.h"

namespace livedaw::commands
{
namespace
{
template <class... F>
struct Overload : F...
{
    using F::operator()...;
};
template <class... F>
Overload (F...) -> Overload<F...>;

const std::string heard =
    "Show mode is on: that would change what the audience hears. Prepare a new section instead (add_section or duplicate_section), "
    "then edit it; the musician launches it.";

std::string ownSection (const std::string& id, const ShowState& show)
{
    if (show.claudeSections.count (id) == 0)
        return "Show mode is on: section " + id + " isn't one you made in show mode, so you can't change it. "
               "Duplicate it (duplicate_section) and edit the copy.";
    if (id == show.playing || id == show.launched)
        return "Show mode is on: section " + id + " is playing or about to, so it can't change now.";
    return {};
}
}

std::string showModeVeto (const std::vector<Command>& commands, const ShowState& show)
{
    std::set<std::string> made;  // a section added by this same call can be filled in by it
    for (const auto& id : sectionsMade (commands))
        made.insert (id);
    auto ownOrNew = [&] (const std::string& id) { return made.count (id) != 0 ? std::string() : ownSection (id, show); };
    for (const auto& c : commands)
    {
        const auto why = std::visit (Overload {
                                         [&] (const AddSection&) { return std::string(); },
                                         [&] (const DuplicateSection&) { return std::string(); },
                                         [&] (const AddCredit&) { return std::string(); },  // a note, nothing heard
                                         [&] (const ToggleStep& x) { return ownOrNew (x.section); },
                                         [&] (const SetSteps& x) { return ownOrNew (x.section); },
                                         [&] (const SetStepLevel& x) { return ownOrNew (x.section); },
                                         [&] (const SetWords&) { return std::string(); },  // shown, not heard
                                         [&] (const SetClips& x) { return ownOrNew (x.section); },
                                         [&] (const SetNotes& x) { return ownOrNew (x.section); },
                                         [&] (const UpdateSection& x) { return ownOrNew (x.id); },
                                         [&] (const MoveSection& x) { return ownOrNew (x.id); },
                                         [&] (const RemoveSection& x) { return ownOrNew (x.id); },
                                         [&] (const auto&) { return heard; },
                                     },
                                     c);
        if (! why.empty())
            return why;
    }
    return {};
}

std::vector<std::string> sectionsMade (const std::vector<Command>& commands)
{
    std::vector<std::string> ids;
    for (const auto& c : commands)
    {
        if (const auto* a = std::get_if<AddSection> (&c))
            ids.push_back (a->section.id);
        else if (const auto* d = std::get_if<DuplicateSection> (&c))
            ids.push_back (d->newId);
    }
    return ids;
}

void ShowGuard::setOn (bool v)
{
    isOn = v;
    if (! v)
        mine.clear();
}

std::string ShowGuard::veto (const ToolOutcome& outcome, const std::string& playing, const std::string& launched) const
{
    if (! isOn)
        return {};
    if (outcome.kind == ToolOutcome::Kind::undo)
        return "Show mode is on: undo could take back the musician's own change, so it's off. Edit your section again instead.";
    if (outcome.kind != ToolOutcome::Kind::edit)
        return {};
    return showModeVeto (outcome.commands, { mine, playing, launched });
}

void ShowGuard::applied (const std::vector<Command>& commands)
{
    if (! isOn)
        return;
    for (auto& id : sectionsMade (commands))
        mine.insert (std::move (id));
}

void ShowGuard::keepOnly (const Song& song)
{
    for (auto it = mine.begin(); it != mine.end();)
        it = song.sectionIndex (*it) < 0 ? mine.erase (it) : std::next (it);
}
}
