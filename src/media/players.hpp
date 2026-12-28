// Pauses media players, and lets them play again. Cex never uses the play key: it can start an app that nobody opened.
#pragma once
#include "../base/core.hpp"

namespace cex {

struct MediaPlayer {
    std::string_view name, bundle_id, playing, paused;  // The last two are conditions in AppleScript.
};
inline constexpr MediaPlayer kMediaPlayers[] = {
    { "Music", "com.apple.Music", "player state is playing", "player state is paused" },
    { "Spotify", "com.spotify.client", "player state is playing", "player state is paused" },
    { "VLC", "org.videolan.vlc", "playing", "not playing" },
};

// Pauses the players that play now. Pass only players that run: AppleScript asks the user for a missing app. They play
// again when the last copy of the result ends. A small shell waits for this, so they also play again after a crash of Cex.
// The result is null if no player is given.
std::shared_ptr<void> pause_players(const std::vector<MediaPlayer> & running, const std::string & osascript = "/usr/bin/osascript");

}  // namespace cex
