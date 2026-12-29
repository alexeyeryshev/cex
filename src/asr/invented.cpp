#include "invented.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

constexpr std::string_view kCredits[] = {  // The longer one first, if two have the same end.
    "Sous-titrage Société Radio-Canada", "Sous-titrage ST' 501", "Sous-titres réalisés par la communauté d'Amara.org", "Sous-titres par la communauté d'Amara.org",
    "Subtitles by the Amara.org community", "Untertitel der Amara.org-Community",
    "İzlediğiniz için teşekkür ederim", "Altyazı M.K.", "Altyazı M.",
    "Продолжение следует", "Субтитры сделал DimaTorzok", "Субтитры делал DimaTorzok", "Субтитры создавались сообществом Amara.org",
    "Редактор субтитров А.Семкин Корректор А.Егорова", "Редактор субтитров А.Синецкая Корректор А.Егорова",
    "谢谢观看", "謝謝觀看", "感谢观看", "感謝觀看", "谢谢大家收看", "謝謝大家收看", "感谢收看", "感謝收看", "字幕由 Amara.org 社区提供", "字幕由 Amara.org 社群提供",
    "请不吝点赞 订阅 转发 打赏支持明镜与点点栏目", "請不吝點讚 訂閱 轉發 打賞支持明鏡與點點欄目", "未完待续", "未完待續", "优优独播剧场", "優優獨播劇場",
    "Norsk teksting av Nicolai Winther", "Teksting av Nicolai Winther", "Tekstet av Nicolai Winther", "Undertekster av AI-Media", "Takk for at du så på",
};

constexpr bool is_chinese(char32_t c) { return (c >= 0x3400 && c <= 0x9fff) || (c >= 0x20000 && c <= 0x3ffff); }

// " subtitles by the amara org community ": the words without case and marks. Each Chinese character is a word.
std::string words_of(std::string_view text) {
    const std::string plain = fold(text);
    std::string       out;
    for (size_t i = 0; i < plain.size();) {
        const size_t   at = i;
        const char32_t c  = next_char(plain, i);
        const bool     alone = is_chinese(c);
        if ((alone || c == ' ') && !out.ends_with(' ')) out += ' ';
        if (c != ' ') out.append(plain, at, i - at);
        if (alone) out += ' ';
    }
    return out;
}

// The start of the credit at the end of a text.
std::optional<size_t> find_credit(std::string_view text) {
    static const auto kKeys = kCredits | std::views::transform(words_of) | std::ranges::to<std::vector>();
    constexpr size_t  kLongest = 200;
    size_t            begin    = text.size() - std::min(text.size(), kLongest);
    while (begin > 0 && (text[begin] & 0xc0) == 0x80) --begin;
    const std::string end = words_of(text.substr(begin));
    const auto        key = std::ranges::find_if(kKeys, [&](const std::string & k) { return end.ends_with(k); });
    if (key == kKeys.end()) return {};
    size_t at = text.size();
    do --at;
    while (at > begin && ((text[at] & 0xc0) == 0x80 || words_of(text.substr(at)) != *key));
    return at;
}

std::vector<std::string_view> split_sentences(std::string_view text) {
    std::vector<std::string_view> out;
    size_t                        begin = 0;
    for (size_t i = 0; i < text.size();) {
        const char32_t c   = next_char(text, i);
        const bool     end = i == text.size() || c == '\n' || std::u32string_view(U"。！？").contains(c) || (std::u32string_view(U".!?").contains(c) && is_space(text[i]));
        if (end) out.push_back(text.substr(begin, i - begin)), begin = i;
    }
    return out;
}

// "Vocabulary: Ottobit." and "T3 Code, Ottobit." for the list "T3 Code", "Ottobit", "Hetzner". Two terms without a comma can be the words
// of the user.
bool repeats(std::string_view sentence, std::span<const std::string> terms) {
    constexpr std::string_view kTitles[] = { " vocabulary ", " glossary ", " hotwords ", " hotword list ", " terms ", " keywords ", " context ", " prompt ", " 词 汇 ", " 詞 彙 ", " 词 表 ", " 詞 表 ",
                                             " 热 词 列 表 ", " 熱 詞 列 表 ", " 热 词 ", " 熱 詞 " };
    bool titled = false;
    for (const std::string_view colon : { ":", "：" }) {
        const size_t at = sentence.find(colon);
        if (at == sentence.npos || !std::ranges::contains(kTitles, std::string_view(words_of(sentence.substr(0, at))))) continue;
        titled = true;
        sentence.remove_prefix(at + colon.size());
    }
    const std::string words = words_of(sentence);
    const bool        list  = std::ranges::any_of(std::array{ ",", "，", "、", ";", "；" }, [&](const char * comma) { return sentence.contains(comma); });
    for (size_t first = 0; first < terms.size() && !words.empty(); ++first) {
        size_t at = 0, count = 0;
        for (; at + 1 < words.size(); ++count) {
            const std::string & term = terms[(first + count) % terms.size()];
            if (!std::string_view(words).substr(at).starts_with(term)) break;
            at += term.size() - 1;
        }
        if (at + 1 == words.size() && (titled || count > 2 || (count == 2 && list))) return true;
    }
    return false;
}

// Keeps this part of the text, and its words.
void keep(Transcript & t, size_t begin, size_t end) {
    std::vector<SpokenWord> kept;
    size_t                  at = 0;
    for (SpokenWord & w : t.words) {
        const size_t found = t.text.find(w.text, at);
        if (found != std::string::npos) {
            at                = found + w.text.size();
            const size_t from = std::max(found, begin), to = std::min(at, end);
            if (from >= to) continue;
            w.text = t.text.substr(from, to - from);  // A model without the times of words gives whole sentences.
        }
        kept.push_back(std::move(w));
    }
    t.words = std::move(kept);
    t.text  = t.text.substr(begin, end - begin);
}

}  // namespace

void remove_invented(Transcript & t, std::span<const SpeechTerm> prompt) {
    std::string_view text = t.text;
    while (const auto credit = find_credit(text)) text = trim_end(text.substr(0, *credit), U" \t\n,;:-–—，；：、");

    std::vector<std::string> terms;
    for (const SpeechTerm & term : prompt)
        if (std::string words = words_of(term.text); !words.empty()) terms.push_back(std::move(words));
    if (!terms.empty()) {
        const auto sentences = split_sentences(text);
        const auto other     = [&](std::string_view s) { return !repeats(s, terms); };
        const auto first = std::ranges::find_if(sentences, other), last = std::ranges::find_last_if(sentences, other).begin();
        text = first == sentences.end() ? text.substr(0, 0) : std::string_view(first->data(), last->data() + last->size());
    }
    if (text.size() == t.text.size()) return;
    text             = trim(text);
    const auto begin = static_cast<size_t>(text.data() - t.text.data());
    keep(t, begin, begin + text.size());
}

bool is_silence_phrase(std::string_view text) {
    constexpr std::string_view kPhrases[] = { " thank you ", " thank you very much ", " thank you so much ", " thank you for watching ", " thanks for watching ", " thanks ", " okay ", " ok ", " bye ", " bye bye ", " you " };
    return text.size() < 80 && std::ranges::contains(kPhrases, std::string_view(words_of(text)));
}

}  // namespace cex
