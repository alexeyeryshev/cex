#include "apps.hpp"

#include "../base/apple.h"
#include "../base/log.hpp"
#include "../base/text.hpp"

#import <AppKit/AppKit.h>
#import <ServiceManagement/ServiceManagement.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace cex {
namespace {

AppInfo info(NSRunningApplication * app) { return app ? AppInfo{ str(app.localizedName), str(app.bundleIdentifier), app.processIdentifier } : AppInfo{}; }

NSArray<UTType *> * content_types(const std::vector<std::string> & extensions) {
    NSMutableArray * out = [NSMutableArray new];
    for (const auto & e : extensions)
        if (UTType * type = [UTType typeWithFilenameExtension:ns(e)]) [out addObject:type];
    return out;
}

// A menu-bar app is not in front when it opens a panel.
bool run(NSSavePanel * panel, const FilePanel & p) {
    if (!p.title.empty()) panel.title = panel.message = ns(p.title);
    if (!p.button.empty()) panel.prompt = ns(p.button);
    if (!p.folder.empty()) panel.directoryURL = ns_url(p.folder);
    if (!p.types.empty()) panel.allowedContentTypes = content_types(p.types);
    panel.canCreateDirectories = YES;
    [NSApp activateIgnoringOtherApps:YES];
    return [panel runModal] == NSModalResponseOK;
}

}  // namespace

AppInfo front_app() { return info(NSWorkspace.sharedWorkspace.frontmostApplication); }

bool activate_app(const std::string & bundle_id) {
    for (NSRunningApplication * app in [NSRunningApplication runningApplicationsWithBundleIdentifier:ns(bundle_id)])
        if (!app.terminated) return [app activateWithOptions:0];
    return false;
}

std::vector<AppInfo> running_apps() {
    std::vector<AppInfo> out;
    for (NSRunningApplication * app in NSWorkspace.sharedWorkspace.runningApplications)
        if (app.activationPolicy == NSApplicationActivationPolicyRegular) out.push_back(info(app));
    return out;
}

std::optional<AppInfo> running_app(std::span<const std::string_view> bundle_ids) {
    for (const auto id : bundle_ids)
        for (NSRunningApplication * app in [NSRunningApplication runningApplicationsWithBundleIdentifier:ns(id)])
            if (!app.terminated) return info(app);
    return {};
}
void quit_app(int pid) { [[NSRunningApplication runningApplicationWithProcessIdentifier:pid] terminate]; }

std::string app_name(const std::string & bundle_id) {
    // The short names that people use, also for apps of another Mac.
    static constexpr std::pair<std::string_view, std::string_view> kKnown[] = {
        { "addressbook", "Contacts" }, { "chrome", "Chrome" },             { "discordcanary", "Discord" },       { "edgemac", "Edge" },   { "facetime", "FaceTime" },
        { "ical", "Calendar" },        { "iterm2", "iTerm" },              { "mobilesms", "Messages" },          { "outlook", "Outlook" }, { "slackmacgap", "Slack" },
        { "opencode", "OpenCode" },    { "opencode-desktop", "OpenCode" }, { "opencode-rune", "OpenCode Rune" }, { "teams", "Teams" },    { "systempreferences", "System Settings" },
        { "teams2", "Teams" },         { "vscode", "VS Code" },            { "wezterm", "WezTerm" },             { "xos", "Zoom" },       { "whatsapp", "WhatsApp" },
    };
    if (bundle_id.empty()) return {};
    std::string last = bundle_id.substr(bundle_id.rfind('.') + 1);
    for (const auto & [id, name] : kKnown)
        if (equal_ascii(id, last)) return std::string(name);
    if (NSURL * const url = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:ns(bundle_id)])
        return str([[NSFileManager.defaultManager displayNameAtPath:url.path] stringByReplacingOccurrencesOfString:@".app" withString:@""]);
    if (!last.empty()) last[0] = upper_ascii(last[0]);
    return last;
}

Subscription on_front_app(Fn<void(const AppInfo &)> f) {
    NSNotificationCenter * center = NSWorkspace.sharedWorkspace.notificationCenter;
    const auto             call   = std::make_shared<Fn<void(const AppInfo &)>>(std::move(f));
    const id token = [center addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil queue:nil usingBlock:^(NSNotification * n) {
        (*call)(info(n.userInfo[NSWorkspaceApplicationKey]));
    }];
    return Subscription(std::shared_ptr<void>((__bridge_retained void *) token, [center](void * p) { [center removeObserver:(__bridge_transfer id) p]; }));
}

void open_url(const std::string & url) {
    NSURL * u = [NSURL URLWithString:ns(url)];
    // A link can come from a calendar or a web page. Other schemes can start any app.
    if ([@[ @"https", @"http" ] containsObject:u.scheme.lowercaseString ?: @""] && u.host.length) [NSWorkspace.sharedWorkspace openURL:u];
    else log("refused a link that is not a web page");
}
void open_file(const std::string & path) { [NSWorkspace.sharedWorkspace openURL:ns_url(path)]; }
void reveal_file(const std::string & path) { [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[ ns_url(path) ]]; }

Result<> trash_file(const std::string & path) {
    NSError * error;
    if (![NSFileManager.defaultManager trashItemAtURL:ns_url(path) resultingItemURL:nil error:&error]) return fail("{}", str(error));
    return {};
}

std::vector<std::string> choose_files(const FilePanel & p) {
    NSOpenPanel * panel           = NSOpenPanel.openPanel;
    panel.canChooseDirectories    = p.folders;
    panel.canChooseFiles          = !p.folders;
    panel.allowsMultipleSelection = p.many;
    std::vector<std::string> out;
    if (run(panel, p))
        for (NSURL * url in panel.URLs) out.push_back(str(url.path.stringByResolvingSymlinksInPath));
    return out;
}
std::string choose_save_path(const FilePanel & p) {
    NSSavePanel * panel = NSSavePanel.savePanel;
    if (!p.name.empty()) panel.nameFieldStringValue = ns(p.name);
    return run(panel, p) ? str(panel.URL.path) : std::string();
}

bool     starts_at_login() { return SMAppService.mainAppService.status == SMAppServiceStatusEnabled; }
Result<> set_starts_at_login(bool on) {
    NSError * error;
    if (!(on ? [SMAppService.mainAppService registerAndReturnError:&error] : [SMAppService.mainAppService unregisterAndReturnError:&error])) return fail("{}", str(error));
    return {};
}

std::string app_version() { return str((NSString *) [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"]); }
std::string bundle_id() { return str(NSBundle.mainBundle.bundleIdentifier); }

}  // namespace cex
