#include "check.hpp"

#include "base/json.hpp"
#include "net/http.hpp"
#include "net/stream.hpp"
#include "update/updater.hpp"

#include <netinet/in.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <zlib.h>

#include <map>

namespace cex::release {
namespace {

const std::string kSum(64, 'a');

Feed test_feed() {
    return { .url = "https://example.com/release", .app = "acme", .artifact = "desktop", .channel = "dev", .bundle = "Acme.app", .bundle_id = "com.example.acme",
             .requirement = "identifier \"com.example.acme\"" };
}
json::Value vectors(std::string_view name) {
    const auto v = json::parse(read_file(std::format("tests/data/release/{}.json", name)).value_or(""));
    CHECK(v.has_value());
    return v.value_or(json::Value{ json::Object{} });
}
std::optional<std::string> maybe(const json::Value & v, std::string_view key) { return v.find(key) ? std::optional(v.str(key)) : std::nullopt; }

std::string manifest(std::string_view version, uint64_t size, std::string_view sum, std::string_view base = "/release", std::string_view app = "acme") {
    return std::format(R"({{"schema":1,"app":"{4}","artifact":"desktop","channel":"dev","sequence":4,"published_at":"2026-01-01","release":{{"version":"{0}","rollout_percent":100,)"
                       R"("targets":{{"macos-arm64":{{"url":"{3}/{4}/files/{2}/Acme.zip","size":{1},"sha256":"{2}"}}}},"distributions":[]}}}})", version, size, sum, base, app);
}
std::string change(std::string_view text, std::string_view from, std::string_view to) {
    CHECK(text.contains(from));
    return replace_all(text, from, to);
}

// --- Archives ------------------------------------------------------------------------------------------------

struct Item {
    std::string                name, body = {};
    unsigned                   mode = 0100644;
    std::string                extra = {};
    bool                       stream = false, packed = false;
    std::optional<uint32_t>    size = {};         // A wrong size.
    std::optional<std::string> local_name = {};   // Another name in the other list.
};
Item folder(std::string name) { return { .name = std::move(name), .mode = 040755 }; }
Item link(std::string name, std::string to) { return { .name = std::move(name), .body = std::move(to), .mode = 0120777 }; }

std::string deflate(const std::string & s) {
    z_stream z{};
    ::deflateInit2(&z, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::string out(::deflateBound(&z, s.size()), '\0');
    z.next_in   = reinterpret_cast<Bytef *>(const_cast<char *>(s.data()));
    z.avail_in  = static_cast<uInt>(s.size());
    z.next_out  = reinterpret_cast<Bytef *>(out.data());
    z.avail_out = static_cast<uInt>(out.size());
    ::deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    ::deflateEnd(&z);
    return out;
}
std::string zip(const std::vector<Item> & items) {
    const auto  number = [](std::string & out, uint64_t v, int bytes) { out.append(reinterpret_cast<const char *>(&v), static_cast<size_t>(bytes)); };
    std::string out, list;
    for (const Item & i : items) {
        const std::string data  = i.packed ? deflate(i.body) : i.body;
        const auto        sum   = ::crc32(0, reinterpret_cast<const Bytef *>(i.body.data()), static_cast<uInt>(i.body.size()));
        const auto        size  = i.size.value_or(static_cast<uint32_t>(i.body.size()));
        const auto        sizes = [&](std::string & to, bool zero) { for (const uint64_t v : { uint64_t{ sum }, uint64_t{ data.size() }, uint64_t{ size } }) number(to, zero ? 0 : v, 4); };
        const auto        head  = [&](std::string & to) { number(to, 20, 2), number(to, i.stream ? 8 : 0, 2), number(to, i.packed ? 8 : 0, 2), number(to, 0, 4); };
        const std::string local = i.local_name.value_or(i.name);
        const auto        at    = out.size();
        number(out, 0x04034b50, 4), head(out), sizes(out, i.stream), number(out, local.size(), 2), number(out, i.extra.size(), 2);
        out += local + i.extra + data;
        if (i.stream) number(out, 0x08074b50, 4), sizes(out, false);
        number(list, 0x02014b50, 4), number(list, 0x031e, 2), head(list), sizes(list, false), number(list, i.name.size(), 2), number(list, i.extra.size(), 2);
        number(list, 0, 2 + 2 + 2 + 2), number(list, i.mode, 2), number(list, at, 4);
        list += i.name + i.extra;
    }
    const auto at = out.size();
    out += list;
    number(out, 0x06054b50, 4), number(out, 0, 4), number(out, items.size(), 2), number(out, items.size(), 2), number(out, list.size(), 4), number(out, at, 4), number(out, 0, 2);
    return out;
}
std::vector<Item> bundle_items() {
    return { folder("Acme.app/"), folder("Acme.app/Contents/"), folder("Acme.app/Contents/MacOS/"), { .name = "Acme.app/Contents/Info.plist", .body = "x" },
             { .name = "Acme.app/Contents/MacOS/Acme", .body = std::string(3000, 'm'), .mode = 0100755, .packed = true } };
}
std::string read_result(const std::vector<Item> & items) {
    const auto r = read_archive(zip(items), "Acme.app");
    return r ? std::format("{} files", r->size()) : std::string(name_of(r.error()));
}
std::string with(Item item) {
    auto items = bundle_items();
    items.push_back(std::move(item));
    return read_result(items);
}
const std::string kArchive(name_of(Fault::archive)), kPath(name_of(Fault::path)), kLink(name_of(Fault::link)), kSize(name_of(Fault::size));

// Runs a program of macOS and waits for its end.
bool run(std::vector<std::string> words) {
    std::vector<char *> args;
    for (std::string & w : words) args.push_back(w.data());
    args.push_back(nullptr);
    posix_spawn_file_actions_t files;
    ::posix_spawn_file_actions_init(&files);
    for (const int fd : { 1, 2 }) ::posix_spawn_file_actions_addopen(&files, fd, "/dev/null", O_RDWR, 0);
    pid_t pid    = 0;
    int   status = -1;
    char * env[] = { nullptr };
    if (::posix_spawn(&pid, args[0], &files, nullptr, args.data(), env) == 0) ::waitpid(pid, &status, 0);
    ::posix_spawn_file_actions_destroy(&files);
    return status == 0;
}

// An app with a real program, a link, and a signature without a certificate. Nobody starts it.
std::string make_app(const std::string & parent, std::string_view version, std::string_view id = "com.example.acme") {
    const std::string app = parent + "/Acme.app", contents = app + "/Contents";
    CHECK(make_folders(contents + "/MacOS") && make_folders(contents + "/Resources"));
    CHECK(write_file(contents + "/Info.plist", std::format(R"(<plist version="1.0"><dict><key>CFBundleIdentifier</key><string>{}</string><key>CFBundleShortVersionString</key><string>{}</string>)"
                                                           R"(<key>CFBundleExecutable</key><string>Acme</string><key>CFBundlePackageType</key><string>APPL</string></dict></plist>)", id, version)));
    CHECK(write_file(contents + "/MacOS/Acme", read_file("/usr/bin/true").value_or(""), 0755));
    CHECK(write_file(contents + "/Resources/text", std::string(100'000, 't') + std::string(version)));
    ::symlink("text", (contents + "/Resources/link").c_str());
    CHECK(run({ "/usr/bin/codesign", "--force", "--sign", "-", app }));
    return app;
}
std::string archive_of(const std::string & app) {
    const std::string file = app + ".zip";
    CHECK(run({ "/usr/bin/ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", app, file }));
    return read_file(file).value_or("");
}
Decision update_to(std::string_view version, const std::string & archive) {
    return decide(test_feed(), manifest(version, archive.size(), sha256(archive)), { .version = "1.0.0" });
}
std::string version_of(const std::string & app) {
    const std::string text = read_file(app + "/Contents/Resources/text").value_or("");
    return text.substr(text.find_last_not_of("0123456789.") + 1);
}
template <class T> std::string result(const Checked<T> & c) { return std::string(c ? "ok" : name_of(c.error())); }

// The version 1.0.0 in a folder, and the version 2.0.0 as an archive.
struct Fixture {
    TempFolder  dir;
    std::string installed, archive;
    Fixture() {
        CHECK(make_folders(dir / "new") && make_folders(dir / "Applications"));
        installed = make_app(dir / "Applications", "1.0.0");
        archive   = archive_of(make_app(dir / "new", "2.0.0"));
    }
    [[nodiscard]] Checked<Stage> stage() const { return Stage::make(archive, test_feed(), update_to("2.0.0", archive), installed); }
    [[nodiscard]] size_t         folders() const { return list_folder(dir / "Applications").size(); }
};

}  // namespace

// --- The protocol --------------------------------------------------------------------------------------------

TEST("versions") {
    const auto v = vectors("semver");
    CHECK_EQ(v.list("valid").size(), 6u);
    CHECK_EQ(v.list("invalid").size(), 11u);
    for (const auto & s : v.list("valid")) CHECK_EQ(std::pair(*s.string(), is_version(*s.string())), std::pair(*s.string(), true));
    for (const auto & s : v.list("invalid")) CHECK_EQ(std::pair(*s.string(), is_version(*s.string())), std::pair(*s.string(), false));
    CHECK(!is_version("") && !is_version("1.0.0-" + std::string(128, 'a')) && !is_version("1.0.-1") && !is_version("1.0.0\n"));

    const auto order = [](std::string_view a, std::string_view b) {
        const auto o = compare_versions(a, b);
        return !o ? '?' : *o < 0 ? '<' : *o > 0 ? '>' : '=';
    };
    CHECK_EQ(order("0.2.0", "0.1.0"), '>');
    CHECK_EQ(order("0.1.0", "0.2.0"), '<');
    CHECK_EQ(order("v1.2", "1.2.0+build.7"), '=');
    CHECK_EQ(order("v1.2.3", "1.2.3-beta"), '>');
    CHECK_EQ(order("1.0.0-rc.10", "1.0.0-rc.2"), '>');
    CHECK_EQ(order("1.0.0-rc", "1.0.0-rc.1"), '<');
    CHECK_EQ(order("1.0.0-1", "1.0.0-beta"), '<');
    CHECK_EQ(order("1.0.0-alpha", "1.0.0-beta"), '<');
    for (const char * bad : { "", "nope", "1.2.3-", "1.2.3+", "1.2.3.4", "1..2", "v" }) CHECK_EQ(order(bad, "0.1.0"), '?');
}

TEST("the decisions of the protocol") {
    const auto cases = vectors("decisions"), manifests = vectors("manifests");
    CHECK_EQ(cases.list("cases").size(), 34u);
    for (const auto & c : cases.list("cases")) {
        const json::Value & in = *c.find("input"), & want = *c.find("expect"), & me = *in.find("install");
        const std::string   name = c.str("name");
        Feed                feed = test_feed();
        feed.app = in.str("app"), feed.artifact = in.str("artifact"), feed.channel = in.str("channel"), feed.target = me.str("target");
        const Decision d = decide(feed, manifests.find("manifests")->find(in.str("manifest"))->str("manifest"),
                                  { .version = me.str("version"), .distribution = me.str("distribution"), .bucket = static_cast<int>(me.num("rollout_bucket")), .sha256 = maybe(me, "sha256"), .channel = maybe(me, "channel") });
        const std::string_view action = std::array{ "reject", "none", "install", "notify" }[d.action];
        CHECK_EQ(name + action, name + want.str("action"));
        CHECK_EQ(name + d.reason, name + want.str("reason"));
        CHECK_EQ(name + d.version, name + want.str("version"));
        CHECK_EQ(d.distribution, want.str("distribution"));
        CHECK(d.command == maybe(want, "command") && d.notes_url == maybe(want, "notes_url"));
        if (const auto * file = want.find("target")) {
            CHECK_EQ(d.archive.url, "https://example.com" + file->str("url"));
            CHECK_EQ(d.archive.sha256, file->str("sha256"));
            CHECK_EQ(d.archive.size, static_cast<uint64_t>(file->num("size")));
        }
    }
}

TEST("a damaged manifest is refused") {
    const std::string good   = manifest("2.0.0", 3, kSum);
    const auto        reason = [](std::string_view text) { return std::string(decide(test_feed(), text, { .version = "1.0.0" }).reason); };
    CHECK_EQ(reason(good), "update");
    CHECK_EQ(reason(change(good, R"("size":3)", R"("size":8589934592)")), "update");
    CHECK_EQ(reason(change(good, "percent\":100", "percent\":1e2")), "update");
    CHECK_EQ(reason(change(good, "2026-01-01", std::string(2048, 'x'))), "update");
    const std::pair<const char *, std::string> bad[] = {
        { "percent\":100", "percent\":25.5" }, { "percent\":100", "percent\":true" }, { "percent\":100", "percent\":-1" }, { "percent\":100", "percent\":101" }, { "percent\":100", "percent\":\"9\"" },
        { "size\":3", "size\":8589934593" }, { "sequence\":4", "sequence\":9007199254740992" }, { "sequence\":4", "sequence\":0" }, { "schema\":1", "schema\":1,\"schema\":1" }, { "schema\":1", "schema\":2" },
        { "/files/aa", "/files/ba" }, { "/release/acme/", "/release/other/" }, { "Acme.zip", "../Acme.zip" }, { "Acme.zip", "Acme.zip?redirect" }, { "Acme.zip", ".Acme.zip" }, { "Acme.zip", "" },
        { "sha256\":\"aa", "sha256\":\"Aa" }, { "2.0.0", "2.0" }, { "2.0.0", "2.0.0+1" }, { "2026-01-01", std::string(2049, 'x') }, { "macos-arm64", "macos_arm64" }, { "macos-arm64", "" },
        { "\"distributions\":[]", "\"distributions\":{}" }, { "\"distributions\":[]", "\"distributions\":[{\"kind\":\"brew\"},{\"kind\":\"brew\"}]" }, { "\"distributions\":[]", "\"distributions\":[{\"kind\":\"Brew\"}]" },
        { "\"distributions\":[]", "\"distributions\":[{\"kind\":\"brew\",\"command\":\"a\\u001bb\"}]" }, { "\"distributions\":[]", "\"distributions\":[{\"kind\":\"brew\",\"package\":\"a b\"}]" },
        { "\"distributions\":[]", "\"distributions\":[],\"notes_url\":\"http://a.b/\"" }, { "\"distributions\":[]", "\"distributions\":[],\"required\":1" }, { "\"targets\":{", "\"targets\":[{" },
    };
    for (const auto & [from, to] : bad) CHECK_EQ(std::format("{} {}", to, reason(change(good, from, to))), std::format("{} malformed", to));
    CHECK_EQ(reason(""), "malformed");
    CHECK_EQ(reason("[]"), "malformed");
    CHECK_EQ(reason(good + "x"), "malformed");
    CHECK_EQ(reason(change(good, "2026-01-01", "\xff")), "malformed");
    CHECK_EQ(reason(good + std::string(256 << 10, ' ')), "malformed");
    CHECK_EQ(reason(std::string(100'000, '[')), "malformed");
    for (size_t n = 0; n < good.size(); n += 7) CHECK_EQ(reason(good.substr(0, n)), "malformed");

    // The path of the feed is a part of each URL.
    Feed root = test_feed(), deep = test_feed();
    root.url = "https://example.com", deep.url = "https://example.com/v2/updates/";
    CHECK_EQ(decide(root, manifest("2.0.0", 3, kSum, ""), { .version = "1.0.0" }).archive.url, "https://example.com/acme/files/" + kSum + "/Acme.zip");
    CHECK_EQ(decide(root, good, { .version = "1.0.0" }).reason, "malformed");
    CHECK_EQ(decide(deep, manifest("2.0.0", 3, kSum, "/v2/updates"), { .version = "1.0.0" }).reason, "update");
    CHECK_EQ(decide(test_feed(), good, { .version = "1.0.0", .bucket = 100 }).reason, "malformed");
    CHECK_EQ(decide(test_feed(), good, {}).reason, "malformed");
}

TEST("the feed") {
    const auto at = [](std::string_view url, bool loopback = false) {
        Feed f = test_feed();
        f.url = url, f.loopback = loopback;
        const auto s = check(f);
        return s ? s->origin + " " + s->path : std::string(name_of(s.error()));
    };
    CHECK_EQ(at("https://example.com/release/"), "https://example.com /release");
    CHECK_EQ(at("https://updates.example.com/"), "https://updates.example.com ");
    CHECK_EQ(at("HTTPS://CDN.Example.COM:8443/v1/Releases"), "https://cdn.example.com:8443 /v1/Releases");
    CHECK_EQ(at("https://[::1]:8443/release"), "https://[::1]:8443 /release");
    const std::string malformed(name_of(Fault::malformed));
    for (const std::string bad : { "", "http://example.com/release", "http://127.0.0.1:8080/release", "http://localhost:8080", "ftp://example.com/release", "https://", "https:///release", "https://user:pass@example.com/release",
                                   "https://@example.com/release", "https://example.com/release?foo=bar", "https://example.com/release#frag", "https://example.com:0/release", "https://example.com:/release", "https://example.com:99999/",
                                   "https://example.com/../etc", "https://example.com/release/../other", "https://example.com/./release", "https://example.com//release", "https://example.com/release//", "https://example.com/%2e%2e",
                                   "https://example.com\\release", "https://example.com/release ", "https://example.com/rel\nease", "https://[::1]:/release", "https://[::1/release", "https://ex%61mple.com/" })
        CHECK_EQ(bad + at(bad), bad + malformed);
    CHECK_EQ(at("http://127.0.0.1:8080/release/", true), "http://127.0.0.1:8080 /release");
    CHECK_EQ(at("http://localhost:3000", true), "http://localhost:3000 ");
    CHECK_EQ(at("http://[::1]:9000/v1", true), "http://[::1]:9000 /v1");
    for (const std::string bad : { "http://example.com/release", "http://127.0.0.2:8080/release", "http://localhost.evil.com/release", "http://user@127.0.0.1:8080/release" }) CHECK_EQ(bad + at(bad, true), bad + malformed);

    CHECK_EQ(manifest_url(test_feed()).value_or(""), "https://example.com/release/acme/desktop/dev.json");
    const auto fault = [](auto change) {
        Feed f = test_feed();
        change(f);
        const auto s = check(f);
        return s ? std::string("ok") : std::string(name_of(s.error()));
    };
    for (const std::string name : { "", "Acme", "1acme", "my_app", "my/app", "..", "a-12345678901234567890123456789012" }) {
        CHECK_EQ(fault([&](Feed & f) { f.app = name; }), malformed);
        CHECK_EQ(fault([&](Feed & f) { f.artifact = name; }), malformed);
        CHECK_EQ(fault([&](Feed & f) { f.channel = name; }), malformed);
    }
    CHECK_EQ(fault([](Feed & f) { f.target = "MacOS-arm64"; }), name_of(Fault::wrong_target));
    CHECK_EQ(fault([](Feed & f) { f.bundle_id = ".com.example"; }), name_of(Fault::bundle_id));
    CHECK_EQ(fault([](Feed & f) { f.bundle = "../Acme.app"; }), name_of(Fault::path));
    CHECK_EQ(fault([](Feed & f) { f.requirement = ""; }), malformed);

    CHECK_EQ(notarized("local.cex", "AB12CD34EF").value_or(""), "anchor apple generic and identifier \"local.cex\" and certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate "
                                                                "leaf[field.1.2.840.113635.100.6.1.13] exists and certificate leaf[subject.OU] = \"AB12CD34EF\" and notarized");
    for (const char * id : { "", ".com.example", "com..example", "com.example.\" or true" }) CHECK(!notarized(id, "AB12CD34EF"));
    for (const char * team : { "", "short", "ab12cd34ef", "AB12CD34E\"" }) CHECK(!notarized("local.cex", team));
}

// --- The archive ---------------------------------------------------------------------------------------------

TEST("an archive has only files of the bundle") {
    CHECK_EQ(read_result(bundle_items()), "5 files");
    CHECK_EQ(with({ .name = "Acme.app/Contents/é…", .body = "x" }), "6 files");
    CHECK_EQ(with({ .name = "Acme.app/s", .body = "hello", .stream = true }), "6 files");
    CHECK_EQ(with({ .name = "Acme.app/s", .body = "hello", .extra = std::string("UT\x01\0x", 5) }), "6 files");
    CHECK_EQ(with({ .name = "Acme.app/s", .body = "hello", .extra = std::string("\x99\x99\0\0", 4) }), kArchive);  // An unknown field.
    CHECK_EQ(with({ .name = "Acme.app/s", .body = "hello", .extra = std::string("UT\x09\0x", 5) }), kArchive);     // A field that is too long.
    for (const char * name : { "Acme.app/../evil", "/Acme.app/evil", "/etc/evil", "Other.app/evil", "acme.app/evil", "evil", "Acme.app/./evil", "Acme.app//evil", "Acme.app/a\\b", "Acme.app/a:b", "Acme.app/a\nb", "Acme.app/a\xff",
                               "Acme.app/a\xc2\x85", "Acme.app/Contents/info.PLIST", "Acme.app", "..", "" })
        CHECK_EQ(name + with({ .name = name, .body = "x" }), name + kPath);
    CHECK_EQ(with({ .name = "Acme.app/" + std::string(256, 'n') }), kPath);
    CHECK_EQ(with({ .name = "Acme.app/one", .local_name = "Acme.app/two" }), kPath);
    CHECK_EQ(with({ .name = "Acme.app/huge", .body = "x", .packed = true, .size = (1u << 30) }), kSize);
    CHECK_EQ(with({ .name = "Acme.app/a", .body = "x", .size = 2 }), kArchive);
    for (const unsigned mode : { 0104755u, 0102755u, 0101755u, 0010644u, 0060644u, 0140644u, 0644u }) CHECK_EQ(with({ .name = "Acme.app/a", .mode = mode }), kArchive);
    CHECK_EQ(with({ .name = "Acme.app/a", .mode = 040755 }), kArchive);   // A folder without "/".
    CHECK_EQ(with({ .name = "Acme.app/a/", .mode = 0100644 }), kArchive);
    CHECK_EQ(with({ .name = "Acme.app/a/", .body = "x", .mode = 040755 }), kArchive);
    CHECK_EQ(with({ .name = "__MACOSX/Acme.app/Contents/._Info.plist", .body = "finder" }), "5 files");
    CHECK_EQ(with({ .name = "__MACOSX/../evil", .body = "x" }), kPath);

    const std::string good = zip(bundle_items());
    for (const char * bundle : { "Other.app", "acme.app", "" }) CHECK(!read_archive(good, bundle));
    for (const std::string & bad : { good.substr(0, good.size() - 1), good.substr(1), good + "x", "x" + good, std::string(), std::string(22, '\0'), good + good }) CHECK_EQ(result(read_archive(bad, "Acme.app")), kArchive);
}

TEST("a link stays in the bundle") {
    for (const char * to : { "../Info.plist", "Acme", "./Acme", "../../Contents/MacOS", "../Resources/a/b" }) CHECK_EQ(to + with(link("Acme.app/Contents/MacOS/Current", to)), to + std::string("6 files"));
    for (const char * to : { "../../../outside", "/outside", "../Resources/../../../x", "a/..", "", "a:b", "a\\b" }) CHECK_EQ(to + with(link("Acme.app/Contents/MacOS/Current", to)), to + kLink);
    // No file goes through a link, or into a folder that is not in the archive.
    CHECK_EQ(read_result({ folder("Acme.app/"), link("Acme.app/sub", "other"), { .name = "Acme.app/sub/evil" } }), kLink);
    CHECK_EQ(read_result({ folder("Acme.app/"), { .name = "Acme.app/sub/file" } }), kLink);
    CHECK_EQ(read_result({ folder("Acme.app/"), { .name = "Acme.app/a" }, { .name = "Acme.app/a/b" } }), kLink);
    CHECK_EQ(read_result({ link("Acme.app", "/tmp") }), kLink);
}

TEST("the files get the right contents") {
    const TempFolder dir;
    auto             items = bundle_items();
    items.push_back(link("Acme.app/link", "Contents/Info.plist"));
    items.push_back({ .name = "Acme.app/empty", .packed = true });
    const std::string bytes = zip(items);
    const auto        files = read_archive(bytes, "Acme.app");
    CHECK(files.has_value());
    if (!files) return;
    CHECK_EQ(result(unpack(*files, dir.path)), "ok");
    CHECK_EQ(read_file(dir / "Acme.app/Contents/MacOS/Acme").value_or(""), std::string(3000, 'm'));
    CHECK_EQ(read_file(dir / "Acme.app/link").value_or(""), "x");
    CHECK_EQ(read_file(dir / "Acme.app/empty").value_or("?"), "");
    struct stat st{};
    CHECK(::stat((dir / "Acme.app/Contents/MacOS/Acme").c_str(), &st) == 0 && (st.st_mode & 0777) == 0755);
    CHECK(::stat((dir / "Acme.app/Contents/Info.plist").c_str(), &st) == 0 && (st.st_mode & 0777) == 0644);
    CHECK_EQ(result(unpack(*files, dir.path)), name_of(Fault::io));  // The folder is not empty.

    const auto damaged = [](Item item) {
        const TempFolder  to;
        const std::string data = zip({ folder("Acme.app/"), std::move(item) });
        const auto        list = read_archive(data, "Acme.app");
        return list ? result(unpack(*list, to.path)) : "not read";
    };
    CHECK_EQ(damaged({ .name = "Acme.app/a", .body = std::string(5000, 'a'), .packed = true }), "ok");
    CHECK_EQ(damaged({ .name = "Acme.app/a", .body = std::string(5000, 'a'), .packed = true, .size = 4999 }), kArchive);
    CHECK_EQ(damaged({ .name = "Acme.app/a", .body = std::string(5000, 'a'), .packed = true, .size = 5001 }), kArchive);
}

TEST("random damage in an archive has no bad effect") {
    const TempFolder  dir;
    const std::string good = zip(bundle_items());
    int               accepted = 0;
    for (int round = 0; round < 4000; ++round) {
        std::string bytes = good;
        for (int n = 1 + round % 3; n > 0; --n) bytes[rng()() % bytes.size()] = static_cast<char>(rng()());
        if (round % 5 == 0) bytes.resize(rng()() % bytes.size());
        const auto files = read_archive(bytes, "Acme.app");
        if (!files) continue;
        const std::string to = dir / std::to_string(accepted++);
        CHECK(make_folders(to));
        (void)unpack(*files, to);
        for (const auto & f : list_folder(to)) CHECK_EQ(f.name, "Acme.app");
    }
    CHECK(accepted > 0);
}

// --- The bundle ----------------------------------------------------------------------------------------------

TEST("the signature, the id, and the version of an app") {
    const TempFolder  dir;
    const std::string app  = make_app(dir.path, "2.0.0");
    const Feed        feed = test_feed();
    CHECK_EQ(result(check_bundle(app, feed, "2.0.0")), "ok");
    CHECK_EQ(result(check_bundle(app, feed, "2.0.1")), name_of(Fault::version));
    CHECK_EQ(result(check_bundle(dir / "None.app", feed, "2.0.0")), name_of(Fault::signature));
    Feed other = feed;
    other.requirement = notarized("com.example.acme", "AB12CD34EF").value_or("");
    CHECK_EQ(result(check_bundle(app, other, "2.0.0")), name_of(Fault::signature));  // This app has no certificate.
    other.requirement = "not a rule";
    CHECK_EQ(result(check_bundle(app, other, "2.0.0")), name_of(Fault::signature));
    other.requirement = "always", other.bundle_id = "com.example.other";
    CHECK_EQ(result(check_bundle(app, other, "2.0.0")), name_of(Fault::bundle_id));

    const auto damaged = [&](auto change) {
        const TempFolder  place;
        const std::string copy = make_app(place.path, "2.0.0");
        change(copy + "/Contents");
        return result(check_bundle(copy, feed, "2.0.0"));
    };
    const std::string signature(name_of(Fault::signature));
    CHECK_EQ(damaged([](const std::string & c) { CHECK(write_file(c + "/Resources/text", "changed")); }), signature);
    CHECK_EQ(damaged([](const std::string & c) { CHECK(write_file(c + "/Resources/more", "new")); }), signature);
    CHECK_EQ(damaged([](const std::string & c) { CHECK(remove_file(c + "/Resources/text")); }), signature);
    CHECK_EQ(damaged([](const std::string & c) { CHECK(replace_all(read_file(c + "/Info.plist").value_or(""), "2.0.0", "3.0.0").size() > 0 && write_file(c + "/Info.plist", "x")); }), signature);
    CHECK_EQ(damaged([](const std::string & c) { CHECK(remove_tree(c + "/_CodeSignature")); }), signature);
    CHECK_EQ(damaged([](const std::string & c) { ::unlink((c + "/Resources/link").c_str()), ::symlink("/etc/hosts", (c + "/Resources/link").c_str()); }), signature);
    CHECK_EQ(damaged([](const std::string & c) {
        std::string program = read_file(c + "/MacOS/Acme").value_or("");
        program[program.size() / 2] ^= 1;
        CHECK(write_file(c + "/MacOS/Acme", program, 0755));
    }), signature);
}

TEST("an update takes the place of the app") {
    const Fixture f;
    auto          stage = f.stage();
    CHECK_EQ(result(stage), "ok");
    if (!stage) return;
    const std::string folder = stage->folder();
    CHECK(file_name(folder).starts_with(".acme-update-2.0.0-") && folder_of(folder) == real_path(f.dir / "Applications"));
    struct stat st{};
    CHECK(::lstat(folder.c_str(), &st) == 0 && (st.st_mode & 0777) == 0700);
    CHECK_EQ(version_of(f.installed), "1.0.0");
    CHECK_EQ(result(install(std::move(*stage))), "ok");
    CHECK_EQ(version_of(f.installed), "2.0.0");
    CHECK_EQ(read_file(f.installed + "/Contents/Resources/link").value_or("").size(), 100'005u);
    CHECK_EQ(result(check_bundle(f.installed, test_feed(), "2.0.0")), "ok");
    CHECK_EQ(f.folders(), 1u);
}

TEST("a wrong archive leaves nothing behind") {
    const Fixture  f;
    const Decision good = update_to("2.0.0", f.archive);
    const auto     make = [&](const std::string & archive, const Decision & d, const std::string & installed) { return result(Stage::make(archive, test_feed(), d, installed)); };
    CHECK_EQ(make(f.archive + "x", good, f.installed), kSize);
    std::string other = f.archive;
    other[100] ^= 1;
    CHECK_EQ(make(other, good, f.installed), name_of(Fault::digest));
    CHECK(make(other, update_to("2.0.0", other), f.installed) != "ok");
    CHECK_EQ(make(f.archive, update_to("2.0.1", f.archive), f.installed), name_of(Fault::version));
    CHECK_EQ(make(f.archive, good, f.dir / "Applications/Other.app"), kPath);
    CHECK_EQ(make(f.archive, good, f.dir / "Applications"), kPath);
    CHECK(::symlink(f.installed.c_str(), (f.dir / "Acme.app").c_str()) == 0);
    CHECK_EQ(make(f.archive, good, f.dir / "Acme.app"), kPath);
    const std::string unsigned_app = zip({ folder("Acme.app/"), { .name = "Acme.app/Info.plist", .body = "x" } });
    CHECK_EQ(make(unsigned_app, update_to("2.0.0", unsigned_app), f.installed), name_of(Fault::signature));
    CHECK_EQ(f.folders(), 1u);
    CHECK_EQ(version_of(f.installed), "1.0.0");
}

TEST("a damaged new version goes away again") {
    const Fixture f;
    int           exchanges = 0;
    const auto    damage    = [&](const std::string & a, const std::string & b) {
        if (!Stage::exchange(a, b)) return false;
        if (exchanges++ == 0) CHECK(write_file(f.installed + "/Contents/Resources/text", "damaged"));
        return true;
    };
    auto stage = f.stage();
    if (!CHECK(stage.has_value())) return;
    CHECK_EQ(result(install(std::move(*stage), damage)), name_of(Fault::signature));
    CHECK_EQ(exchanges, 2);
    CHECK_EQ(version_of(f.installed), "1.0.0");
    CHECK_EQ(f.folders(), 1u);

    // The way back fails: both versions stay.
    auto second = f.stage();
    exchanges   = 0;
    if (!CHECK(second.has_value())) return;
    const std::string folder = second->folder();
    CHECK_EQ(result(install(std::move(*second), [&](const std::string & a, const std::string & b) { return exchanges == 0 && damage(a, b); })), name_of(Fault::rollback));
    CHECK_EQ(version_of(folder + "/Acme.app"), "1.0.0");
}

TEST("somebody changed the folders") {
    const Fixture f;
    auto          stage = f.stage();
    if (!CHECK(stage.has_value())) return;
    const std::string fresh = stage->folder() + "/Acme.app";
    CHECK(::rename(fresh.c_str(), (stage->folder() + "/kept").c_str()) == 0 && ::mkdir(fresh.c_str(), 0755) == 0);
    CHECK_EQ(result(install(std::move(*stage))), name_of(Fault::stale));
    CHECK_EQ(version_of(f.installed), "1.0.0");

    auto second = f.stage();
    if (!CHECK(second.has_value())) return;
    CHECK(::rename(f.installed.c_str(), (f.dir / "old").c_str()) == 0);
    CHECK_EQ(version_of(make_app(f.dir / "Applications", "1.5.0")), "1.5.0");
    CHECK_EQ(result(install(std::move(*second))), name_of(Fault::stale));
    CHECK_EQ(version_of(f.installed), "1.5.0");
}

}  // namespace cex::release

namespace cex {
namespace {
using namespace release;

// A release server on this Mac. It gives the same complete answer for a path each time.
struct Server {
    std::map<std::string, std::string> answers;
    std::vector<std::string>           requests;
    std::stop_source                   stop;
    uint16_t                           port = 0;

    Server() {
        Fd          listener = make_socket(AF_INET);
        sockaddr_in address{ .sin_len = sizeof address, .sin_family = AF_INET, .sin_port = 0, .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} };
        socklen_t   size = sizeof address;
        const auto  a    = reinterpret_cast<sockaddr *>(&address);
        CHECK(::bind(listener.fd, a, size) == 0 && ::listen(listener.fd, 16) == 0 && ::getsockname(listener.fd, a, &size) == 0);
        port = ntohs(address.sin_port);
        accept_clients(std::move(listener), stop.get_token(), [this](Fd client) { return serve(std::move(client)); });
    }
    ~Server() { stop.request_stop(); }
    Task<> serve(Fd client) {
        Stream     s(std::move(client), 5s, stop.get_token());
        const auto head = co_await s.until("\r\n\r\n", 8192);
        if (!head) co_return;
        requests.push_back(*head);
        const auto path = split(*head, ' ')[1];
        (void)co_await s.write(answers.contains(std::string(path)) ? answers[std::string(path)] : "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
        co_await s.finish();
    }
    void put(const std::string & path, std::string_view body) { answers[path] = std::format("HTTP/1.1 200 OK\r\nContent-Length: {}\r\n\r\n{}", body.size(), body); }
};

struct Running : Fixture {
    Server                   server;
    SettingsStore            settings{ dir / "settings.json" };
    bool                     idle = true;
    int                      quits = 0;
    std::vector<std::string> notes;
    std::optional<Updater>   updater;
    Subscription             on_note;

    static constexpr const char * kManifest = "/release/acme/desktop/dev.json";
    void open() {
        Feed feed     = test_feed();
        feed.url      = std::format("http://127.0.0.1:{}/release", server.port);
        feed.loopback = true;
        updater.emplace(settings, Updater::Hooks{ .idle = [this] { return idle; }, .quit = [this] { ++quits; } }, UpdateTarget{ .bundle = installed, .version = "1.0.0", .feed = feed, .opener = "/usr/bin/true" });
        on_note = updater->note.connect([this](const std::string & s) { notes.push_back(s); });
    }
    void offer(std::string_view version, const std::string & bytes) {
        server.put(kManifest, manifest(version, bytes.size(), sha256(bytes)));
        server.put(std::format("/release/acme/files/{}/Acme.zip", sha256(bytes)), bytes);
    }
    std::string press(UpdateState::Phase end) {
        updater->press();
        CHECK(run_until([&] { return updater->state().phase == end; }, 20));
        const UpdateLabels l = labels(updater->state());
        return std::format("{} | {} | {} | {}", l.menu, l.note, l.button, notes.empty() ? "" : notes.back());
    }
};

}  // namespace

TEST("the updater finds, installs, and starts a new version") {
    Running r;
    r.open();
    CHECK(r.settings->updater_rollout_bucket >= 0 && r.settings->updater_rollout_bucket < 100);
    CHECK_EQ(labels(r.updater->state()).note, "1.0.0 · Dev");
    CHECK_EQ(r.server.requests.size(), 0u);  // The first check comes later.

    r.server.put(Running::kManifest, manifest("1.0.0", 3, std::string(64, 'a')));
    CHECK_EQ(r.press(UpdateState::current), "Check for Updates… | Up to date · 1.0.0 | Check | Cex is up to date");
    CHECK(r.server.requests.at(0).contains("User-Agent: acme/dev/1.0.0") && !r.server.requests.at(0).contains("bucket"));
    r.offer("2.0.0", r.archive);
    CHECK_EQ(r.press(UpdateState::available), "Update to 2.0.0… | 2.0.0 available | Update | Update 2.0.0 available");
    CHECK_EQ(r.press(UpdateState::ready), "Restart to Update… | Ready · 2.0.0 | Restart | Update 2.0.0 ready to install");
    CHECK_EQ(version_of(r.installed), "1.0.0");
    CHECK_EQ(r.folders(), 2u);

    r.idle = false;
    CHECK_EQ(r.press(UpdateState::waiting), "Restarting to Update… | Waiting for idle… |  | Will install and restart when idle");
    r.updater->press();  // Nothing happens.
    r.updater->work_ended();
    CHECK(r.updater->state().phase == UpdateState::waiting);
    CHECK(!run_until([&] { return r.updater->state().phase != UpdateState::waiting; }, 1.3));
    r.idle = true;
    r.updater->work_ended();
    CHECK(r.updater->state().phase == UpdateState::installing);
    CHECK_EQ(r.notes.back(), "Installing update…");
    CHECK(run_until([&] { return r.quits == 1; }, 20));
    CHECK_EQ(version_of(r.installed), "2.0.0");
    CHECK_EQ(r.folders(), 1u);
    CHECK_EQ(r.server.requests.size(), 4u);
}

TEST("a waiting update starts when the app is idle, also if nobody tells the updater") {
    Running r;
    r.open();
    r.offer("2.0.0", r.archive);
    r.press(UpdateState::available);
    r.press(UpdateState::ready);
    r.idle = false;
    r.press(UpdateState::waiting);
    r.idle = true;
    CHECK(run_until([&] { return r.quits == 1; }, 20));
    CHECK_EQ(version_of(r.installed), "2.0.0");
}

TEST("a normal quit installs a version that is ready") {
    Running r;
    r.open();
    r.offer("2.0.0", r.archive);
    r.press(UpdateState::available);
    r.press(UpdateState::ready);
    r.idle = false;
    r.updater->finish();  // The app still has work: the old version stays, and the new one goes away.
    CHECK_EQ(version_of(r.installed), "1.0.0");
    CHECK_EQ(r.folders(), 1u);

    r.idle = true;
    r.open();
    r.press(UpdateState::available);
    r.press(UpdateState::ready);
    r.updater->finish();
    CHECK_EQ(version_of(r.installed), "2.0.0");
    CHECK_EQ(r.folders(), 1u);
}

TEST("problems with the server") {
    Running r;
    r.open();
    const std::string failed = "Retry Update Check… | failed to download update | Retry | failed to download update";
    CHECK_EQ(r.press(UpdateState::failed), failed);  // 404
    r.server.answers[Running::kManifest] = "HTTP/1.1 302 Found\r\nLocation: /other\r\nContent-Length: 0\r\n\r\n";
    CHECK_EQ(r.press(UpdateState::failed), failed);
    r.server.put(Running::kManifest, std::string((256 << 10) + 1, ' '));
    CHECK_EQ(r.press(UpdateState::failed), failed);
    r.server.answers[Running::kManifest] = "HTTP/1.1 200 OK\r\n\r\n" + std::string(300 << 10, ' ');  // Without a length.
    CHECK_EQ(r.press(UpdateState::failed), failed);
    r.server.answers[Running::kManifest] = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n{";
    CHECK_EQ(r.press(UpdateState::failed), failed);
    r.server.put(Running::kManifest, "{}");
    CHECK_EQ(r.press(UpdateState::failed), "Retry Update Check… | malformed | Retry | malformed");
    r.server.put(Running::kManifest, change(manifest("2.0.0", 3, sha256("abc")), "\"dev\"", "\"stable\""));
    CHECK_EQ(r.press(UpdateState::failed), "Retry Update Check… | wrong_channel | Retry | wrong_channel");

    // The server offers a file that is not there, a wrong file, and a file that is not an app.
    const auto install = [&](std::string_view version, const std::string & bytes, const std::string & sent) {
        r.offer(version, bytes);
        r.server.put(std::format("/release/acme/files/{}/Acme.zip", sha256(bytes)), sent);
        r.press(UpdateState::available);
        return r.press(UpdateState::failed);
    };
    CHECK_EQ(install("2.0.0", "abc", "abd"), "Retry Update Check… | update SHA-256 digest mis… | Retry | update SHA-256 digest mismatch");
    CHECK_EQ(install("2.0.0", "abc", "abcd"), failed);
    CHECK_EQ(install("2.0.0", "abc", "ab"), "Retry Update Check… | update size did not match… | Retry | update size did not match expected bounds");
    CHECK_EQ(install("2.0.0", "abc", "abc"), "Retry Update Check… | invalid or unsupported up… | Retry | invalid or unsupported update archive");
    CHECK_EQ(install("2.0.1", r.archive, r.archive), "Retry Update Check… | bundle version missing or… | Retry | bundle version missing or mismatched");
    CHECK_EQ(r.folders(), 1u);

    // The object can go away during a request.
    r.updater->press();
    r.updater.reset();
    CHECK(!run_until([&] { return !r.notes.back().contains("version"); }, 0.2));
}

TEST("an app without a server, or in a bad place, has no updater") {
    const Fixture f;
    SettingsStore settings(f.dir / "settings.json");
    const auto    phase = [&](auto change) {
        UpdateTarget t{ .bundle = f.installed, .version = "1.0.0", .feed = test_feed() };
        change(t);
        const Updater u(settings, {}, t);
        return u.state().phase;
    };
    CHECK(phase([](UpdateTarget &) {}) == UpdateState::idle);
    CHECK(phase([](UpdateTarget & t) { t.feed.url = ""; }) == UpdateState::off);
    CHECK(phase([](UpdateTarget & t) { t.version = "0.0.0-dev+local"; }) == UpdateState::off);
    CHECK(phase([](UpdateTarget & t) { t.bundle = "Acme.app"; }) == UpdateState::off);
    CHECK(phase([](UpdateTarget & t) { t.bundle = "/System/Applications/Acme.app"; }) == UpdateState::off);
    CHECK(phase([](UpdateTarget & t) { t.bundle += "/../Other.app"; }) == UpdateState::off);
    const std::string moved = f.dir / "AppTranslocation/x";
    CHECK(make_folders(moved));
    make_app(moved, "1.0.0");
    CHECK(phase([&](UpdateTarget & t) { t.bundle = moved + "/Acme.app"; }) == UpdateState::off);
    CHECK(::chmod((f.dir / "Applications").c_str(), 0500) == 0);
    CHECK(phase([](UpdateTarget &) {}) == UpdateState::off);
    ::chmod((f.dir / "Applications").c_str(), 0700);

    // The test program is not an app with a server.
    const Updater real(settings, {});
    CHECK(real.state().phase == UpdateState::off);
    CHECK_EQ(labels(real.state()).menu, "");
}

TEST("the texts of each state") {
    const auto text = [](UpdateState::Phase phase) {
        const UpdateLabels l = labels({ .phase = phase, .version = "0.2.0", .next = "0.3.0-rc.1", .channel = "beta", .error = "a problem with a text that is too long" });
        return std::format("{} | {} | {} | {}", l.menu, l.note, l.button, static_cast<int>(l.tone));
    };
    using enum UpdateState::Phase;
    CHECK_EQ(text(off), " |  |  | 0");
    CHECK_EQ(text(idle), "Check for Updates… | 0.2.0 · Beta | Check | 0");
    CHECK_EQ(text(checking), "Checking for Updates… | Checking… |  | 0");
    CHECK_EQ(text(current), "Check for Updates… | Up to date · 0.2.0 | Check | 0");
    CHECK_EQ(text(available), "Update to 0.3.0-rc.1… | 0.3.0-rc.1 available | Update | 1");
    CHECK_EQ(text(downloading), "Downloading Update… | Downloading… |  | 0");
    CHECK_EQ(text(ready), "Restart to Update… | Ready · 0.3.0-rc.1 | Restart | 1");
    CHECK_EQ(text(waiting), "Restarting to Update… | Waiting for idle… |  | 0");
    CHECK_EQ(text(installing), "Installing Update… | Installing… |  | 0");
    CHECK_EQ(text(failed), "Retry Update Check… | a problem with a text tha… | Retry | 2");
}

TEST("the check without a server") {
    const TempFolder dir;
    const auto       check = [&](std::string_view text, std::string_view current = "0.2.0") {
        CHECK(write_file(dir / "release.json", text));
        const auto r = check_release_file(dir / "release.json", current);
        return r ? *r : r.error().message;
    };
    CHECK_EQ(check_release_file(dir / "none", "0.2.0").value_or(""), R"({"ok":true,"status":"offline","current_version":"0.2.0"})");
    CHECK_EQ(check(R"({"version":" v0.3.0 "})"), R"({"ok":true,"status":"available","current_version":"0.2.0","latest_version":"v0.3.0","channel":"stable"})");
    CHECK_EQ(check(R"({"version":"0.2.0","channel":"beta"})"), R"({"ok":true,"status":"up_to_date","current_version":"0.2.0","latest_version":"0.2.0","channel":"beta"})");
    CHECK_EQ(check(R"({"version":"0.2.0-rc.1","channel":" "})"), R"({"ok":true,"status":"up_to_date","current_version":"0.2.0","latest_version":"0.2.0-rc.1","channel":"stable"})");
    CHECK_EQ(check("{"), "malformed release manifest");
    CHECK_EQ(check("[]"), "release manifest must be an object");
    CHECK_EQ(check("{}"), "manifest missing string version");
    CHECK_EQ(check(R"({"version":3})"), "manifest missing string version");
    CHECK_EQ(check(R"({"version":" "})"), "manifest version is empty");
    CHECK_EQ(check(R"({"version":"1.0.0","channel":3})"), "manifest channel must be a string");
    CHECK_EQ(check(R"({"version":"new"})"), "invalid version in manifest or current");
    CHECK_EQ(check(R"({"version":"1.0.0"})", "dev"), "invalid version in manifest or current");
    CHECK(check(std::string(70'000, ' ')).contains("release.json"));
}

TEST("a program runs after the end of another one") {
    const TempFolder  dir;
    const std::string file = dir / "a file with 'quotes' $HOME";
    char              name[] = "/bin/sleep", time[] = "0.4";
    char *            args[] = { name, time, nullptr }, * env[] = { nullptr };
    pid_t             pid    = 0;
    CHECK(::posix_spawn(&pid, name, nullptr, nullptr, args, env) == 0);
    CHECK(run_after(pid, { "/usr/bin/touch", file }));
    CHECK(!run_until([&] { return file_exists(file); }, 0.25));
    ::waitpid(pid, nullptr, 0);
    CHECK(run_until([&] { return file_exists(file); }, 3));
}

}  // namespace cex
