#include "check.hpp"

#include "base/json.hpp"
#include "base/paths.hpp"
#include "cleanup/cleanup.hpp"
#include "cleanup/decoder.hpp"
#include "cleanup/numbers.hpp"
#include "cleanup/tokenizer.hpp"
#include "cleanup/words.hpp"

namespace cex {
namespace {

using namespace cleanup;
using namespace std::string_view_literals;
using Row  = std::pair<std::string_view, std::string_view>;  // A text, and the expected result.
using Here = std::source_location;

// --- Words ---

TEST("the words and the spaces between them are the whole text") {
    for (const std::string_view text : { "So—um—the", "嗯，useState很好。", "a--um–b", "--no-verify follow-up", "https://x.test/a--b?q=中 a@b.test", "“hello,”\tworld!  ", "a — b", "x\u3000y", "",
                                         "—", "bad \xFF\xC3 end" }) {
        std::string all;
        for (const auto & [core, gap] : split_atoms(text)) (all += core) += gap;
        CHECK_EQ(all, text);
    }
}
TEST("a dash ends a word, and an address stays in one part") {
    struct {
        std::string_view text, words;
    } const rows[] = {
        { "So—um—the", "So|um|the" },
        { "yes--no a -- b", "yes|no|a|--|b" },
        { "--no-verify now", "--no-verify|now" },
        { "https://x.test/a--b?q=中 a--b@c.d", "https://x.test/a--b?q=中|a--b@c.d" },
        { "嗯，好 ok", "嗯|，|好|ok" },
    };
    for (const auto & [text, words] : rows) CHECK_EQ(join(split_atoms(text) | std::views::transform(&Atom::core), "|"), words);
    CHECK_EQ(join(split_atoms("So—um — the ") | std::views::transform(&Atom::for_model), "|"), "So—|um —|the");
}
TEST("code, names, and numbers keep their marks and their case") {
    for (const std::string_view word : { "useState", "--no-verify", "foo/bar.ts", "a@b.c", "C:\\x", "foo_bar", "`x`", "well-known", "v1.2", "node.js", "e.g.", "24px", "好" })
        CHECK(keeps_marks(word) && keeps_case(word));
    for (const std::string_view word : { "today.", "Hello", "it’s", "\"yes\"", "NASA", "" }) CHECK(!keeps_marks(word) && !keeps_case(word));
    CHECK(!keeps_marks("15,") && keeps_case("15,"));
    CHECK_EQ(bare("“Don’t,”"), "don't");
    CHECK(ends_sentence("done.”") && ends_sentence("what?)") && !ends_sentence("done,") && !ends_sentence(""));
}

// The deletions as one letter for each word: "." stays, "o" opener, "f" filler, "r" restart, "c" correction.
std::string kept(std::string_view text, std::string_view letters) {
    static constexpr std::string_view kLetters = ".ofrc";
    auto edits = letters | std::views::transform([](char c) { return static_cast<Edit>(kLetters.find(c)); }) | std::ranges::to<std::vector>();
    keep_meaning(split_atoms(text), edits);
    return edits | std::views::transform([](Edit e) { return kLetters[static_cast<size_t>(e)]; }) | std::ranges::to<std::string>();
}
TEST("a deletion does not change the meaning") {
    struct {
        std::string_view text, edits, want;
    } const rows[] = {
        { "she was like we should wait", "..f...", "......" },  // "like" starts a quote.
        { "she was like “no way”", "..f..", "....." },
        { "it was like super flaky", "..f..", "..f.." },
        { "remove not this please", "rrr.", "...." },
        { "we don’t ship nothing now", ".rrr.", "....." },
        { "use useState and v1.2 here", ".f.f.", "....." },
        { "15, sorry, 50", "cc.", "cc." },  // A correction can delete all words.
        { "One last round, one last round.", "rrr...", "......" },
        { "Go, go, go, go, go! Next.", ".rrr..", "......" },
        { "Can we, can we go now?", "rr....", "rr...." },
        { "Um, um, um. Just go now.", "ff....", "ff...." },
        { "we can't, uh, we can't wait", "rrf...", "rrf..." },  // The same words come again.
        { "no no wait", "r..", "..." },
        { "I know what I mean here", "...ff.", "......" },
        { "um I mean this one", "fff..", "fff.." },
        { "um uh", "ff", ".." },  // The text must not become empty.
        { "", "", "" },
    };
    for (const auto & [text, edits, want] : rows) check::equal(kept(text, edits), want, text);
}

// --- Numbers, units, addresses, and code ---

void check_spoken(Spoken kind, std::initializer_list<Row> rows, Here at = Here::current()) {
    for (const auto & [spoken, want] : rows) check::equal(write_spoken(kind, split_words(spoken)).value_or("-"), want, spoken, at);
}
TEST("numbers get digits") {
    check_spoken(Spoken::number, {
        { "eight eight four one", "8841" }, { "four oh one seven", "4017" }, { "twenty four hundred", "2400" }, { "two hundred fifty", "250" }, { "one thousand two hundred", "1200" },
        { "forty two", "42" }, { "twenty-one", "21" }, { "one million two hundred thousand", "1200000" }, { "two hundred and five", "205" }, { "5 million", "5000000" }, { "hundred", "100" },
        { "three point one four", "3.14" }, { "zero point zero five", "0.05" }, { "point five", "0.5" }, { "minus five", "-5" }, { "negative three point one four", "-3.14" },
        { "twenty first", "21st" }, { "twenty-first", "21st" }, { "third", "3rd" }, { "ninth", "9th" }, { "twelfth", "12th" }, { "two hundred second", "202nd" },
        { "fifty k", "50k" }, { "ten grand", "10k" }, { "twelve oh eight", "1208" }, { "twenty oh four", "2004" },
    });
    check_spoken(Spoken::number, {
        { "hello world", "-" }, { "foo dollars", "-" }, { "two two hundred", "-" }, { "hundred hundred", "-" }, { "nineteen forty five", "-" }, { "and five", "-" }, { "5", "-" }, { "1,250", "-" },
        { "999999999999999999999999999999999999999999999 dollars", "-" }, { "12,50 dollars", "-" }, { "", "-" }, { ",", "-" },
    });
}
TEST("money and percent") {
    check_spoken(Spoken::number, {
        { "eighteen hundred and fifty dollars", "$1,850" }, { "five hundred dollars", "$500" }, { "forty two dollars and fifty cents", "$42.50" }, { "forty-two dollars fifty cents", "$42.50" },
        { "(two hundred fifty dollars),", "($250)," }, { "twenty euros", "€20" }, { "eighty pounds", "£80" }, { "ten bucks", "$10" }, { "three billion dollars", "$3,000,000,000" },
        { "1,250 dollars", "$1,250" }, { "minus five dollars", "-$5" }, { "two point five dollars", "$2.5" }, { "twenty percent", "20%" }, { "three point five percent", "3.5%" },
    });
}
TEST("clock times") {
    check_spoken(Spoken::number, {
        { "seven thirty", "7:30" }, { "seven thirty pm", "7:30 pm" }, { "seven thirty p m", "7:30 pm" }, { "seven oh five am", "7:05 am" }, { "nine o'clock", "9:00" }, { "nine o’clock", "9:00" },
        { "seven pm", "7 pm" }, { "twenty thirty hours", "20:30" }, { "twenty three thirty", "23:30" }, { "23 59", "23:59" }, { "18 05", "18:05" }, { "twelve oh eight pm", "12:08 pm" },
        { "twenty thirty pm", "-" }, { "seven sixty", "-" },
    });
}
TEST("units") {
    check_spoken(Spoken::unit, {
        { "Six feet", "6 ft" }, { "one foot", "1 ft" }, { "six inches", "6 in" }, { "three miles", "3 mi" }, { "five kilometers", "5 km" }, { "ten meters", "10 m" }, { "thirty centimeters", "30 cm" },
        { "eight millimeters", "8 mm" }, { "twelve kilograms", "12 kg" }, { "five hundred grams", "500 g" }, { "ten pounds", "10 lb" }, { "sixteen ounces", "16 oz" }, { "twelve pixels", "12 px" },
        { "fifty megabytes", "50 MB" }, { "fifty megs", "50 MB" }, { "four gigabytes", "4 GB" }, { "two terabytes", "2 TB" }, { "sixteen kilobytes", "16 KB" }, { "eight bytes", "8 B" },
        { "sixty hertz", "60 Hz" }, { "forty eight kilohertz", "48 kHz" }, { "hundred megahertz", "100 MHz" }, { "three point five gigahertz", "3.5 GHz" },
        { "sixty five watts", "65 W" }, { "two kilowatts", "2 kW" }, { "five volts", "5 V" }, { "fifteen amps", "15 A" }, { "sixty five mph", "65 mph" }, { "five secs,", "5 s," },
        { "two hundred fifty milliseconds", "250 milliseconds" }, { "sixty seconds", "60 seconds" }, { "one second", "1 second" }, { "ten minutes", "10 minutes" }, { "two hours", "2 hours" },
        { "twenty five milligrams", "25 milligrams" }, { "seventy two degrees fahrenheit", "72 °F" }, { "twenty-one degrees celsius", "21 °C" }, { "negative forty degrees celsius", "-40 °C" },
        { "many milliseconds", "-" }, { "five bananas", "-" }, { "twenty second", "-" }, { "feet", "-" },  // "twenty second street"
    });
}
TEST("addresses and code") {
    check_spoken(Spoken::email, {
        { "john at foo dot com", "john@foo.com" }, { "priya dot raman at northwind dot io", "priya.raman@northwind.io" }, { "priya.raman at northwind.io", "priya.raman@northwind.io" },
        { "alice underscore chen at example dot org", "alice_chen@example.org" }, { "alice plus dev at north-wind dot ai", "alice+dev@north-wind.ai" },
        { "“ops at northwind.io.”", "“ops@northwind.io.”" },
        { "meet at noon", "-" }, { "at foo dot com", "-" }, { "be ops at northwind.io", "-" }, { "a at b at c dot de", "-" }, { "john at foo dot c", "-" },
    });
    check_spoken(Spoken::url, {
        { "foo dot com slash docs", "foo.com/docs" }, { "https colon slash slash docs dot example dot com slash v2", "https://docs.example.com/v2" },
        { "w w w dot example dot org", "www.example.org" },
        { "northwind.io slash api slash streams", "northwind.io/api/streams" }, { "github dot com", "github.com" }, { "github.com", "-" }, { "hello world", "-" }, { "dot com", "-" },
    });
    check_spoken(Spoken::code, {
        { "foo underscore bar", "foo_bar" }, { "billing dot t s", "billing.ts" }, { "src slash main dot r s", "src/main.rs" }, { "dash dash dry dash run", "--dry-run" }, { "use state", "useState" },
        { "get user by id", "getUserById" }, { "at slash components", "@/components" }, { "tilde slash", "~/" }, { "dot dot slash", "../" }, { "foo colon colon bar", "foo::bar" },
        { "foo double colon bar", "foo::bar" }, { "foo arrow bar", "foo->bar" }, { "x fat arrow y", "x=>y" }, { "single", "-" }, { "one two three four five six seven", "-" },
    });
}

// --- The last pass ---

void check_finish(std::initializer_list<Row> rows, Here at = Here::current()) {
    for (const auto & [text, want] : rows) {
        std::string t(text);
        finish_text(t, true);
        check::equal(t, want.empty() ? text : want, text, at);  // No second text: the pass changes nothing.
    }
}
TEST("the last pass writes clock times") {
    check_finish({
        { "at 2.30", "at 2:30" }, { "Let's meet on Thursday at 2.30.", "Let's meet on Thursday at 2:30." }, { "Lunch is 12.30 pm", "Lunch is 12:30 pm" }, { "(2.30pm)", "(2:30pm)" },
        { "7.05PM", "7:05PM" }, { "at\u00A02.30", "at\u00A02:30" }, { "at 0000", "at 00:00" }, { "meet at 1430, please.", "meet at 14:30, please." },
        { "meet at 1430 after shipping v2", "meet at 14:30 after shipping v2" }, { "at 2026 utc", "at 20:26 utc" }, { "2030 your time", "20:30 your time" },
        { "]at 1430", "]at 14:30" }, { "”(at 1430", "”(at 14:30" }, { "The call (at 2.30) is short", "The call (at 2:30) is short" },
        { "from 09 to\t08,  30", "from 09:00 to\t08:30" }, { "from 18 to 20, 30", "from 18:00 to 20:30" }, { "from 09 to 10, 30", "from 09:00 to 10:30" },
    });
    check_finish({
        { "at 2026", {} }, { "version 2.30", {} }, { "Upgrade to version 2.30 today", {} }, { "2.30 meters", {} }, { "The pole is at 2.30 meters", {} }, { "Memory peaked at 2.30 GB", {} },
        { "Shares trading at 2.30 today", {} }, { "in 2026 and port 1800", {} }, { "at 1430 files", {} }, { "at 0.45", {} }, { "Meet me there. 1430 is fine.", {} },
        { ":at 1430", {} }, { "…at 1430", {} }, { "#at 1430", {} }, { "at 1430 )files", {} }, { "at noon or around midnight", {} }, { "", {} },
    });
    std::string off = "at 2.30";
    finish_text(off, false);
    CHECK_EQ(off, "at 2.30");
}
TEST("the last pass writes addresses, file names, and versions") {
    check_finish({
        { "alex.smith at example.com", "alex.smith@example.com" },
        { "Copy (alex.j.smith at mail.company.co.uk), please.", "Copy (alex.j.smith@mail.company.co.uk), please." },
        { "Email first.last at example dot co dot uk.", "Email first.last@example.co.uk." },
        { "Hi Elena Morales, email Elena.morals at example.com.", "Hi Elena Morales, email elena.morales@example.com." },
        { "Elena Morales 🚀 café elena.morals@example.com", "Elena Morales 🚀 café elena.morales@example.com" },
        { "Elena Morales’s mail is ELENA.MORALS@example.com", "Elena Morales’s mail is ELENA.MORALES@example.com" },
        { "café — alex.smith AT example DoT com 你好 main DOT rs", "café — alex.smith@example.com 你好 main.rs" },
        { "Ship (V twenty four dot zero dot one) in main dot rs and types dot d dot ts.", "Ship (V24.0.1) in main.rs and types.d.ts." },
        { "version two dot one", "version 2.1" }, { "v2 dot twenty-one", "v2.21" }, { "Open src/app dot config dot ts now", "Open src/app.config.ts now" },
    });
    check_finish({
        { "Check billing.ts at github.com", {} }, { "Upgrade v2.1 at example.com", {} }, { "put a dot on it and section two dot one", {} }, { "Elena Morales wrote elena.morales@example.com", {} },
        { "Elena Morales, Elena Moralis: elena.morals@example.com", {} },  // Two names are possible.
        { "café, Kit’s note—你好 🚀", {} }, { "a.b —later, alex.smith a你好", {} }, { "alex.smith at example 🚀 now", {} }, { "alex.smith at example d中文", {} },
    });
}

// --- From the scores of the model to the text ---

std::string list(size_t n, std::string_view item) { return "[" + join(std::vector(n, item), ",") + "]"; }

// The file runtime.json with neutral weights. A mark with the bias 20 has a probability of 1.
Result<Decoder> make_decoder(std::string_view limits = "{}", int mark = 0) {
    const auto labels = list(15, "0"), marks = list(9, list(131, "0"));
    const auto bias   = join(std::views::iota(0, 9) | std::views::transform([&](int m) { return m == mark ? "20"sv : "0"sv; }), ",");
    return Decoder::parse(std::format(R"({{"schema_version":3,"max_seq_len":512,"prefix_tokens":true,"decode":{},"action_crf":{{"start":{},"end":{},"trans":{}}},"punct_pair":{{"weight":{},"bias":[{}]}}}})",
                                      limits, labels, labels, list(15, labels), marks, bias));
}
struct Wanted {
    std::string_view edits, spoken, cases;  // The label for each word as a hexadecimal digit. A missing digit is 0.
};
std::string decoded(const Decoder & decoder, std::string_view text, const Wanted & wanted, ModelFamily family = ModelFamily::parakeet) {
    const auto          atoms = split_atoms(text);
    std::vector<Scores> scores(atoms.size());
    const auto          set = [&](auto head, std::string_view digits) {
        for (size_t i = 0; i < scores.size(); ++i) (scores[i].*head)[i < digits.size() ? "0123456789abcdef"sv.find(digits[i]) : 0] = 20;
    };
    set(&Scores::edit, wanted.edits);
    set(&Scores::spoken, wanted.spoken);
    set(&Scores::letter_case, wanted.cases);
    return decoder.decode(atoms, scores, family);
}

TEST("the decoder deletes words") {
    const auto decoder = make_decoder(), careful = make_decoder(R"({"min_span_prob":1})"), opener = make_decoder(R"({"delete_openers":true})");
    CHECK(decoder && careful && opener);
    CHECK_EQ(decoded(*decoder, "We can uh ship today.", { .edits = "00300" }), "We can ship today.");
    CHECK_EQ(decoded(*decoder, "you know well this works", { .edits = "45600" }), "this works");
    CHECK_EQ(decoded(*decoder, "on Tuesday no wait Wednesday", { .edits = "0bcd0" }), "on Wednesday");
    CHECK_EQ(decoded(*decoder, "So it works", { .edits = "100" }), "So it works");
    CHECK_EQ(decoded(*opener, "So it works", { .edits = "100" }), "it works");
    CHECK_EQ(decoded(*careful, "We can uh ship today.", { .edits = "00300" }), "We can uh ship today.");
    CHECK_EQ(decoded(*decoder, "do not ship", { .edits = "070" }), "do not ship");
    CHECK_EQ(decoded(*decoder, "hello  world \n", {}), "hello  world \n");
}
TEST("the decoder writes numbers and the case") {
    const auto decoder = make_decoder(), off = make_decoder(R"({"use_itn":false})");
    CHECK_EQ(decoded(*decoder, "it costs forty two dollars today", { .spoken = "001220" }), "it costs $42 today");
    CHECK_EQ(decoded(*decoder, "forty two and fifty megabytes", { .spoken = "1209a" }), "42 and 50 MB");
    CHECK_EQ(decoded(*decoder, "two two hundred", { .spoken = "122" }), "two two hundred");      // This is not a number.
    CHECK_EQ(decoded(*decoder, "forty uh two", { .edits = "030", .spoken = "122" }), "forty two");  // Words are missing in it.
    CHECK_EQ(decoded(*off, "it costs forty two dollars at 2.30", { .spoken = "0012200" }), "it costs forty two dollars at 2.30");
    CHECK_EQ(decoded(*decoder, "monday We ship nasa useState élan", { .cases = "120311" }), "Monday we ship NASA useState Élan");
    CHECK_EQ(decoded(*decoder, "meet at 1430", {}), "meet at 14:30");
}
TEST("the decoder writes marks") {
    struct {
        int              mark;  // The number of the mark that the model wants after each word.
        std::string_view text, edits, want;
        ModelFamily      family = ModelFamily::parakeet;
    } const rows[] = {
        { 3, "he said \"yes\" then", "", "he. said. \"yes.\" then." },
        { 3, "hello, there!", "", "hello, there!" },                       // A mark stays if no word is gone.
        { 5, "hello there", "", "hello there" },                           // "!" needs a deletion.
        { 2, "So—um—the end.", "030", "So, the, end." },                   // The mark replaces the dash.
        { 1, "We can, uh, ship.", "00300", "We can ship." },               // Mark 1 deletes the old mark.
        { 7, "one um two", "030", "one\ntwo" },
        { 8, "one, um two um", "0303", "one\n- two" },                     // The last word has no line after it.
        { 2, "ok —um 好", "030", "ok, 好" },
        { 2, "ok—um 好", "030", "ok,好" },
        { 3, "use v1.2 um now", "0030", "use. v1.2 now." },
        { 3, "hello there", "", "hello there", ModelFamily::qwen },        // This model does not forget marks,
        { 3, "hello, there", "", "hello. there", ModelFamily::qwen },      // but it can write the wrong one.
        { 3, "one um two", "030", "one. two", ModelFamily::qwen },
        { 7, "one um two", "030", "one two", ModelFamily::qwen },
    };
    for (const auto & r : rows) check::equal(decoded(*make_decoder("{}", r.mark), r.text, { .edits = r.edits }, r.family), r.want, r.text);
}
TEST("a damaged runtime.json is an error") {
    CHECK(!Decoder::parse("") && !Decoder::parse("{}") && !Decoder::parse(R"({"schema_version":3,"max_seq_len":512})") && !Decoder::parse(R"({"schema_version":4,"max_seq_len":512})") &&
          !Decoder::parse(R"({"schema_version":3,"max_seq_len":999999})"));
    CHECK(make_decoder()->max_tokens == 512 && make_decoder()->has_prefix);
}

// --- Tokens ---

// One token for each byte and a few merges. The token of "z" is 0.
std::string tokenizer_json(std::string_view more_tokens = {}) {
    std::string vocab;
    char32_t    next = 256;
    for (char32_t b = 0; b < 256; ++b) {
        std::string text;
        append(text, (b > ' ' && b < 0x7F) || (b > 0xA0 && b != 0xAD) ? b : next++);
        vocab += std::format("{}:{},", json::quote(text), b == 'z' ? 0 : b == 0 ? 'z' : static_cast<int>(b));
    }
    return std::format(R"json({{"added_tokens":[{}{{"id":300,"content":"[CLS]"}},{{"id":301,"content":"[SEP]"}},{{"id":302,"content":"<asr:parakeet>"}},{{"id":303,"content":"<style:prose>"}},
        {{"id":304,"content":"<style:casual>"}},{{"id":305,"content":"    "}},{{"id":306,"content":"|||IP_ADDRESS|||"}}],
        "model":{{"type":"BPE","vocab":{{{}"zz":257,"th":258,"the":259,"Ġthe":260,"us":261,"use":262,"useS":263,"useSt":264,"'t":265,"'r":269,"'re":266,"'l":270,"'ll":267,"--":268}},
        "merges":[["z","z"],["t","h"],["th","e"],["Ġ","the"],["u","s"],["us","e"],["use","S"],["useS","t"],["'","t"],["'","r"],["'r","e"],["'","l"],["'l","l"],["-","-"]]}}}})json", more_tokens, vocab);
}
std::vector<int32_t> encode(const Tokenizer & tokenizer, std::string_view word) {
    std::vector<int32_t> out;
    tokenizer.encode(word, out);
    return out;
}

TEST("byte pairs become tokens") {
    const TempFolder dir;
    CHECK(write_file(dir / "tokenizer.json", tokenizer_json()));
    const auto t = Tokenizer::open(dir / "tokenizer.json", dir / "cache/copy");
    CHECK(t);
    const std::pair<std::string_view, std::vector<int32_t>> rows[] = {
        { "zz", { 257 } }, { "zzzzz", { 257, 257, 0 } }, { "the", { 259 } }, { " the", { 260 } }, { "useState", { 264, 'a', 't', 'e' } }, { "--no", { 268, 'n', 'o' } },
        { "don't", { 'd', 'o', 'n', 265 } }, { "we're", { 'w', 'e', 266 } }, { "I'll", { 'I', 267 } }, { "th1the", { 258, '1', 259 } }, { "é", { 0xC3, 0xA9 } },
        { "So —", { 'S', 'o', ' ', 0xE2, 0x80, 0x94 } },
        { "|||IP_ADDRESS|||", { 306 } }, { "|||IP_ADDRESS||||||IP_ADDRESS|||", { 306, 306 } }, { "<asr:parakeet>the", { 302, 259 } }, { "a[CLS]<b>", { 'a', 300, '<', 'b', '>' } }, { "", {} },
    };
    for (const auto & [word, want] : rows) check::equal(encode(*t, word), want, word);
    CHECK_EQ(encode(*t, std::string(1000, 'a')).size(), 256uz);  // The time for a long word has a limit.
    CHECK(t->find("<style:prose>") == 303 && !t->find("<asr:qwen3>") && !t->find("    "));
}
TEST("the compact copy of the tokenizer is written again when it does not fit") {
    const TempFolder dir;
    const auto       json = dir / "tokenizer.json", copy = dir / "cache/copy";
    const auto       open = [&] { return Tokenizer::open(json, copy); };
    CHECK(!open());
    CHECK(write_file(json, tokenizer_json()) && open());
    const auto good = read_file(copy).value_or("");
    CHECK(write_file(json + ".other", "{}") && good.size() > 600);

    // The next start does not read the JSON again: a change in the copy is visible.
    auto changed = good;
    changed.replace(changed.find("<style:prose>"), 13, "<style:PROSE>");
    CHECK(write_file(copy, changed) && open()->find("<style:PROSE>"));

    for (const auto & bad : { good.substr(0, 100), good.substr(0, 600), "X" + good.substr(1), std::string() }) {
        CHECK(write_file(copy, bad) && encode(*open(), "zz") == std::vector{ 257 });
        CHECK(read_file(copy) == good);
    }
    CHECK(write_file(json, tokenizer_json(R"({"id":400,"content":"<asr:qwen3>"},)")) && open()->find("<asr:qwen3>") == 400);
    for (const std::string_view bad : { "", "{}", R"({"model":{"type":"WordPiece","vocab":{}}})", R"({"model":{"type":"BPE","vocab":{"a":1},"merges":[["a","a"]]}})",
                                        R"({"model":{"type":"BPE","vocab":{"a":1},"merges":["a a"]}})", R"({"model":{"type":"BPE","vocab":{"a":1},"merges":[]}})" })
        CHECK(write_file(json, bad) && !open());
}
TEST("a long text has windows with common words") {
    const TempFolder dir;
    CHECK(write_file(dir / "tokenizer.json", tokenizer_json()));
    const auto  t    = Tokenizer::open(dir / "tokenizer.json", dir / "copy");
    const auto  text = join(std::vector(100, "the"sv), " ");  // One token for each word.
    const auto  atoms = split_atoms(text);
    const std::array prefix{ 302, 303 };

    const auto one = t->windows(atoms, prefix, 512);
    CHECK(one.size() == 1 && one[0].first_word == 0 && one[0].skip == 0 && one[0].tokens.size() == 104 && one[0].starts.size() == 100);
    CHECK(one[0].tokens[0] == 300 && one[0].tokens[1] == 302 && one[0].tokens[2] == 303 && one[0].starts[0] == 3 && one[0].starts[99] == 102 && one[0].tokens.back() == 301);

    std::vector<int> answers(atoms.size());  // Each word has the answer of exactly one window.
    size_t           last = 0;
    for (const auto & w : t->windows(atoms, prefix, 44)) {
        CHECK(w.tokens.size() <= 44 && w.tokens.back() == 301 && (w.first_word == 0 || last - w.first_word == 16) && w.skip == (w.first_word ? 8 : 0));
        last = w.first_word + w.starts.size();
        for (size_t i = w.first_word; i < last; ++i) CHECK(w.tokens[w.starts[i - w.first_word]] == 259);
        std::fill(answers.begin() + static_cast<ptrdiff_t>(w.first_word + w.skip), answers.begin() + static_cast<ptrdiff_t>(last), 0);
        for (size_t i = w.first_word + w.skip; i < last; ++i) ++answers[i];
    }
    CHECK(last == 100 && std::ranges::all_of(answers, [](int n) { return n == 1; }));

    // Words that are larger than a window.
    const auto large = std::string(200, 'a') + " " + std::string(200, 'b') + " the";
    const auto parts = t->windows(split_atoms(large), prefix, 44);
    CHECK(parts.size() == 3 && std::ranges::all_of(parts, [](const auto & w) { return w.tokens.size() <= 44 && !w.starts.empty(); }));
    CHECK(t->windows({}, prefix, 44).empty());
}

// --- The policy and the module ---

TEST("the clean-up is for English texts that are not only numbers") {
    const std::string_view english = "parakeet-unified-en-0.6b-Q8_0.gguf", many = "Qwen3-ASR-1.7B-Q8_0.gguf";
    const auto             wants   = [](std::string_view text, std::string_view language, std::string_view file, const Mode & mode = {}, bool enabled = true, std::string_view heard = {}) {
        Settings s;
        s.cleanup_enabled = enabled;
        s.model_lang      = language;
        return wants_cleanup(s, mode, file, heard, text);
    };
    const auto hello = [&](std::string_view language, std::string_view file, const Mode & mode = {}) { return wants("um hello", language, file, mode); };
    CHECK(hello("auto", english) && hello("auto", english, { .style = Style::casual }) && hello("en", many) && hello("en", "nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf"));
    CHECK(hello("EN-us", "my-model.gguf") && hello(" en_GB ", "my-model.gguf") && !hello("de", "my-model.gguf"));
    CHECK(hello("auto", "parakeet-tdt-0.6b-v2.gguf") && hello("", "ggml-base.en.bin") && hello("fr", many, { .language = "en" }));
    CHECK(hello("fr", english) && !hello("fr", many) && !hello("en", many, { .language = "de" }));  // An English model hears only English.
    CHECK(!hello("auto", english, { .style = Style::verbatim }) && !hello("auto", english, { .clean = false }) && !wants("um hello", "auto", english, {}, false) && !wants("   ", "auto", english));
    for (const std::string_view text : { "One, two, three, four, five, six, seven, eight, nine, ten.", "1355", "Twenty-one point five.", "one hundred and forty two", "minus 4,200.50",
                                         "“123”", "one two" })
        CHECK(!wants(text, "auto", english));
    for (const std::string_view text : { "And.", "Point one, the dataset has 1355 evaluation windows.", "Call me at five." }) CHECK(wants(text, "auto", english));

    // With "Auto", the model tells what it heard. If it does not tell it, the text does.
    const auto heard = [&](std::string_view language, std::string_view text) { return wants(text, "auto", many, {}, true, language); };
    CHECK(heard("en", "um hello") && heard("en-US", "Ja.") && !heard("de", "Um, can you send me the report?") && !heard("en", "one two"));
    for (const std::string_view text : { "Um, can you send me the report?", "Call me at five.", "So I think, uh, we should meet at five thirty.", "Deploy the new build to staging." }) CHECK(heard("", text));
    for (const std::string_view text : { "um", "Ja.", "Kannst du mir bitte den Report schicken?", "Das Meeting ist im Office.", "On se voit au bureau demain.", "Det var en bra dag.", "Привет, как дела?", "明日会いましょう。" })
        CHECK(!heard("", text));
    std::string book;
    for (int i = 0; i < 2000; ++i) book += "We talk about the plan for the next week, um, and then we go home. ";
    CHECK(is_english(book) && !is_english(""));
}

std::string run(Cleanup & cleanup, std::string text, Cleanup::Options options = {}, std::stop_token stop = {}) {
    std::optional<std::string> out;
    const auto task = [](Cleanup & c, std::string t, Cleanup::Options o, std::stop_token s, std::optional<std::string> & to) -> Task<> { to = co_await c.run(std::move(t), o, std::move(s)); };
    start(task(cleanup, std::move(text), options, std::move(stop), out));
    CHECK(run_until([&] { return out.has_value(); }));
    return out.value_or("no answer");
}

TEST("without a model, a text does not change") {
    const TempFolder dir;
    ::setenv("CEX_HOME", dir.path.c_str(), 1);
    Cleanup    cleanup;
    int        changes = 0;
    const auto count   = cleanup.changed.connect([&] { ++changes; });
    CHECK_EQ(run(cleanup, "um hello"), "um hello");
    cleanup.warm();
    cleanup.load("");
    CHECK(!cleanup.ready() && changes == 0);
    cleanup.load(dir / "missing");
    CHECK(run_until([&] { return changes == 1; }) && !cleanup.ready());
    cleanup.load(dir / "missing");  // After an error, the next call tries again.
    CHECK(run_until([&] { return changes == 2; }) && !cleanup.ready());
}

// Tests the real model: CEX_CLEANUP_MODEL=~/…/models/cleanup-v3 make test-cleanup
TEST("the real model") {
    const auto folder = environment("CEX_CLEANUP_MODEL");
    if (folder.empty()) return;
    const TempFolder dir;
    ::setenv("CEX_HOME", dir.path.c_str(), 1);
    Cleanup cleanup;
    cleanup.load(folder);
    CHECK(run_until([&] { return cleanup.ready(); }, 60));
    cleanup.warm();
    for (const auto & [text, want] : std::initializer_list<Row>{
             { "We can, uh, ship today.", "We can ship today." },
             { "Keep useState and --no-verify unchanged.", "Keep useState and --no-verify unchanged." },
             { "Send the report on Tuesday, no wait, Wednesday.", "Send the report on Wednesday." },
             { "The trench is six feet below the ground at 2.30 p.m.", "The trench is six feet below the ground at 2:30 p.m." },
             { "We need fifty megabytes of cache.", "We need 50 MB of cache." },
             { "  The total came to forty two dollars and fifty cents.\n", "  The total came to $42.50.\n" },
             { "", "" }, { " \n", " \n" },
         })
        CHECK_EQ(run(cleanup, std::string(text)), want);
    CHECK_EQ(run(cleanup, "um, hello", { .style = Style::verbatim }), "um, hello");

    std::stop_source stop;
    stop.request_stop();
    CHECK_EQ(run(cleanup, "We can, uh, ship today.", {}, stop.get_token()), "We can, uh, ship today.");
    cleanup.load("");
    CHECK(!cleanup.ready());
    CHECK_EQ(run(cleanup, "We can, uh, ship today."), "We can, uh, ship today.");
}

}  // namespace
}  // namespace cex
