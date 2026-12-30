#include "command.hpp"

namespace cex {
namespace {
using namespace router;

struct Cli {
    State                         state;
    Endpoint                      server;
    ReadParcel                    read;
    bool                          save_rule = false;
    std::vector<std::string_view> args = {};
    CommandResult                 result = {};

    void        line(std::string text) { (result.out += text) += '\n'; }
    void        error(std::string_view text, int code) { result.err += std::format("error: {}\n", text), result.code = code; }
    std::string arg(size_t i, std::string_view fallback = {}) const { return std::string(i < args.size() ? args[i] : fallback); }

    std::vector<Session> sessions() { return wait_for(fetch_sessions(server)).value_or(std::vector<Session>{}); }
    bool                 deliver(Order order) {
        const Outcome out = wait_for(send(state, server, read, std::move(order), now_ms()));
        out.ok ? line(out.text) : error(out.text, 1);
        return out.ok;
    }
    void save(const Config & config, std::string done) { state.save(config) ? line(std::move(done)) : error("failed to save config", 1); }

    void status() {
        const Config c = state.config();
        line(std::format("configured={} send={} auto={} delivery={} opencode={} retries={}", state.configured(), c.send_captures, name_of(c.auto_send), name_of(c.delivery),
                         wait_for(alive(server)), state.retries().size()));
    }
    void set() {
        if (args.size() < 2) return error("expected <auto|delivery|send> <value>", 2);
        Config            c     = state.config();
        const std::string value = lower_ascii(trim(args[1]));
        const auto        put   = [&]<class E>(E & to) {
            const auto v = parse_name<E>(value);
            return v ? to = *v, true : false;
        };
        if (args[0] == "send") c.send_captures = args[1] == "true" || args[1] == "1" || args[1] == "on";
        else if (!(args[0] == "auto" ? put(c.auto_send) : args[0] == "delivery" && put(c.delivery))) return void(result.code = 2);
        save(c, "ok");
    }
    void decide() {
        const Context  context{ .app = arg(0), .bundle_id = {}, .window_title = {}, .url = arg(1), .cwd = arg(2), .alias = arg(3) };
        const Decision d = router::decide(state.config(), context, sessions());
        if (d.kind == Decision::disabled) line("disabled host=" + host_of(context.url));
        else if (d.kind == Decision::deliver) line(std::format("deliver\t{}\t{}\t{}\t{}", d.session, name_of(d.reason), d.via(), d.title));
        else line(std::format("ask\t{}\t{}\t{}", d.session, name_of(d.reason), d.title));
    }
    void retry_all() {
        for (const Record & r : state.retries())
            deliver({ r.bundle_dir, r.capture_id, r.session, r.title, r.via, {} });
    }
    void undo() {
        if (args.empty()) return error("expected <capture_id>", 2);
        const int64_t now    = now_ms();
        const auto    record = state.take_undo(args[0], now);
        if (!record) return error(record.error().message, 1);
        state.log(*record, "undo_local", "dismissed local undo token", now);
        line(std::format("undo-cleared (local only; remote message already posted) {} ({})", record->capture_id, record->session));
    }
    void teach(bool learns) {
        if (args.size() < 2) return error("expected <app> <session_id> [url]", 2);
        Config        c = state.config();
        const Context context{ .app = arg(0), .bundle_id = {}, .window_title = {}, .url = arg(2), .cwd = {}, .alias = {} };
        const bool    was = refused(c, context, args[1]);
        learns ? learn(c, context, args[1], args[1], save_rule) : refuse(c, context, args[1]);
        save(c, learns ? std::format("learned (was_refused={})", was) : "refused");
    }

    void run(std::string_view name) {
        if (name == "status") status();
        else if (name == "sessions") {
            for (const Session & s : sessions()) line(std::format("{}\t{}\t{}", s.id, s.title, s.directory));
        } else if (name == "config") line(to_json(state.config()));
        else if (name == "set") set();
        else if (name == "decide") decide();
        else if (name == "send") args.size() < 2 ? error("expected <bundle_dir> <session_id> [title]", 2) : void(deliver({ arg(0), {}, arg(1), arg(2, args[1]), "cli", {} }));
        else if (name == "retries") {
            for (const Record & r : state.retries()) line(std::format("{}\t{}\t{}", r.capture_id, r.session, r.bundle_dir));
        } else if (name == "retry-all") retry_all();
        else if (name == "undo") undo();
        else if (name == "learn" || name == "refuse") teach(name == "learn");
        else result = { 2, {}, "usage: cex router <status|sessions|config|set|decide|send|retries|retry-all|undo|learn|refuse>\n" };
    }
};

}  // namespace

CommandResult router_command(CommandWords args, std::string folder, ReadParcel read) {
    const std::string_view name = args.empty() ? "status" : args[0];
    Cli                    cli{ State(std::move(folder)), find_endpoint(), std::move(read) };
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string_view a = args[i], value = i + 1 < args.size() ? args[i + 1] : "";
        if (a == "--save-rule") cli.save_rule = true;
        else if (a == "--dir" && ++i < args.size()) cli.state = State(std::string(value));
        else if (a == "--host" && ++i < args.size()) cli.server.host = lower_ascii(trim(value));
        else if (a == "--port" && ++i < args.size()) {
            cli.server.port = parse_typed<uint16_t>(value).value_or(0);
            if (cli.server.port == 0) return cli.error("invalid --port (expected 1..=65535)", 2), cli.result;
        } else if (a.starts_with("--")) return cli.error(std::format("unknown option '{}'", a), 2), cli.result;
        else cli.args.push_back(a);
    }
    cli.run(name);
    return std::move(cli.result);
}

}  // namespace cex
