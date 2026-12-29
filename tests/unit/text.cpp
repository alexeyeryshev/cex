#include "check.hpp"
#include "text/pipeline.hpp"
#include "text/steps.hpp"
#include "text/stop_phrase.hpp"
#include "text/unicode.hpp"
#include "text/vocabulary.hpp"

namespace cex {
namespace {

using Row  = std::pair<std::string_view, std::string_view>;  // A text, and the expected result.
using Here = std::source_location;

// Runs a step on a copy of the text.
template <class Step, class... More> std::string after(Step step, std::string_view text, const More &... more) {
    std::string t(text);
    step(t, more...);
    return t;
}
template <class Step> void check_rows(Step step, std::initializer_list<Row> rows, Here at = Here::current()) {
    for (const auto & [text, want] : rows) check::equal(after(step, text), want, text, at);
}
template <class Step> void check_same(Step step, std::initializer_list<std::string_view> texts, Here at = Here::current()) {
    for (const auto text : texts) check::equal(after(step, text), text, text, at);
}

std::string replaced(std::string_view text, std::string_view rules) {
    const auto  list = parse_replacements(rules);
    std::string t(text);
    steps::replace(t, steps::rules_of(list));
    return t;
}

// The settings with all optional steps off.
Settings plain_settings(std::string_view rules = {}) {
    Settings s;
    s.commands_enabled = s.cleanup_enabled = s.ax_continuation_enabled = s.app_modes_enabled = false;
    s.replacements = parse_replacements(rules);
    return s;
}
TextAction finish(std::string_view text, const Settings & s, const TextTarget & target = {}, const Continuation * before = nullptr, uint64_t activity = 0) {
    return finish_transcript(text, s, mode_for(s, target), target, before, activity);
}

// --- Unicode ---

TEST("letters and case of all scripts") {
    CHECK(is_alnum(U'z') && is_alnum(U'é') && is_alnum(U'я') && is_alnum(U'中') && is_alnum(U'٣') && is_alnum(U'한'));
    CHECK(!is_alnum(U'_') && !is_alnum(U'—') && !is_alnum(U'。') && !is_alnum(U'🚀') && !is_alnum(U' '));
    CHECK(equal_folded("ПРИВЕТ", "привет") && equal_folded("ΛΌΓΟΣ", "λόγος") && equal_folded("\u212Ailo", "kilo") && equal_folded("STRA\u1E9EE", "straße"));
    CHECK(!equal_folded("cafe", "café") && !equal_folded("cafe", "caf"));
    size_t i = std::string_view("a中\xFF").size();
    CHECK(previous_char("a中\xFF", i) == 0xFFFD && i == 4);
    CHECK(previous_char("a中\xFF", i) == U'中' && i == 1);
}

// --- Sentences ---

TEST("one space between two words") {
    check_rows(steps::collapse_spaces, { { "  hello   \t world  \n  line   two  ", "hello world\nline two" }, { " \n\n ", "" }, { "a\r\n\r\nb", "a\n\nb" }, { "", "" } });
}
TEST("sentences start with a capital, and small words are not doubled") {
    check_rows(steps::fix_sentences, {
        { "Are you back on Monday? when are you back?", "Are you back on Monday? When are you back?" },
        { "That's the exact blood logo. but you get the idea.", "That's the exact blood logo. But you get the idea." },
        { "Doesn't feel like old Hex. so yeah, closer.", "Doesn't feel like old Hex. So yeah, closer." },
        { "It's a a maxed out mini with a a red logo.", "It's a maxed out mini with a red logo." },
        { "Damn. Damn, damn, damn!", "Damn. Damn, damn, damn!" },
        { "Try e.g. macOS or v1. foo.blood now.", "Try e.g. macOS or v1. foo.blood now." },
        { "It works! \"yes,\" he said... then left", "It works! \"yes,\" he said... then left" },
    });
}
TEST("the first word gets a capital only if it is prose") {
    check_rows(steps::capitalize, { { "if the queue is empty.", "If the queue is empty." }, { "hello.", "Hello." }, { "we’re testing macOS.", "We’re testing macOS." }, { "a", "A" } });
    check_same(steps::capitalize, { "macOS settings", "iOS", "useState today", "https://example.org", "example.org", "user@example.org", "src/main", "/tmp", "--help", "build_id", "" });
}
TEST("a dictation continues the last dictation") {
    struct {
        std::string_view last, text, want;
    } const rows[] = {
        { "She said \"hello.\"", "then left", " Then left" },
        { "Wait,", "Please", " please" },
        { "Wait,", "API works", " API works" },
        { "Wait,", "I agree", " I agree" },
        { "Wait,", "I'm here", " I'm here" },
        { "first line\n", "hello", "Hello" },
        { "\n", "hello", "Hello" },
        { "  \r\n  ", "hello", "Hello" },
        { "   ", "hello", "hello" },
        { "pre-", "release", "release" },
        { "(", "note", "note" },
        { "we can", "keep going", " keep going" },
        { "we can", ", then stop", ", then stop" },
        { "質問？", "はい", "はい" },
    };
    for (const auto & r : rows) CHECK_EQ(after(steps::continue_dictation, r.text, r.last), r.want);
}
TEST("a dictation continues the text before the caret") {
    struct {
        std::string_view before, text, want;
    } const rows[] = {
        { "We should ", "Ship it today.", "ship it today." },
        { "We should", "Ship it today.", " ship it today." },
        { "Because ", "I'm ready.", "I'm ready." },
        { "Call the ", "API endpoint.", "API endpoint." },
        { "Built with ", "OpenCode today.", "OpenCode today." },
        { "All done.", "Next step.", " Next step." },
        { "All done. ", "Next step.", "Next step." },
        { "Line one\n", "Line two.", "Line two." },
        { "See (", "details)", "details)" },
        { "He said “", "Hello”", "Hello”" },
        { "今天天气", "很好", "很好" },
        { "你好，", "世界", "世界" },
        { "世界！", "こんにちは", "こんにちは" },
        { "本当？", "カタカナ", "カタカナ" },
        { "かな", "！", "！" },
        { "你好，", "Hello", " hello" },
        { "", "Hello", "Hello" },
    };
    for (const auto & r : rows) CHECK_EQ(after(steps::continue_at_caret, r.text, r.before), r.want);
}

// --- Rules ---

TEST("replacements: the leftmost, longest, and first rule wins") {
    CHECK_EQ(replaced("OPEN CODE and OpenCode; open café barcode", "open=>start;open code=>OpenCode;open code=>loser;OpenCode=>renamed;~code=>X;caf=>coffee"),
             "OpenCode and renamed; start café barX");
    CHECK_EQ(replaced("a b ab abc 中文🚀", "a=>b;b=>c;~中文=>漢字;~ab=>;~abc=>long"), "b c  long 漢字🚀");
    CHECK_EQ(replaced("prefoo and foo", "~foo => BAR"), "preBAR and BAR");
    CHECK_EQ(replaced("open code and OpenCode", "open code=>OpenCode"), "OpenCode and OpenCode");
    CHECK_EQ(replaced("nothing", ""), "nothing");
}
TEST("replacements: case does not matter in any script") {
    CHECK_EQ(replaced("Привет, как дела? Скажи привет.", "привет=>hello"), "hello, как дела? Скажи hello.");
    const std::string_view cyrillic = "работа=>work;ёлка=>tree;ПРИВЕТ=>hi;їжак=>hedgehog;є=>is;і=>and;ґанок=>porch";
    CHECK_EQ(replaced("Работа и работа, Ёлка и ёлка, привет!", cyrillic), "work и work, tree и tree, hi!");
    CHECK_EQ(replaced("Їжак Є І Ґанок / їжак є і ґанок", cyrillic), "hedgehog is and porch / hedgehog is and porch");
    const std::string_view latin = "café=>coffee;über=>over;naïve=>simple;łódź=>lodz;șarpe=>snake;țară=>country";
    CHECK_EQ(replaced("CAFÉ and Café and café", latin), "coffee and coffee and coffee");
    CHECK_EQ(replaced("Über, NAÏVE, Łódź, Șarpe, Țară", latin), "over, simple, lodz, snake, country");
    CHECK_EQ(replaced("ΑΛΦΑ και αλφα; ΛΌΓΟΣ, λόγος, λόγοσ", "αλφα=>alpha;λόγος=>word"), "alpha και alpha; word, word, word");
    // Equal characters with a different size in UTF-8.
    CHECK_EQ(replaced("\u212Ailo and \u017Fum and key and \u212Bng and STRA\u1E9EE!", "kilo=>K;sum=>S;\u212Aey=>KEY;ång=>ANG;straße=>street"), "K and S and KEY and ANG and street!");
    CHECK_EQ(replaced("\u212Aa!", "~\u212A=>short;~ka=>long;~KA=>loser"), "long!");
    CHECK_EQ(replaced("Привет мир и Привет", "привет=>first;ПРИВЕТ=>second;привет мир=>both"), "both и first");
}
TEST("replacements: whole words in any script") {
    check_same([](std::string & t) { t = replaced(t, "привет=>hello"); }, { "Приветствие и допривет и привет_1 и привет2" });
    CHECK_EQ(replaced("«Привет» “Привет” „Привет“ ‘Привет’ Привет—мир Привет… Привет\u00A0мир", "привет=>hello"), "«hello» “hello” „hello“ ‘hello’ hello—мир hello… hello\u00A0мир");
    CHECK_EQ(replaced("【Привет】Привет。", "привет=>hello"), "【hello】hello。");
    CHECK_EQ(replaced("Приветствие", "~привет=>hello"), "helloствие");
    CHECK_EQ(replaced("中文测试", "中文=>ZH"), "中文测试");
    CHECK_EQ(replaced("「中文」", "中文=>ZH"), "「ZH」");
    CHECK_EQ(replaced("café", "caf=>BAR"), "café");
}
TEST("replacements: a damaged text does no harm") {
    std::string bytes(64, ' ');
    for (int round = 0; round < 400; ++round) {
        for (char & c : bytes) c = static_cast<char>(rng()() % 3 ? "kK\xE2\x84\xAA\xC3\xA9 "[rng()() % 8] : rng()());
        const auto out = replaced(bytes, "~k=>x;~\u212Ak=>yy;é=>z");
        CHECK(out.size() <= bytes.size());
    }
}
TEST("snippets") {
    const auto snippets = parse_snippets("my email=>kit@example.com; shrug=>¯\\_(ツ)_/¯");
    std::string t       = "My email.";
    CHECK(steps::expand_snippets(t, snippets) && t == "kit@example.com");
    t = "\u3000My email.\u3000";  // The wide space of Japanese.
    CHECK(steps::expand_snippets(t, snippets) && t == "kit@example.com");
    t = "Write to my email or shrug, not to Xmy email.";
    CHECK(!steps::expand_snippets(t, snippets));
    CHECK_EQ(t, "Write to kit@example.com or ¯\\_(ツ)_/¯, not to Xmy email.");

    const auto expanded = [](std::string text, std::string_view list) { return steps::expand_snippets(text, parse_snippets(list)), text; };
    CHECK_EQ(expanded("Meet at Café, CAFÉ, or café.", "café=>coffee"), "Meet at coffee, coffee, or coffee.");
    CHECK_EQ(expanded("Über and über, not darüber.", "über=>over"), "over and over, not darüber.");
    CHECK_EQ(expanded("É and é and Élan", "é=>e"), "e and e and Élan");
    CHECK_EQ(expanded("a key", "\u212Aey=>KEY"), "a KEY");  // The Kelvin sign.
    CHECK_EQ(expanded("Meet at CAFÉ SPOT, then “café spot”", "café spot=>Corner Roasters"), "Meet at Corner Roasters, then “Corner Roasters”");
    CHECK_EQ(expanded("write one", "one=>two;two=>three"), "write three");
}
TEST("personal commands replace the whole text, and never run code") {
    const std::vector<TextCommand> commands = { { "sig", "  Sign Off  ", "Best,\nMe" }, { "dup", "sign off", "Second" },
                                                { "off", "date", "$(date)", false },    { "off-run", "run", "WRONG", false },
                                                { "code", "run", "$(whoami) `id` ~HOME; rm -rf /" } };
    check_rows([&](std::string & t) { steps::run_text_commands(t, commands); }, {
        { "  sign off\n", "Best,\nMe" },
        { "SIGN OFF", "Best,\nMe" },
        { "\u3000sign off\u00A0", "Best,\nMe" },
        { "sign off please", "sign off please" },
        { "  DATE ", "  DATE " },
        { "run", "$(whoami) `id` ~HOME; rm -rf /" },
    });
}

// --- Spoken commands ---

TEST("spoken commands") {
    check_rows(steps::apply_commands, {
        { "Hello. New line. Next", "Hello.\nNext" },
        { "One. New paragraph. Two.", "One.\n\nTwo." },
        { "one, line break, two", "one\ntwo" },
        { "a NEW LINE new line b", "a\n\nb" },
        { "one\u00A0new line\u00A0two", "one\ntwo" },
        { "He said open quote hi close quote.", "He said \"hi\"." },
        { "He said, Open quote, hello, close quote, and left.", "He said, \"hello\", and left." },
        { "open quote yes close quote then", "\"yes\" then" },
        { "He said quote hello unquote.", "He said \"hello\"." },
        { "Quote, something, unquote, and more", "\"something\", and more" },
        { "open quote a close quote and quote b unquote", "\"a\" and \"b\"" },
        // Spanish, with and without accents.
        { "Hola. Nuevo párrafo. Adiós.", "Hola.\n\nAdiós." },
        { "Hola. nuevo parrafo. Adiós.", "Hola.\n\nAdiós." },
        { "uno, nueva línea, dos", "uno\ndos" },
        { "uno NUEVA LINEA dos", "uno\ndos" },
        { "uno salto de línea dos", "uno\ndos" },
        { "dijo abre comillas hola cierra comillas", "dijo \"hola\"" },
        { "Dijo Abrir Comillas sí Cerrar Comillas y se fue", "Dijo \"sí\" y se fue" },
        { "Hola. New paragraph. Adiós.", "Hola.\n\nAdiós." },
    });
    check_same(steps::apply_commands, { "Can I get a quote for this", "quote unquote experts", "an unquote alone", "quotes and quoted text unquoted", "comillas", "una línea lineal", "dos parrafos nuevos",
                                        "nuevo parrafos", "The newline character", "a new liner", "renew line items", "line breaker", "open quotes", "Plain text, nothing to do.", "", "the new line-up",
                                        "the new paragraph's title" });
}
TEST("spoken quotes without the other commands") {
    check_rows(steps::apply_quotes, {
        { "quote weekly sync unquote", "\"weekly sync\"" },
        { "They said quote, check the parser. Unquote.", "They said \"check the parser.\"" },
        { "quote: Parser ready end quote.", "\"Parser ready\"." },
        { "quote, Parser ready, unquote,", "\"Parser ready\"," },
        { "quote Parser ready. end quote.", "\"Parser ready.\"" },
        { "quote are you ready? End quote.", "\"are you ready?\"" },
        { "quote stop! Unquote.", "\"stop!\"" },
        { "Quote weekly sync end quote.", "\"weekly sync\"." },
        { "quote new line period unquote", "\"new line period\"" },
        { "new line quote hello unquote period", "new line \"hello\" period" },
        { "quote one two three four five six seven eight nine ten eleven twelve unquote", "\"one two three four five six seven eight nine ten eleven twelve\"" },
    });
    check_same(steps::apply_quotes, { "Give me a quote before the end quote please", "self-quote hello unquote", "single-quote foo unquote", "Send me a quote. Don't unquote that string.",
                                      "quote hello\nworld unquote", "quote hello.\rEnd quote.", "quote hello end\rquote", "quote hello. A new sentence unquote", "quote", "quote unquote",
                                      "quote end quote", "quote hello quote world", "new line period", "quote hello unquote-able",
                                      "quote one two three four five six seven eight nine ten eleven twelve thirteen unquote" });
}
TEST("spoken symbols") {
    check_rows(steps::apply_symbols, {
        { "hashtag release", "#release" },
        { "my underscore variable", "my_variable" },
        { "done comma thanks", "done, thanks" },
        { "tag it hash sign release", "tag it #release" },
        { "mail me at sign home", "mail me @home" },
        { "well hyphen known", "well-known" },
        { "and slash or", "and/or" },
        { "one semicolon two", "one; two" },
        { "the list colon apples", "the list: apples" },
        { "Done, Comma, thanks.", "Done, thanks." },
        { "the list COLON.", "the list:" },
        { "a comma comma b", "a,, b" },
        { "😀comma next", "😀, next" },
        { "escríbeme a arroba casa", "escríbeme a @casa" },
        { "mi guion bajo variable", "mi_variable" },
        { "mi Guión Bajo variable", "mi_variable" },
        { "bien guión conocido", "bien-conocido" },
        { "uno punto y coma dos", "uno; dos" },
        { "hola coma gracias", "hola, gracias" },
        { "la lista dos puntos manzanas", "la lista: manzanas" },
        { "hola comma gracias", "hola, gracias" },
    });
    check_same(steps::apply_symbols, { "comas", "guiones largos", "un punto y aparte", "commas", "slashed prices", "hashtags everywhere", "a hash browns sign", "the colonel",
                                       "Plain text, nothing to do.", "", "hash\nsign example" });
}

// --- Style ---

TEST("filler words") {
    check_rows(steps::remove_fillers, {
        { "Um, let us uh ship it.", "Let us ship it." },
        { " um hi", " hi" },
        { "Keep this, um.", "Keep this." },
        { "umbrella is fine", "umbrella is fine" },
        { "Line one.\nUm, line two.", "Line one.\nLine two." },
        { "um", "" },
        { "Send it, um", "Send it" },
        { "Send it , um", "Send it ," },
        { "Home. Um.", "Home." },
    });
}
TEST("technical words") {
    check_rows(steps::write_tech_words, {
        { "push typescript to github on macos with sqlite json.", "push TypeScript to GitHub on macOS with SQLite JSON." },
        { "use nodejs, (vscode) and \"graphql\"", "use Node.js, (VS Code) and \"GraphQL\"" },
    });
    check_same(steps::write_tech_words, { "https://github.com/org/api_v2 and my_json_file", "json.parse and github.io", "" });
}
TEST("the period at the end") {
    check_rows(steps::drop_period, { { "Sounds good.", "Sounds good" }, { " ok.", " ok" }, { "Use v1.5.", "Use v1.5" } });
    check_same(steps::drop_period, { "Wait...", "Meet Dr.", "First sentence. Second.", "Line one\nLine two.", ".", "Plan B." });
    check_rows(steps::drop_chat_period, { { "Sounds good to me.", "Sounds good to me" } });
    check_same(steps::drop_chat_period, { "Sounds good?", "Wait...", "First sentence. Second sentence.", "one two three four five six seven eight nine ten eleven twelve thirteen.", "." });
}
TEST("the signature") {
    struct {
        std::string_view text, signature;
        bool             same_line;
        std::string_view want;
    } const rows[] = {
        { "Hello", "Thanks!", false, "Hello\nThanks!" }, { "Hello", "Thanks!", true, "Hello Thanks!" }, { "Hello Thanks!", "Thanks!", true, "Hello Thanks!" },
        { "   ", "Thanks!", false, "   " },              { "é", "x", false, "é\nx" },                   { "Hello", "Best,\nAlex", true, "Hello Best, Alex" },
    };
    for (const auto & r : rows) CHECK_EQ(after(steps::sign, r.text, r.signature, r.same_line), r.want);
}
TEST("styles") {
    struct {
        std::string_view text;
        Style            style;
        bool             cjk;
        std::string_view want;
    } const rows[] = {
        { "  keep   me  ", Style::verbatim, true, "keep   me" },
        { "hello中文", Style::polished, true, "hello 中文" },
        { "hello中文", Style::polished, false, "hello中文" },
        { "see https://a.org/中文 v2版", Style::polished, true, "see https://a.org/中文 v2 版" },
        { "한국어abc123かな", Style::polished, true, "한국어 abc123 かな" },
        { "We should ship it.", Style::casual, false, "we should ship it" },
        { "I am ready.", Style::casual, false, "I am ready" },
        { "first; second\nthird", Style::notes, false, "- first\n- second\n- third" },
        { "first\u3000\n\u3000second", Style::notes, false, "- first\n- second" },
        { "bullet point: milk bullet point eggs", Style::notes, false, "- milk\n- eggs" },
        { "  plain notes  ", Style::notes, false, "plain notes" },
        { "  \t ", Style::polished, true, "" },
        { "Sounds good to me.", Style::casual, false, "sounds good to me" },
        { "First sentence. Second sentence.", Style::casual, false, "first sentence. Second sentence." },
        { "Wait! Really.", Style::casual, false, "wait! Really." },
        { "Ready? Let us go.", Style::casual, false, "ready? Let us go." },
        { "Line one\nLine two.", Style::casual, false, "line one\nLine two." },
        { "Line one\rLine two.", Style::casual, false, "line one\rLine two." },
        { "Use e.g.", Style::casual, false, "use e.g." },
        { "Wait...", Style::casual, false, "wait..." },
        { ".", Style::casual, false, "." },
    };
    for (const auto & r : rows) CHECK_EQ(after(steps::apply_style, r.text, r.style, r.cjk), r.want);
}

// --- The stop phrase ---

TEST("the stop phrase at the end of the text") {
    const auto removed = [](std::string_view text, std::string_view phrase = "stop dictation") {
        std::string t(text);
        StopPhrase(phrase).remove_from(t);
        return t;
    };
    const Row rows[] = {
        { "we ship friday. stop dictation.", "we ship friday." },
        { "we ship friday, Stop, Dictation!", "we ship friday" },
        { "we ship friday; stop dictation", "we ship friday" },
        { "we ship friday: STOP   DICTATION.", "we ship friday" },
        { "we ship friday — stop dictation", "we ship friday" },
        { "we ship friday – stop dictation", "we ship friday" },
        { "we ship friday,\u3000stop dictation", "we ship friday" },
        { "we ship friday stop—dictation", "we ship friday" },
        { "we ship friday? stop dictation", "we ship friday?" },
        { "we ship friday! stop dictation.", "we ship friday!" },
        { "we ship friday., stop dictation", "we ship friday." },
        { "Café déjà vu — stop dictation", "Café déjà vu" },
        { "ship 🚀 — stop dictation", "ship 🚀" },
        { "  stop dictation!  ", "" },
        { "stop dictation...", "" },
    };
    for (const auto & [text, want] : rows) CHECK_EQ(removed(text), want);
    for (const auto text : { "stop dictation please", "stops dictation", "stop dictations", "unstoppable dictation", "stop-dictation", "", "dictation", "we ship friday.", "hello stop dictation বাংলা",
                             "hello stop dictation தமிழ்" })
        CHECK_EQ(removed(text), text);
    CHECK_EQ(removed("Café déjà Café STOP.", "café stop"), "Café déjà");
    CHECK_EQ(removed("go dont Stop Dictation", "don't stop dictation"), "go");
    CHECK_EQ(removed("go don’t stop dictation", "don't stop dictation"), "go");
}
TEST("the live stop phrase counts after two equal results") {
    StopPhrase stop("stop dictation");
    CHECK(!stop.hears("we ship friday. stop") && !stop.hears("we ship friday. stop dictation") && !stop.heard());
    CHECK(stop.hears("we ship friday. stop dictation.") && stop.heard());
    CHECK(!stop.hears("we ship friday. stop dictation.") && !stop.after_silence());

    StopPhrase unsure("stop dictation");
    for (const auto text : { "friday. stop dictation", "friday. stop dictation please", "friday. stop dictation", "friday. stops dictation" }) CHECK(!unsure.hears(text));
    CHECK(!unsure.after_silence() && !unsure.heard());

    StopPhrase silence("stop dictation");
    CHECK(!silence.after_silence() && !silence.hears("friday. stop dictation") && silence.after_silence() && silence.heard());
}
TEST("a stop phrase has two words and six letters") {
    CHECK_EQ(check_stop_phrase("  Stop \t\r\n  Dictation  ").value_or(""), "Stop Dictation");
    CHECK_EQ(check_stop_phrase("over and out").value_or(""), "over and out");
    for (const auto bad : { "", "nope", "a b", "123 456", "１２３ ４５６", "١٢٣ ٤٥٦" }) CHECK(!check_stop_phrase(bad));
    std::string many = "stop ";
    for (int i = 0; i < 80; ++i) many += "é";
    CHECK(check_stop_phrase(many)->size() == 119 && valid_utf8(*check_stop_phrase(many)));
    std::string text = "go. Stop dictation.";
    StopPhrase("nope").remove_from(text);  // The phrase is not valid, so the default phrase applies.
    CHECK_EQ(text, "go.");
}

// --- Modes ---

TEST("the host of a web address") {
    const Row rows[] = {
        { "https://WWW.Example.COM:8443/path?q=1#frag", "example.com" }, { "http://user:pass@WWW.Sub.Example.com./x", "sub.example.com" }, { "Example.COM", "example.com" },
        { "www.example.com.", "example.com" },  { "ftp://example.com", "" },     { "https://example.com/a b", "" }, { "  example.com ", "" }, { "", "" },
        { "https://[::1]:8080/a", "[::1]" },    { "https://[::2]/a", "[::2]" },  { "https://[unclosed/", "" },      { "пример.рф", "пример.рф" },
        { "café.🔥.example/path", "café.🔥.example" }, { "HTTP://www.日本語.jp:8080/", "日本語.jp" },
    };
    for (const auto & [url, want] : rows) CHECK_EQ(host_of(url), want);
}
TEST("the mode for an app or a website") {
    Settings s;
    const auto name = [&](std::string_view app, std::string_view bundle, std::string_view host = {}) {
        return mode_for(s, { .app = std::string(app), .bundle_id = std::string(bundle), .host = std::string(host) }).name;
    };
    CHECK_EQ(name("Notes", "com.apple.Notes"), "");  // The user did not change the modes.
    const Mode global{ .id = "global", .name = "Global", .global = true };
    s.dictation_modes = { global, { .name = "Slack", .apps = { "Slack" } }, { .name = "Docs", .hosts = { "docs.example.com", ".example.org" } } };
    CHECK_EQ(name("Slack", "", "https://DOCS.example.com:8443/x"), "Docs");
    CHECK_EQ(name("Notes", "", "https://api.example.org/x"), "Docs");
    CHECK_EQ(name("", "com.tinyspeck.slackmacgap", "https://unknown.test/x"), "Slack");
    CHECK_EQ(name("Notes", "", "https://unknown.test/x"), "Global");
    s.app_modes_enabled = false;
    CHECK_EQ(name("Slack", ""), "");

    s                 = {};
    s.dictation_modes = { { .name = "Slack", .apps = { "Slack" } } };
    CHECK_EQ(name("Other", "", "https://unknown.test/x"), "");
    s.dictation_modes = { { .name = "Short", .hosts = { ".com" } }, { .name = "Long", .hosts = { ".example.com" } } };
    CHECK_EQ(name("", "", "https://docs.example.com/a"), "Long");

    s.dictation_modes = { global, { .name = "Messages", .apps = { "Messages" } }, { .name = "Code", .apps = { "Visual Studio Code.app" } }, { .name = "Mail", .apps = { "Mail" } } };
    CHECK_EQ(name("Messages", "com.apple.MobileSMS"), "Messages");
    CHECK_EQ(name("Visual Studio Code", "com.microsoft.VSCode"), "Code");
    CHECK_EQ(name("Mail", "com.apple.mail"), "Mail");
    CHECK_EQ(name("Proton Mail", "ch.protonmail.desktop"), "Global");
    s.dictation_modes = { global, { .name = "Proton", .apps = { "ch.protonmail.desktop" } }, { .name = "Example", .apps = { "com.example.app" } } };
    CHECK_EQ(name("Proton Mail", "ch.protonmail.desktop"), "Proton");
    CHECK_EQ(name("Other", "com.example.other"), "Global");
    CHECK_EQ(name("Example", "com.example.app"), "Example");
}

// --- The whole pipeline ---

TEST("the form, the replacements, and the continuation") {
    const auto       s = plain_settings("open code => OpenCode; cpp => C++; caf => coffee; ~foo => BAR");
    const TextTarget notes{ .bundle_id = "com.app.Notes" };
    CHECK_EQ(finish("  hello   open code, café!  ", s, notes).text, "Hello OpenCode, café!");
    CHECK_EQ(finish("prefoo", s, notes).text, "preBAR");
    CHECK_EQ(plain_transcript("  if   prefoo is\topen code. yes. ", s), "If preBAR is OpenCode. Yes.");

    Continuation last{ "hello OpenCode,", "com.app.Notes", 1 };
    CHECK_EQ(finish("Built with cpp.", s, notes, &last, 1).text, " built with C++.");
    CHECK_EQ(finish("fresh", s, notes, &last, 2).text, "Fresh");               // The user pressed a key.
    CHECK_EQ(finish("fresh", s, { .bundle_id = "other" }, &last, 1).text, "Fresh");  // Another app.
    last.text = "He said \"Hello.\"";
    CHECK_EQ(finish("next thought", s, notes, &last, 1).text, " Next thought");
}
TEST("commands and snippets in a dictation") {
    Settings s;
    s.snippets = parse_snippets("my email=>kit@example.com; shrug=>¯\\_(ツ)_/¯");
    CHECK_EQ(finish("My email.", s).text, "kit@example.com");
    CHECK_EQ(finish("First line new line second line", s).text, "First line\nsecond line");
    CHECK_EQ(finish("Para one new paragraph Para two", s).text, "Para one\n\nPara two");
    CHECK(finish("Scratch that.", s).kind == TextAction::Kind::undo && finish("undo last dictation", s).kind == TextAction::Kind::undo);
    CHECK_EQ(finish("Newline.", s).text, "\n");
    CHECK_EQ(finish("Use a newline here.", s).text, "Use a newline here.");
    // The space at the start of a continuation stays.
    const Continuation last{ "We ship.", "", 0 };
    CHECK_EQ(finish("And you can share it.", s, {}, &last).text, " And you can share it.");
    CHECK_EQ(finish("My email.", s, {}, &last).text, " kit@example.com");

    s.commands_enabled = false;
    CHECK_EQ(finish("Say new line please", s).text, "Say new line please");
    CHECK_EQ(finish("Scratch that.", s).text, "Scratch that.");
    CHECK_EQ(finish("Say quote yes unquote", s).text, "Say \"yes\"");
    s.spoken_formatting_enabled = true;
    CHECK_EQ(finish("Say new line please", s).text, "Say\nplease");
    CHECK(finish("  ", s).kind == TextAction::Kind::nothing);
}
TEST("the history gets the text of the mode") {
    Settings s;
    s.personal_commands = { { "c", "yo", "hello there" } };
    s.dictation_modes   = { { .name = "Chat", .apps = { "com.example.chat" }, .style = Style::casual, .send = true, .replacements = { { "foo", "bar" } } } };
    const TextTarget chat{ .bundle_id = "com.example.chat" };
    auto             a = finish("Foo.", s, chat);
    CHECK(a.text == "bar" && a.send);
    a = finish("Foo.", s, { .bundle_id = "other" });
    CHECK(a.text == "Foo." && !a.send);
    s.app_modes_enabled = false;
    CHECK_EQ(finish("Foo.", s, chat).text, "Foo.");
    CHECK_EQ(finish("yo", s, chat).text, "hello there");
    s.personal_commands[0].text = "";  // A command can also remove the text. Then the app pastes nothing and stores nothing.
    CHECK(finish("yo", s, chat).kind == TextAction::Kind::nothing);
    s.commands_enabled = false;
    CHECK_EQ(finish("yo", s, chat).text, "Yo");
}
TEST("Return after the paste") {
    Settings s;
    CHECK(finish("yes", s, { .bundle_id = "ai.opencode.desktop" }).send && finish("yes", s, { .bundle_id = "Anomaly.opencode-rune" }).send);
    CHECK(!finish("yes", s, { .bundle_id = "com.apple.Terminal" }).send && !finish("yes", s).send);
    s.auto_submit_apps = { "com.apple.Terminal" };
    CHECK(finish("yes", s, { .bundle_id = "com.googlecode.iterm2" }).send);
}
TEST("chat apps, the caret, the screen, and the stop phrase") {
    Settings s;
    CHECK_EQ(finish("Sounds good to me.", s, { .bundle_id = "com.tinyspeck.slackmacgap" }).text, "Sounds good to me");
    CHECK_EQ(finish("Sounds good to me.", s, { .bundle_id = "com.apple.mail" }).text, "Sounds good to me.");
    CHECK_EQ(finish("Ship it.", s, { .before_caret = "We should" }).text, " ship it.");
    CHECK_EQ(finish("See dot scope.", s, { .screen_words = { "DotScope" } }).text, "See DotScope.");
    StopPhrase stop("stop dictation");
    const auto text = [&] { return finish_transcript("We ship, stop dictation.", s, {}, {}, nullptr, 0, &stop).text; };
    CHECK_EQ(text(), "We ship, stop dictation.");  // The live text did not have the phrase: the user can talk about it.
    stop.hears("We ship, stop dictation"), stop.hears("We ship, stop dictation.");
    CHECK_EQ(text(), "We ship");
}
TEST("the clipboard phrase") {
    Settings s;
    int      reads = 0;
    const auto with = [&](std::string text, std::string_view phrase, std::string clipboard) {
        s.clipboard_phrase_text = phrase;
        insert_clipboard(text, s, [&] { return ++reads, clipboard; });
        return text;
    };
    CHECK_EQ(with("See paste clipboard now", "paste clipboard", "x"), "See paste clipboard now");
    s.clipboard_phrase_enabled = true;
    CHECK_EQ(with("Check paste please", "paste", "x"), "Check paste please");
    CHECK_EQ(with("café", "fe fe", "ok"), "café");
    CHECK(reads == 0);  // Without the phrase, the app does not read the clipboard.
    CHECK_EQ(with("See Paste Clipboard now", "paste clipboard", " hello  world\n"), "See \"hello  world\" now");
    CHECK_EQ(with("éé paste clipboard", "paste clipboard", "ok"), "éé \"ok\"");
    CHECK_EQ(with("paste clipboard", "paste clipboard", std::string(20'000, 'x')), "paste clipboard");
}
TEST("a pipeline step never damages UTF-8") {
    Settings s = plain_settings("é=>e;~中=>zh");
    s.commands_enabled = s.cleanup_enabled = s.ax_continuation_enabled = s.app_modes_enabled = true;
    s.spoken_symbols_enabled = s.filler_words_enabled = s.tech_words_enabled = s.strip_trailing_period = true;
    s.snippets = parse_snippets("quote=>«q»");
    s.dictation_modes[0].style = Style::casual;
    const std::string_view parts[] = { "é", "中", "🚀", " ", "quote", " unquote", "new line", ".", ",", "um ", "hello", "I", "’", "-", "\n", " comma ", "ſ", "\xE4\xB8", "Dot" };
    for (int round = 0; round < 3'000; ++round) {
        std::string text;
        for (auto n = rng()() % 14; n > 0; --n) text += parts[rng()() % std::size(parts)];
        const auto action = finish(prepare_transcript(text), s, { .before_caret = std::string(parts[rng()() % 17]), .screen_words = { "DotScope", "中文é" } });
        CHECK(valid_utf8(action.text));
    }
}
TEST("a noise has no words") {
    CHECK(has_words("ok") && has_words("...café") && has_words("好") && !has_words("  ... !? ") && !has_words("… 。「」") && !has_words(""));
}

// --- Vocabulary ---

TEST("terms and their sounds") {
    CHECK_EQ(make_term("  Blood\t  Hex \n").term, "Blood Hex");
    CHECK(make_term(" \t\n ").term.empty());
    CHECK_EQ(sounds_text(make_term("Open Code", " open code , open   code, OPEn CODE, codex, K8s, k8s, ,  kubectl ")), "codex, K8s, kubectl");
    CHECK(make_term("Open Code", "  , , ").sounds_like.empty());
    const auto many = make_term("term", "a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, a19, a20").sounds_like;
    CHECK(many.size() == kMaxSounds && many.front() == "a1" && many.back() == "a16");

    std::vector<Term>       terms  = { { "Blood Hex", { "blood hacks" } } };
    const std::vector<Term> more   = { { "blood   hex", { "blud hex" } }, { "OpenCode", {} }, { " ", {} } };
    const std::vector<Term> merged = { { "Blood Hex", { "blood hacks", "blud hex" } }, { "OpenCode", {} } };
    merge_terms(terms, more);
    CHECK(terms == merged);

    // A term is stronger than the sound of another term.
    Settings s;
    s.vocabulary = { { "Acme", { "Apple" } }, { "Apple", {} }, { "OpenCode", { "open code" } } };
    CHECK_EQ(plain_transcript("APPLE and open code by acme", s), "Apple and OpenCode by Acme");
}
TEST("the rules of the terms") {
    // The first rule for a phrase wins, and case does not matter in any script.
    const std::vector<Term> terms = { { "Café", { "shared", "\u212Aelvin", "ſong", "λόγος", "µs", "İstanbul" } },
                                      { "CAFÉ", { "SHARED", "kelvin", "song", "λόγοσ", "\u03BCs", "istanbul" } },
                                      { "Straße", { "STRAẞE", "STRASSE" } },
                                      { "Shared", { "café" } } };
    CHECK_EQ(count_term_rules(terms, {}), 10u);
    CHECK(has_phrase(terms, "KELVIN") && has_phrase(terms, "strasse") && !has_phrase(terms, "strase") && !has_phrase({}, "café"));

    std::vector<Replacement> rules = { { "CAFÉ", "Café" }, { "Kelvin", "Café" }, { "SONG", "Café" }, { "ΛΌΓΟΣ", "Café" }, { "\u03BCs", "Café" }, { "STRAẞE", "Straße" }, { "STRASSE", "Straße" }, { "İstanbul", "Café" },
                                       { "istanbul", "Café" }, { "istanbul", "CAFÉ" }, { "shared", "Café" }, { "SHARED", "Shared" }, { "kelvin", "CustomKelvin" }, { "plain", "Plain" }, { "song", "Café", false } };
    remove_doubles(rules, terms);
    const std::vector<Replacement> left = { { "istanbul", "Café" }, { "shared", "Café" }, { "kelvin", "CustomKelvin" }, { "plain", "Plain" }, { "song", "Café", false } };
    CHECK(rules == left);
    CHECK_EQ(count_term_rules(terms, rules), 6u);  // The user has a rule for four of them.
    remove_doubles(rules, {});
    CHECK(rules == left);
}
TEST("terms in CSV and .hexwords files") {
    const std::vector<Term> terms = { { "Hello, world", { "hello world", "hey, there", "say \"hi\"" } }, { "привет", { "café", "日本語", "🎙️🔥", "cafe\u0301" } } };
    const auto              csv   = print_csv(terms);
    CHECK(csv.starts_with("term,sounds_like\n\"Hello, world\","));
    CHECK(parse_csv(csv) == terms && parse_csv("\uFEFF" + csv) == terms);
    const std::vector<Term> rows = { { "term", { "turm" } }, { "Blood", { "blud" } } };
    CHECK(parse_csv("term,turm\r\nBlood,blud\r\n") == rows);  // The first line is not a header.

    const std::vector<Term> quoted = { { "Open \"Code\"", { "open code" } }, { "Back\\slash", {} } };
    CHECK(parse_hexwords(print_hexwords(quoted)).value() == quoted && parse_hexwords(print_hexwords(terms)).value() == terms);
    for (const auto bad : { R"({"version":2,"terms":[]})", "not json", R"({"version":1,"terms":[{"term":5}]})", R"({"version":1})", R"({"version":1,"terms":[{"term":"a","soundsLike":[1]}]})" })
        CHECK(!parse_hexwords(bad));
}
TEST("the parts of a name") {
    const Row rows[] = { { "DotScope", "Dot|Scope" }, { "hex_dsp", "hex|dsp" }, { "hex-v4", "hex|v4" }, { "HTTPServer", "HTTP|Server" }, { "iPhone15Pro", "i|Phone15|Pro" },
                         { "_foo__bar_", "foo|bar" }, { "Dot Scope", "Dot Scope" }, { "", "" } };
    for (const auto & [name, parts] : rows) CHECK_EQ(join(spoken_parts(name), "|"), parts);
}
TEST("words on the screen") {
    const auto words = screen_words("blood-hex — dot_scope.blood\nfn DotScope.motion_pose(sc: DotScope) -> HudMotionPose\nWarmModelManager hex_dsp Parakeet hex-v4");
    CHECK(words.size() >= 5);
    check_rows([&](std::string & t) { write_screen_words(t, words); }, {
        { " check dot scope and warm model manager in hex dsp on parakit.", " check DotScope and WarmModelManager in hex_dsp on Parakeet." },
        { "this is just a normal sentence.", "this is just a normal sentence." },
        { "", "" },
    });
}
TEST("the vocabulary of the speech model") {
    Settings s;
    s.replacements = parse_replacements("opencode=>OpenCode\nopen code=>OpenCode\nпривет=>hello\ncafe\t=>café\nits=>it’s — fine\nnihongo=>日本語\n~мир|дом=>привет\tмир\nx=>");
    s.vocabulary   = { { "Dax", { "dacks" } } };
    const std::vector<std::string> screen = { "Dax", "DotScope", "привет", "café_bar", "日本語" };
    auto                           list   = speech_vocabulary(s, screen);
    const auto                     entry  = [&](std::string_view text) {
        const auto e = std::ranges::find(list, text, &SpeechTerm::text);
        return e == list.end() ? std::string("-") : std::format("{}{}", e->from_screen ? "screen:" : "", join(e->sounds_like, "|"));
    };
    CHECK_EQ(entry("OpenCode"), "open code");
    CHECK_EQ(entry("hello"), "привет");
    CHECK_EQ(entry("café"), "cafe");
    CHECK_EQ(entry("it’s — fine"), "its");
    CHECK_EQ(entry("日本語"), "screen:nihongo");
    CHECK_EQ(entry("привет мир"), "мир|дом");
    CHECK_EQ(entry("Dax"), "screen:dacks");
    CHECK_EQ(entry("DotScope"), "screen:dot scope");
    CHECK_EQ(entry("café_bar"), "screen:café bar");
    s.screen_vocab_enabled = false;
    CHECK(std::ranges::none_of(speech_vocabulary(s, screen), &SpeechTerm::from_screen));
    s.replacements = parse_replacements("dacks=>x;kube=>Kubernetes;KUBE=>Cube");  // The first rule for a sound counts, as in the text.
    list           = speech_vocabulary(s);
    CHECK(list.size() == 2 && entry("Kubernetes") == "kube" && entry("Dax").empty());
}
TEST("corrections of the user") {
    Settings s;
    s.replacements = { { "known", "Known" } };
    struct {
        std::string_view pasted, now, wrong, right;
    } const rows[] = {
        { "I am testing blood hacks right now", "Some earlier line. I am testing Blood Hex right now", "blood hacks", "Blood Hex" },
        { "open dotscope please", "open DotScope please", "dotscope", "DotScope" },
        { "the weather is sunny today", "the weather is catastrophic today", "", "" },
        { "this is known here", "this is Known here", "", "" },
        { "nothing changed here", "nothing changed here", "", "" },
        { "word", "Word", "", "" },
    };
    for (const auto & r : rows) CHECK(find_correction(r.pasted, r.now, s).value_or(Correction{}) == Correction{ std::string(r.wrong), std::string(r.right) });
}

}  // namespace
}  // namespace cex
