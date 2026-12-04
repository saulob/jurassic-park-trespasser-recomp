// The running program's own file, and which other live processes run that same file (an update replaces it).
#pragma once

#include <filesystem>

namespace jpt {

struct OtherInstances {
    int launchers = 0;        // live, same file, no game-session marker
    int games = 0;            // live, same file, game-session marker present
    int unverified = 0;       // same name, image path unreadable: not counted above
    bool enumeration_failed = false;
    bool any() const { return launchers + games > 0; }
};

std::filesystem::path CurrentExecutablePath();

// Never counts this process. Exited processes that something still holds a handle to are not live.
OtherInstances FindOtherInstances(const std::filesystem::path& executable);

// Marks this process as a gameplay session until it exits. The marker dies with the process: no file, no stale state.
void MarkGameSession();

} // namespace jpt
