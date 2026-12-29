#include "../base/apple.h"
#include "../base/text.hpp"
#include "cleanup.hpp"
#include "words.hpp"

#import <NaturalLanguage/NaturalLanguage.h>

namespace cex {

bool is_english(std::string_view text) {
    constexpr size_t kEnough = 600;
    constexpr double kSure   = 0.7;  // 98 % of the English texts with four words are over it.
    std::string      words;
    for (const auto word : split_words(text)) {
        if (cleanup::find_word("um umm uh uhm er erm hm hmm mm mhm", cleanup::bare(word))) continue;  // "Um" is also a word in Portuguese.
        if (words.size() + word.size() > kEnough) break;
        words.append(word) += ' ';
    }
    @autoreleasepool {
        const auto reader = [[NLLanguageRecognizer alloc] init];
        [reader processString:ns(words)];
        return [reader languageHypothesesWithMaximum:3][NLLanguageEnglish].doubleValue >= kSure;
    }
}

}  // namespace cex
