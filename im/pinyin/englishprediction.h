/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _PINYIN_ENGLISHPREDICTION_H_
#define _PINYIN_ENGLISHPREDICTION_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <istream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fcitx {

struct EnglishPrediction {
    std::string word;
    unsigned frequency;
};

class EnglishPredictor {
public:
    bool load(std::istream &stream);
    static bool hasTrailingWildcard(const std::vector<std::string> &letters);
    // Apply the filter before ranking. With a preferred length, take up to
    // limit matches in each length group and return the preferred group first.
    // A trailing "*" group matches any suffix and ranks completions first.
    // Rank learned frequencies ahead of dictionary weights within each group.
    std::vector<EnglishPrediction>
    match(const std::vector<std::string> &letters, size_t limit,
          const std::function<bool(const EnglishPrediction &)> &accept = {},
          std::optional<size_t> preferredMaxLength = std::nullopt,
          const std::function<int32_t(std::string_view)> &learnedFrequency = {})
        const;

private:
    std::vector<EnglishPrediction> words_;
};

} // namespace fcitx

#endif
