// The meetings on the control socket: "meeting [status|start [TITLE]|stop [ID]|list|show [ID]|search QUERY] [--json]".
//
//     commands.on("meeting", [&](std::string words) { return meeting_reply(meetings, settings, std::move(words)); });
#pragma once
#include "meetings.hpp"

namespace cex {

Task<Result<std::string>> meeting_reply(Meetings & meetings, const SettingsStore & settings, std::string words);

}  // namespace cex
