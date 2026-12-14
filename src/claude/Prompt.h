#pragma once

#include "commands/Song.h"

#include <string>
#include <vector>

namespace livedaw::claude
{
/** The system prompt: fixed, so it stays in the prompt cache. */
const std::string& systemPrompt();

struct SongContext
{
    bool playing = false;
    int bar = 0;                          // the bar playing now, 1-based; 0 when stopped
    bool editsWaitForBar = true;          // the app's "Edits wait for the next bar"
    std::vector<std::string> audioFiles;  // usable files, relative to the song's folder
    std::string editingSection;           // section ids: the one the musician has open
    std::string playingSection;           // ...and the one playing ("" when stopped)
    bool showMode = false;                // docs/phase19-show-mode.md
    std::vector<std::string> claudeSections;  // show mode: the sections Claude may still edit
};

/** The song as Claude sees it, sent with every message (inside <song_state>). */
std::string describeSong (const commands::Song& song, const SongContext& context);
}
