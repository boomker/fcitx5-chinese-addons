/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _PINYIN_ENGLISHPREDICTION_H_
#define _PINYIN_ENGLISHPREDICTION_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <istream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fcitx {

class UnixFD;

struct EnglishPrediction {
    std::string word;
    uint16_t cost;
    // Number of typed key positions matched by this spelling.
    size_t matchedLength = 0;
    bool isCommon(bool automaticCompletion = false) const;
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

    EnglishPredictor();
    ~EnglishPredictor();

    bool load(const UnixFD &fd);
    bool load(std::istream &stream);
    // Only literal lowercase spellings qualify for raw Shuangpin insertion.
    bool contains(std::string_view word) const;
    // Keep the history prefix common to the typed key and any contraction.
    size_t historyPrefixLength(std::string_view prefix) const;
    bool isCommon(std::string_view word,
                  bool automaticCompletion = false) const;
    static size_t wildcardPosition(const std::vector<std::string> &letters);
    // Apply the filter before ranking. With a preferred length, take up to
    // limit matches in each length group and return the preferred group first.
    // One "*" group matches zero or more characters. Later groups match the
    // end of the word. A trailing "*" ranks completions first.
    // Rank learned frequencies ahead of dictionary weights within each group.
    // An exact-only query never visits longer dictionary entries.
    // With learnedLookup, query only accepted dictionary spellings and return
    // positive-frequency matches. This avoids enumerating a history prefix.
    std::vector<EnglishPrediction>
    match(const std::vector<std::string> &letters, size_t limit,
          const std::function<bool(const EnglishPrediction &)> &accept = {},
          std::optional<size_t> preferredMaxLength = std::nullopt,
          const LearnedFrequencies &learnedFrequencies = {},
          bool exactOnly = false,
          const std::function<int32_t(std::string_view)> &learnedLookup = {}) const;

private:
    struct Dictionary;
    std::unique_ptr<Dictionary> dictionary_;
};

} // namespace fcitx

#endif
