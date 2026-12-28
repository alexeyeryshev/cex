#include "tokenizer.hpp"

#include "../base/json.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <ranges>

namespace cex::cleanup {
namespace {

constexpr uint16_t kNone = 0xFFFF;  // For the 13 bytes that never occur in UTF-8.

// The start of the compact copy. The merges follow, and then one line for each special token: "50369 <asr:parakeet>".
struct Head {
    std::array<char, 8>       magic{ 'C', 'E', 'X', 'B', 'P', 'E', '1', '\n' };
    int64_t                   json_size = 0, json_modified = 0;
    uint32_t                  merges = 0;
    uint16_t                  start = 0, end = 0;
    std::array<uint16_t, 256> bytes{};
};

// The vocabulary has text and no bytes, so GPT-2 writes each byte as a printable character.
std::string printable(int byte) {
    const auto  plain = [](int b) { return (b > ' ' && b < 0x7F) || (b > 0xA0 && b != 0xAD); };
    std::string out;
    append(out, static_cast<char32_t>(plain(byte) ? byte : 256 + std::ranges::count_if(std::views::iota(0, byte), std::not_fn(plain))));
    return out;
}

Result<std::string> compact(std::string_view json, Head head) {
    const auto   root  = json::parse(json);
    const auto * model = root ? root->find("model") : nullptr;
    const auto * vocab = model && model->str("type") == "BPE" ? model->find("vocab") : nullptr;
    if (!vocab) return fail("the tokenizer has an unknown format");
    const auto id = [](const json::Value & object, std::string_view key) {
        const int64_t n = object.num(key, -1);
        return n >= 0 && n < kNone ? std::optional(static_cast<uint16_t>(n)) : std::nullopt;
    };

    for (int b = 0; b < 256; ++b) head.bytes[static_cast<size_t>(b)] = id(*vocab, printable(b)).value_or(kNone);
    std::vector<Merge> merges;
    for (const auto & item : model->list("merges")) {
        const auto * pair  = item.array();
        const auto * left  = pair && pair->size() == 2 ? (*pair)[0].string() : nullptr;
        const auto * right = left ? (*pair)[1].string() : nullptr;
        if (!right || merges.size() == kNone) return fail("the tokenizer has a merge that is not a pair");
        const auto a = id(*vocab, *left), b = id(*vocab, *right), both = id(*vocab, *left + *right);
        if (!a || !b || !both) return fail("the tokenizer has a merge without a token");
        merges.push_back({ static_cast<uint32_t>(*a) << 16 | *b, static_cast<uint16_t>(merges.size()), *both });
    }
    std::ranges::sort(merges, {}, &Merge::pair);
    head.merges = static_cast<uint32_t>(merges.size());

    std::string specials;
    for (const auto & item : root->list("added_tokens")) {
        const auto text  = item.str("content");
        const auto token = id(item, "id");
        if (!token || text.empty() || text.find_first_of(" \t\r\n") != text.npos) continue;  // A word has no spaces.
        if (text == "[CLS]") head.start = *token;
        if (text == "[SEP]") head.end = *token;
        specials += std::format("{} {}\n", *token, text);
    }
    if (!head.start || !head.end) return fail("the tokenizer has no [CLS] or no [SEP]");

    std::string out(reinterpret_cast<const char *>(&head), sizeof(head));
    out.append(reinterpret_cast<const char *>(merges.data()), merges.size() * sizeof(Merge));
    return out + specials;
}

// "'s", "'t", and "'re" are pieces of their own.
size_t contraction(std::string_view s) {
    for (const std::string_view end : { "'s", "'t", "'re", "'ve", "'m", "'ll", "'d" })
        if (s.starts_with(end)) return end.size();
    return 0;
}

}  // namespace

Result<Tokenizer> Tokenizer::open(const std::string & json, const std::string & copy) {
    const auto info = file_info(json);
    if (!info) return os_error("open", json);
    const Head head{ .json_size = info->size, .json_modified = info->modified_ms };
    const auto is_current = [&](std::string_view data) {
        if (data.size() < sizeof(Head)) return false;
        const auto & h = *reinterpret_cast<const Head *>(data.data());
        return h.magic == head.magic && h.json_size == head.json_size && h.json_modified == head.json_modified && data.size() >= sizeof(Head) + h.merges * sizeof(Merge);
    };
    auto file = MappedFile::open(copy);
    if (!file || !is_current(file->text()))
        file = make_folders(folder_of(copy))
                   .and_then([&] { return MappedFile::open(json); })
                   .and_then([&](const MappedFile & source) { return compact(source.text(), head); })
                   .and_then([&](const std::string & data) { return write_file(copy, data); })
                   .and_then([&] { return MappedFile::open(copy); });
    return std::move(file).transform([](MappedFile && f) { return Tokenizer(std::move(f)); });
}

Tokenizer::Tokenizer(MappedFile file) : file_(std::move(file)) {
    const auto   data = file_.text();
    const auto & head = *reinterpret_cast<const Head *>(data.data());
    bytes_            = head.bytes;
    merges_           = { reinterpret_cast<const Merge *>(&head + 1), head.merges };
    start_            = head.start;
    end_              = head.end;
    for (const auto line : split(data.substr(sizeof(Head) + merges_.size_bytes()), '\n')) {
        const size_t space = line.find(' ');
        if (const auto token = parse_number<uint16_t>(line.substr(0, space)); token && space != line.npos) specials_.emplace_back(line.substr(space + 1), *token);
    }
}

std::optional<int32_t> Tokenizer::find(std::string_view special) const {
    for (const auto & [text, token] : specials_)
        if (text == special) return token;
    return {};
}

void Tokenizer::encode(std::string_view word, std::vector<int32_t> & out) const {
    word = cut(word, 256);  // The time for a word grows with the square of its size, and only its first token has a score.
    while (!word.empty()) {
        // Finds the first special token in the word, and the longest one at that place.
        size_t                                at = word.npos;
        std::pair<std::string_view, uint16_t> special;
        if (word.find_first_of("<[|") != word.npos)  // All special tokens start with one of these.
            for (const auto & s : specials_)
                if (const size_t i = word.find(s.first); i < at || (i == at && i != word.npos && s.first.size() > special.first.size())) at = i, special = s;
        encode_text(word.substr(0, at), out);
        if (at == word.npos) return;
        out.push_back(special.second);
        word.remove_prefix(at + special.first.size());
    }
}

// Splits the text into runs of letters, digits, or marks. One space belongs to the run after it.
void Tokenizer::encode_text(std::string_view text, std::vector<int32_t> & out) const {
    const auto kind = [&](size_t i) { return kind_of(next_char(text, i)); };
    for (size_t i = 0, start = 0; i < text.size(); start = i) {
        if (const size_t n = contraction(text.substr(i))) {
            i += n;
        } else {
            if (text[i] == ' ' && i + 1 < text.size() && kind(i + 1) != CharKind::space) ++i;
            for (const auto k = kind(i); i < text.size() && kind(i) == k;) next_char(text, i);
        }
        encode_piece(text.substr(start, i - start), out);
    }
}

void Tokenizer::encode_piece(std::string_view piece, std::vector<int32_t> & out) const {
    const auto first = static_cast<ptrdiff_t>(out.size());
    for (const char c : piece)
        if (const uint16_t token = bytes_[static_cast<unsigned char>(c)]; token != kNone) out.push_back(token);
    for (;;) {
        const Merge * best = nullptr;
        auto          at   = out.end();
        for (auto i = out.begin() + first; i + 1 < out.end(); ++i) {
            const auto pair  = static_cast<uint32_t>(i[0]) << 16 | static_cast<uint32_t>(i[1]);
            const auto merge = std::ranges::lower_bound(merges_, pair, {}, &Merge::pair);
            if (merge != merges_.end() && merge->pair == pair && (!best || merge->rank < best->rank)) best = &*merge, at = i;
        }
        if (!best) return;
        *at = best->token;
        out.erase(at + 1);
    }
}

std::vector<Window> Tokenizer::windows(std::span<const Atom> atoms, std::span<const int32_t> prefix, size_t max_tokens) const {
    constexpr size_t kOverlap = 16;
    const size_t     room     = max_tokens - prefix.size() - 2;
    std::vector<int32_t> tokens;  // Of all words.
    std::vector<size_t>  starts;  // Of each word, and the end.
    for (const auto & atom : atoms) {
        starts.push_back(tokens.size());
        encode(atom.for_model(), tokens);
        tokens.resize(std::min(tokens.size(), starts.back() + room));
    }
    starts.push_back(tokens.size());

    std::vector<Window> windows;
    for (size_t word = 0, end = 0; end < atoms.size();) {
        if (end > 0) word = end - std::min(kOverlap, end - word - 1);
        auto & w = windows.emplace_back(Window{ .first_word = word, .skip = (end - word + 1) / 2, .tokens = { start_ }, .starts = {} });
        w.tokens.append_range(prefix);
        for (end = word; end < atoms.size() && starts[end + 1] - starts[word] <= room; ++end) w.starts.push_back(static_cast<uint16_t>(w.tokens.size() + starts[end] - starts[word]));
        w.tokens.append_range(std::span(tokens).subspan(starts[word], starts[end] - starts[word]));
        w.tokens.push_back(end_);
    }
    return windows;
}

}  // namespace cex::cleanup
