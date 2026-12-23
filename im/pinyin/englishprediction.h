/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _PINYIN_ENGLISHPREDICTION_H_
#define _PINYIN_ENGLISHPREDICTION_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <istream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fcitx {

struct EnglishPrediction {
    std::string word;
    unsigned frequency;
};

// Match case before the wildcard by position and after it from the word end.
class EnglishInputCase {
public:
    EnglishInputCase(std::string_view input = {},
                     size_t star = std::string_view::npos);
    char letter(char c, size_t index, size_t wordLength = 0) const;
    void apply(std::string &word) const;

private:
    std::string_view input_;
    size_t star_;
    bool allUpper_;
};

class EnglishPredictor {
public:
    using LearnedFrequencies = std::unordered_map<std::string, int32_t>;

    bool load(std::istream &stream);
    // Look up a lowercase spelling without suggesting completions.
    bool contains(std::string_view word) const {
        return !exactMatches(word).empty();
    }
    static size_t wildcardPosition(const std::vector<std::string> &letters);
    // Apply the filter before ranking. With a preferred length, take up to
    // limit matches in each length group and return the preferred group first.
    // One "*" group matches zero or more characters. Later groups match the
    // end of the word. A trailing "*" ranks completions first.
    // Rank learned frequencies ahead of dictionary weights within each group.
    // An exact-only query never visits longer dictionary entries.
    std::vector<EnglishPrediction>
    match(const std::vector<std::string> &letters, size_t limit,
          const std::function<bool(const EnglishPrediction &)> &accept = {},
          std::optional<size_t> preferredMaxLength = std::nullopt,
          const LearnedFrequencies &learnedFrequencies = {},
          bool exactOnly = false) const;

private:
    std::span<const uint32_t> exactMatches(std::string_view word) const;
    std::vector<EnglishPrediction> words_;
    std::array<std::map<size_t, std::vector<uint32_t>>, 128> wordsByInitial_;
};

} // namespace fcitx

#endif
