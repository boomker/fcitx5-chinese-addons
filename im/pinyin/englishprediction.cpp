/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "englishprediction.h"
#include <algorithm>
#include <fcitx-utils/charutils.h>
#include <bitset>
#include <cstdint>
#include <iterator>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace fcitx {

bool EnglishPredictor::load(std::istream &stream) {
    words_.clear();
    for (auto &lengths : wordsByInitial_) {
        lengths.clear();
    }
    const std::string bytes{std::istreambuf_iterator<char>(stream),
                            std::istreambuf_iterator<char>()};
    std::string_view data(bytes);
    if (!data.starts_with("FSCD0000") || data.size() < 12) {
        return false;
    }
    const auto byte = [&](size_t index) {
        return static_cast<uint32_t>(static_cast<uint8_t>(data[index]));
    };
    const auto count = byte(8) | byte(9) << 8 | byte(10) << 16 | byte(11) << 24;
    data.remove_prefix(12);
    std::vector<EnglishPrediction> words;
    // The count must fit at least one weight, letter and NUL per entry.
    if (count > data.size() / 4) {
        return false;
    }
    words.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        if (data.size() < 3) {
            return false;
        }
        const unsigned weight =
            static_cast<uint8_t>(data[0]) | static_cast<uint8_t>(data[1]) << 8;
        data.remove_prefix(2);
        const auto length = data.find(char(0));
        if (length == std::string_view::npos || length == 0) {
            return false;
        }
        std::string word(data.substr(0, length));
        if (std::ranges::all_of(word,
                                [](unsigned char c) { return c < 0x80; })) {
            for (auto &c : word) {
                if (c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            }
            words.push_back({std::move(word), weight});
        }
        data.remove_prefix(length + 1);
    }
    if (!data.empty()) {
        return false;
    }
    words_ = std::move(words);
    for (uint32_t i = 0; i < words_.size(); ++i) {
        const auto &word = words_[i].word;
        wordsByInitial_[static_cast<unsigned char>(word.front())][word.size()]
            .push_back(i);
    }
    const auto wordForIndex = [this](uint32_t index) -> std::string_view {
        return words_[index].word;
    };
    for (auto &lengths : wordsByInitial_) {
        for (auto &[length, indices] : lengths) {
            if (!std::ranges::is_sorted(indices, {}, wordForIndex)) {
                std::ranges::sort(indices, {}, wordForIndex);
            }
        }
    }
    return true;
}

EnglishInputCase::EnglishInputCase(std::string_view input, size_t star)
    : input_(input), star_(star),
      allUpper_(std::ranges::count_if(input, charutils::isupper) > 1 &&
                std::ranges::none_of(input, charutils::islower)) {}

char EnglishInputCase::letter(char c, size_t index, size_t wordLength) const {
    if (allUpper_) {
        return charutils::toupper(c);
    }
    if (star_ < input_.size() && index >= star_) {
        const auto fromEnd = wordLength - index;
        if (fromEnd >= input_.size() - star_) {
            return charutils::tolower(c);
        }
        index = input_.size() - fromEnd;
    }
    return index < input_.size() && charutils::isupper(input_[index])
               ? charutils::toupper(c)
               : charutils::tolower(c);
}

void EnglishInputCase::apply(std::string &word) const {
    for (size_t i = 0; i < word.size(); ++i) {
        word[i] = letter(word[i], i, word.size());
    }
}

std::span<const uint32_t>
EnglishPredictor::exactMatches(std::string_view word) const {
    if (word.empty()) {
        return {};
    }
    const auto initial = static_cast<unsigned char>(word.front());
    if (initial >= wordsByInitial_.size()) {
        return {};
    }
    const auto &lengths = wordsByInitial_[initial];
    const auto bucket = lengths.find(word.size());
    if (bucket == lengths.end()) {
        return {};
    }
    const auto wordForIndex = [this](uint32_t index) -> std::string_view {
        return words_[index].word;
    };
    return std::ranges::equal_range(bucket->second, word, {}, wordForIndex);
}

size_t EnglishPredictor::wildcardPosition(
    const std::vector<std::string> &letters) {
    return std::ranges::find(letters, "*") - letters.begin();
}

std::vector<EnglishPrediction> EnglishPredictor::match(
    const std::vector<std::string> &letters, size_t limit,
    const std::function<bool(const EnglishPrediction &)> &accept,
    std::optional<size_t> preferredMaxLength,
    const LearnedFrequencies &learnedFrequencies, bool exactOnly) const {
    const auto star = wildcardPosition(letters);
    const bool wildcard = star < letters.size();
    const auto prefix = std::span(letters).first(star);
    const auto suffix = std::span(letters).subspan(star + wildcard);
    const auto minLength = prefix.size() + suffix.size();
    const bool trailingWildcard = wildcard && suffix.empty();
    if (prefix.empty() || !limit ||
        std::ranges::find(suffix, "*") != suffix.end() ||
        std::ranges::any_of(letters,
                            [](const auto &set) { return set.empty(); })) {
        return {};
    }
    struct RankedMatch {
        const EnglishPrediction *entry;
        int32_t learned;
    };
    std::array<std::vector<RankedMatch>, 2> staticMatches;
    const EnglishPrediction *bestExact = nullptr;
    const auto isLonger = [&](const EnglishPrediction &entry) {
        return preferredMaxLength && entry.word.size() > *preferredMaxLength;
    };
    const auto matches = [&](std::string_view word) {
        if (word.size() < minLength) {
            return false;
        }
        for (size_t i = 1; i < prefix.size(); ++i) {
            if (prefix[i].find(word[i]) == std::string::npos) {
                return false;
            }
        }
        const auto start = word.size() - suffix.size();
        for (size_t i = 0; i < suffix.size(); ++i) {
            if (suffix[i].find(word[start + i]) == std::string::npos) {
                return false;
            }
        }
        return true;
    };
    std::bitset<128> visitedInitials;
    for (const unsigned char initial : prefix.front()) {
        if (initial >= wordsByInitial_.size() || visitedInitials.test(initial)) {
            continue;
        }
        visitedInitials.set(initial);
        const auto &lengths = wordsByInitial_[initial];
        const auto end = exactOnly ? lengths.upper_bound(minLength)
                                   : lengths.end();
        for (auto bucket = lengths.lower_bound(minLength); bucket != end;
             ++bucket) {
            for (const auto index : bucket->second) {
                const auto &entry = words_[index];
                if (!matches(entry.word) || (accept && !accept(entry))) {
                    continue;
                }
                if (trailingWildcard && entry.word.size() == minLength &&
                    (!bestExact || entry.frequency > bestExact->frequency ||
                     (entry.frequency == bestExact->frequency &&
                      &entry < bestExact))) {
                    // Preserve dictionary order on a tie across buckets.
                    bestExact = &entry;
                }
                staticMatches[isLonger(entry)].push_back({&entry, 0});
            }
        }
    }

    std::array<std::vector<RankedMatch>, 2> learnedMatches;
    std::unordered_set<const EnglishPrediction *> learnedEntries;
    for (const auto &[word, frequency] : learnedFrequencies) {
        if (frequency <= 0 || word.size() < minLength ||
            (exactOnly && word.size() != minLength) ||
            prefix.front().find(word.front()) == std::string::npos ||
            !matches(word)) {
            continue;
        }
        for (const auto index : exactMatches(word)) {
            const auto &entry = words_[index];
            if (!accept || accept(entry)) {
                learnedMatches[isLonger(entry)].push_back({&entry, frequency});
                learnedEntries.insert(&entry);
            }
        }
    }
    const auto rank = [&](const RankedMatch &match) {
        const auto &entry = *match.entry;
        const bool exact = entry.word.size() == minLength;
        // With grouped keys, prefer completions of the most likely spelling.
        const bool otherPrefix =
            bestExact && !entry.word.starts_with(bestExact->word);
        return std::tuple{trailingWildcard && exact,
                          -match.learned,
                          !wildcard && !exact,
                          otherPrefix,
                          -static_cast<int>(entry.frequency),
                          entry.word.size(),
                          std::string_view(entry.word)};
    };
    const auto less = [&](const auto &left, const auto &right) {
        return rank(left) < rank(right);
    };
    std::vector<EnglishPrediction> result;
    const auto keepBest = [&](std::vector<RankedMatch> &group) {
        const auto end = group.begin() + std::min(limit, group.size());
        std::partial_sort(group.begin(), end, group.end(), less);
        group.resize(end - group.begin());
    };
    for (size_t i = 0; i < staticMatches.size(); ++i) {
        auto &base = staticMatches[i];
        auto &learned = learnedMatches[i];
        keepBest(base);
        if (!learned.empty()) {
            // A positive count only improves rank. Merge every learned match
            // with the static top results to retain learned low-weight words.
            for (const auto &match : base) {
                if (!learnedEntries.contains(match.entry)) {
                    learned.push_back(match);
                }
            }
            keepBest(learned);
        }
        for (const auto &match : learned.empty() ? base : learned) {
            result.push_back(*match.entry);
        }
    }
    return result;
}

} // namespace fcitx
