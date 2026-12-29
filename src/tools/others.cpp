// The commands that other modules have.
#include "tools.hpp"

#include "../annotate/command.hpp"
#include "../annotate/folder.hpp"
#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../capture/store.hpp"
#include "../meetings/commands.hpp"
#include "../migrate/hex.hpp"
#include "../router/command.hpp"
#include "../scripting/command.hpp"

namespace cex::cli {
namespace {

CommandResult run_meetings(std::vector<std::string_view> words) {
    const SettingsStore settings(data_path("settings.json"));
    std::string         hex;
    for (const auto & folder : hex_folders())
        if (hex.empty() && file_exists(folder + "/meetings")) hex = folder + "/meetings";
    return meetings_command({ .library = MeetingLibrary::standard(*settings), .settings = *settings, .model = default_model(*settings), .hex_meetings = hex }, words);
}
std::string captures_folder() { return CaptureStore(SettingsStore(data_path("settings.json"))).root(); }

}  // namespace

CommandResult meetings(Args & args) {
    if (args.name("copy-last")) return ask_running_app(args, "meeting copy-last");  // Only the app has the clipboard.
    return run_meetings(args.rest());
}
CommandResult mcp(Args & args) {
    auto words = args.rest();
    words.insert(words.begin(), "mcp");
    return run_meetings(std::move(words));
}
CommandResult scripts(Args & args) { return script_command(args.rest()); }
CommandResult router(Args & args) { return router_command(args.rest(), captures_folder() + "/annotation-router", annotate::read_parcel); }
CommandResult annotate(Args & args) { return annotate_command(args.rest(), captures_folder() + "/annotations"); }

}  // namespace cex::cli
