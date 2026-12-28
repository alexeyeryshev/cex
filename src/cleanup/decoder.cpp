#include "decoder.hpp"

#include "../base/json.hpp"
#include "numbers.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <ranges>

namespace cex::cleanup {
namespace {

constexpr double kNever = -std::numeric_limits<double>::infinity();

// --- The file runtime.json ---

template <class T, size_t N> bool read(const json::Value * v, std::array<T, N> & out) {
    const auto * list = v ? v->array() : nullptr;
    if (!list || list->size() != N) return false;
    for (const auto & [from, to] : std::views::zip(*list, out)) {
        if constexpr (std::is_floating_point_v<T>) {
            if (!from.number() || !std::isfinite(*from.number())) return false;
            to = static_cast<T>(*from.number());
        } else if (!read(&from, to)) {
            return false;
        }
    }
    return true;
}
Decoder::Limits read_limits(const json::Value * v, const Decoder::Limits & base) {
    if (!v) return base;
    return { .keep_bias         = v->real("keep_bias", base.keep_bias),
             .least_deletion    = v->real("min_span_prob", base.least_deletion),
             .least_mark        = v->real("min_punct_edit_prob", base.least_mark),
             .least_mark_inside = v->real("min_nonseam_punct_edit_prob", base.least_mark_inside),
             .least_case        = v->real("min_case_edit_prob", base.least_case),
             .delete_openers    = v->flag("delete_openers", base.delete_openers),
             .write_numbers     = v->flag("use_itn", base.write_numbers) };
}

// --- Labels ---

// Label 0 keeps a word, 1–2 delete an opener, 3–6 a filler, 7–10 a restart, and 11–14 a correction. A long deletion has
// labels for its first word, for the words inside, and for its last word.
constexpr bool can_follow(size_t from, size_t to) {
    const bool starts = to == 0 || to == 1 || to == 3 || to == 4 || to == 7 || to == 8 || to == 11;
    switch (from) {
        case 4: case 5: return to == 5 || to == 6;
        case 8: case 9: return to == 9 || to == 10;
        case 11: case 12: return to == 12 || to == 13;
        case 1: case 2: return to == 2 || starts;
        case 13: case 14: return to == 14 || starts;
        default: return starts;
    }
}
constexpr Edit edit_of(uint8_t label) { return label == 0 ? Edit::keep : label <= 2 ? Edit::opener : label <= 6 ? Edit::filler : label <= 10 ? Edit::restart : Edit::correction; }

// Label 0 is normal text. An odd label starts a number or an address, and the label after it continues it.
constexpr Chain<kSpokenLabels> kSpokenChain = [] {
    Chain<kSpokenLabels> c{};
    for (size_t to = 2; to < kSpokenLabels; to += 2) {
        c.start[to] = kNever;
        for (size_t from = 0; from < kSpokenLabels; ++from)
            if (from != to && from + 1 != to) c.next[from][to] = kNever;
    }
    return c;
}();

// The labels with the best sum (Viterbi).
template <size_t N> std::vector<uint8_t> best_labels(const Chain<N> & chain, std::span<const Row<N>> words) {
    std::vector<std::array<uint8_t, N>> from(words.size());
    Row<N>                              best{};
    for (size_t w = 0; w < words.size(); ++w) {
        Row<N> now = chain.start;
        if (w > 0) {
            now.fill(kNever);
            for (size_t a = 0; a < N; ++a)
                for (size_t b = 0; b < N; ++b)
                    if (const double sum = best[a] + chain.next[a][b]; sum > now[b]) now[b] = sum, from[w][b] = static_cast<uint8_t>(a);
        }
        std::ranges::transform(now, words[w], best.begin(), std::plus());
    }
    std::ranges::transform(best, chain.end, best.begin(), std::plus());
    std::vector<uint8_t> labels(words.size());
    auto                 label = static_cast<uint8_t>(std::ranges::max_element(best) - best.begin());
    for (size_t w = words.size(); w-- > 0; label = from[w][label]) labels[w] = label;
    return labels;
}

// Takes back each deletion that is not likely enough. Its probability is the sum of all paths that delete these words in any
// way (forward-backward). The numbers of each word are scaled to a sum of 1, so they stay in range.
void drop_unlikely(const Chain<kEditLabels> & chain, std::span<const Row<kEditLabels>> words, std::span<uint8_t> labels, double least) {
    using R        = Row<kEditLabels>;
    const auto exp = [](R row, double top = 0) {
        for (double & x : row) x = std::exp(x - top);
        return row;
    };
    std::array<R, kEditLabels> next;
    std::ranges::transform(chain.next, next.begin(), [&](const R & row) { return exp(row); });
    // One word forward. Without label 0, the paths have no word that stays.
    const auto forward = [&](const R & from, const R & word, size_t first_label) {
        R to{};
        for (size_t a = first_label; a < kEditLabels; ++a)
            for (size_t b = first_label; b < kEditLabels; ++b) to[b] += from[a] * next[a][b] * word[b];
        return to;
    };

    const size_t   n = words.size();
    std::vector<R> word(n), before(n), after(n);
    for (size_t w = 0; w < n; ++w) {
        word[w] = exp(words[w], std::ranges::max(words[w]));
        if (w > 0) before[w] = forward(before[w - 1], word[w], 0);
        else std::ranges::transform(exp(chain.start), word[w], before[w].begin(), std::multiplies());
        const double sum = std::reduce(before[w].begin(), before[w].end());
        for (size_t a = 0; a < kEditLabels; ++a) before[w][a] /= sum, word[w][a] /= sum;
    }
    after[n - 1]     = exp(chain.end);
    const double sum = std::inner_product(before[n - 1].begin(), before[n - 1].end(), after[n - 1].begin(), 0.0);
    for (double & p : after[n - 1]) p /= sum;
    for (size_t w = n - 1; w > 0; --w)
        for (size_t a = 0; a < kEditLabels; ++a)
            for (size_t b = 0; b < kEditLabels; ++b) after[w - 1][a] += next[a][b] * word[w][b] * after[w][b];

    for (const auto run : labels | std::views::chunk_by([](uint8_t a, uint8_t b) { return (a == 0) == (b == 0); })) {
        if (run.front() == 0) continue;
        const auto first = static_cast<size_t>(run.begin() - labels.begin()), end = first + run.size();
        R          path  = before[first];
        for (size_t w = first + 1; w < end; ++w) path = forward(path, word[w], 1);
        const double p = std::inner_product(path.begin() + 1, path.end(), after[end - 1].begin() + 1, 0.0);
        if (!(p >= least)) std::ranges::fill(run, 0);  // Also if `p` is not a number.
    }
}

template <size_t N> std::vector<Row<N>> rows_of(std::span<const Scores> scores, std::array<float, N> Scores::* head) {
    std::vector<Row<N>> rows(scores.size());
    for (const auto & [row, s] : std::views::zip(rows, scores)) std::ranges::copy(s.*head, row.begin());
    return rows;
}

// The best choice if its probability is high enough, else 0: no change.
size_t confident(std::span<const float> scores, double least) {
    const auto best = std::ranges::max_element(scores);
    double     sum  = 0;
    for (const float s : scores) sum += std::exp(static_cast<double>(s - *best));
    return 1 / sum >= least ? static_cast<size_t>(best - scores.begin()) : 0;
}

// --- Marks and case ---

// 0 changes nothing, and 1 deletes the mark.
constexpr std::array<std::string_view, kMarks> kMarkTexts{ "", "", ",", ".", "?", "!", ":", "\n", "\n- " };

bool is_mark(char32_t c) { return std::u32string_view(U",.?!;:—–").contains(c); }
bool is_dash(std::string_view gap) { return !trim_end(gap, is_space).empty(); }
bool starts_cjk(std::string_view s) {
    size_t i = 0;
    return !s.empty() && is_cjk(next_char(s, i));
}

void change_case(std::string & word, size_t change) {
    size_t first = 0;
    if (change == 0 || word.empty()) return;
    next_char(word, first);
    if (change == 3) word = upper(word);
    else word = (change == 1 ? upper(word.substr(0, first)) : lower(word.substr(0, first))) + word.substr(first);
}
// The new mark stays before a quote or a bracket: `done"` and "." are `done."`. It also replaces a dash after the word.
void change_mark(std::string & word, std::string & gap, size_t mark, const Atom * next) {
    if (mark == 0) return;
    const auto body = trim_end(word, closes), core = trim_end(body, is_mark);
    if (mark >= 7) {
        gap = kMarkTexts[mark];
    } else if (is_dash(gap)) {
        const size_t start = gap.size() - trim_start(gap, is_space).size(), end = trim_end(gap, is_space).size();
        gap.erase(start, end - start);
        if (gap.empty() && next && !starts_cjk(core) && !starts_cjk(next->core)) gap = " ";
    }
    word = std::format("{}{}{}", core, mark < 7 ? kMarkTexts[mark] : "", std::string_view(word).substr(body.size()));
}

}  // namespace

Result<Decoder> Decoder::parse(std::string_view json) {
    const auto root = json::parse(json);
    if (!root || root->num("schema_version") != 3 || root->num("max_seq_len") < 5 || root->num("max_seq_len") > 512) return fail("the clean-up model has an unknown version");
    Decoder d;
    d.max_tokens = static_cast<size_t>(root->num("max_seq_len"));
    d.has_prefix = root->flag("prefix_tokens");

    std::array<std::array<float, 2 * kSide + 3>, kMarks> weights;
    const auto * chain = root->find("action_crf"), * marks = root->find("punct_pair"), * families = root->find("decode_by_asr");
    if (!chain || !read(chain->find("start"), d.chain_.start) || !read(chain->find("end"), d.chain_.end) || !read(chain->find("trans"), d.chain_.next) || !marks ||
        !read(marks->find("weight"), weights) || !read(marks->find("bias"), d.mark_bias_))
        return fail("the clean-up model has damaged weights");
    for (size_t a = 0; a < kEditLabels; ++a) {
        if (!can_follow(0, a)) d.chain_.start[a] = kNever;
        if (!can_follow(a, 0)) d.chain_.end[a] = kNever;
        for (size_t b = 0; b < kEditLabels; ++b)
            if (!can_follow(a, b)) d.chain_.next[a][b] = kNever;
    }
    for (size_t m = 0; m < kMarks; ++m)
        for (size_t f = 0; f < weights[m].size(); ++f) d.mark_weights_[f][m] = weights[m][f];

    const auto base = read_limits(root->find("decode"), {});
    d.qwen_         = read_limits(families ? families->find("qwen3") : nullptr, base);
    d.others_       = read_limits(families ? families->find("parakeet") : nullptr, base);
    return d;
}

std::vector<Edit> Decoder::find_edits(std::span<const Scores> scores, const Limits & limits) const {
    auto chain = chain_;
    for (size_t to = 1; to < kEditLabels; ++to) {
        const double cost = !limits.delete_openers && edit_of(static_cast<uint8_t>(to)) == Edit::opener ? -kNever : 0;
        chain.start[to] -= cost + limits.keep_bias;
        chain.next[0][to] -= limits.keep_bias;
        for (auto & row : chain.next) row[to] -= cost;
    }
    const auto words  = rows_of(scores, &Scores::edit);
    auto       labels = best_labels<kEditLabels>(chain, words);
    if (std::ranges::any_of(labels, std::identity())) drop_unlikely(chain, words, labels, limits.least_deletion);
    return { std::from_range, labels | std::views::transform(edit_of) };
}

size_t Decoder::find_mark(std::span<const Atom> atoms, std::span<const Scores> scores, size_t i, size_t next, bool qwen) const {
    const auto & [core, gap] = atoms[i];
    const auto body     = trim_end(core, closes);
    const bool seam     = next > i + 1;  // The words between the two words are gone.
    const bool has_mark = is_dash(gap) || trim_end(body, is_mark).size() < body.size();
    const bool ended    = std::ranges::any_of(atoms.subspan(i + 1, next - i - 1), ends_sentence, &Atom::core);
    // Qwen writes good marks, so a mark can only change where one exists. The other models forget marks.
    const auto allowed = [&](size_t m) { return m == 0 || (qwen ? m <= 4 && (seam || has_mark) : seam ? m < 7 || next < atoms.size() : m >= 2 && m <= 4 && !has_mark); };

    auto         sums   = mark_bias_;
    const auto * weight = mark_weights_.data();
    const auto   add    = [&](std::span<const float> values) {
        for (const float v : values) {
            for (size_t m = 0; m < kMarks; ++m) sums[m] += (*weight)[m] * v;
            ++weight;
        }
    };
    add(scores[i].left);
    add(next < atoms.size() ? scores[next].right : std::array<float, kSide>{});
    add(std::array{ seam ? 1.f : 0.f, is_dash(gap) || core.ends_with(',') ? 1.f : 0.f, ended ? 1.f : 0.f });
    for (size_t m = 0; m < kMarks; ++m)
        if (!allowed(m)) sums[m] = -std::numeric_limits<float>::infinity();
    const Limits & limits = qwen ? qwen_ : others_;
    return confident(sums, qwen && !seam ? limits.least_mark_inside : limits.least_mark);
}

std::string Decoder::decode(std::span<const Atom> atoms, std::span<const Scores> scores, ModelFamily family) const {
    const bool     qwen   = family == ModelFamily::qwen;
    const Limits & limits = qwen ? qwen_ : others_;
    const size_t   n      = atoms.size();
    auto           edits  = find_edits(scores, limits);
    keep_meaning(atoms, edits);
    const auto spoken = best_labels<kSpokenLabels>(kSpokenChain, rows_of(scores, &Scores::spoken));

    const auto next_kept = [&](size_t i) {
        while (i < n && edits[i] != Edit::keep) ++i;
        return i;
    };
    std::string text;
    for (size_t i = next_kept(0), next; i < n; i = next) {
        const size_t first = i;
        std::string  word(atoms[i].core);
        if (limits.write_numbers && spoken[i] % 2 == 1) {
            size_t end = i + 1;
            while (end < n && spoken[end] == spoken[i] + 1) ++end;
            const bool all_stay = std::ranges::all_of(std::span(edits).subspan(i, end - i), [](Edit e) { return e == Edit::keep; });
            const auto words    = atoms.subspan(i, end - i) | std::views::transform(&Atom::core) | std::ranges::to<std::vector>();
            if (auto written = all_stay ? write_spoken(static_cast<Spoken>(spoken[i] / 2), words) : std::nullopt) word = std::move(*written), i = end - 1;
        }
        next = next_kept(i + 1);

        const auto   heard = atoms.subspan(first, i + 1 - first);
        const size_t mark  = keeps_marks(word) || std::ranges::any_of(heard, keeps_marks, &Atom::core) ? 0 : find_mark(atoms, scores, i, next, qwen);
        if (!keeps_case(word) && std::ranges::none_of(heard, keeps_case, &Atom::core)) change_case(word, confident(scores[first].letter_case, limits.least_case));
        std::string gap(next == n ? atoms.back().gap : atoms[i].gap);
        change_mark(word, gap, mark, next < n ? &atoms[next] : nullptr);
        (text += word) += gap;
    }
    finish_text(text, limits.write_numbers);
    return text;
}

}  // namespace cex::cleanup
