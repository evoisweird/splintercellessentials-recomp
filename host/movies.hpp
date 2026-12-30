#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
namespace vcs {
// Plays DATAPSP/MOVIES/NAME.PMF in the game window with its sound and subtitles.
// language: 0 English ... 4, as in the launcher's record. skip: PSP buttons that end it early.
// Returns false when the player closed the window.
bool play_movie(const std::filesystem::path &root, const std::string &name, unsigned language, std::uint32_t skip);
}
