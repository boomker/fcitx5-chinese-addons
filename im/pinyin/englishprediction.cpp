/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "englishprediction.h"
#include "spell-custom-dict-format.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <fcitx-utils/charutils.h>
#include <fcitx-utils/mappedbuffer.h>
#include <fcitx-utils/unixfd.h>
#include <fcitx-utils/utf8.h>
#include <iterator>
#include <limits>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>

namespace fcitx {
namespace {

// Quantized costs corresponding to the original frequency cutoffs of 50000
// (ordinary words) and 62000 (automatic first-page completions).
constexpr uint16_t commonCost = 14657;
constexpr uint16_t completionCost = 12152;

bool ascii(std::string_view text) {
    return std::ranges::all_of(text, [](unsigned char c) { return c < 0x80; });
}

std::string lowerAscii(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), charutils::tolower);
    return result;
}

std::string withoutApostrophes(std::string word) {
    std::erase(word, '\'');
    return word;
}

struct Contraction {
    std::string key;
    size_t apostrophe;
};

// RadixTrieView checks the node and edge tables. Check the spell-specific
// bounds before publishing the view, without expanding the keys into words.
bool validDictionary(const SpellDictView &dict,
                     std::vector<Contraction> &contractions) {
    const auto &trie = dict.trie;
    size_t edgesLeft = trie.edgeCount();
    size_t entriesLeft = trie.entryCount();
    const auto visit = [&](auto &&self, uint32_t index, size_t depth) -> bool {
        const auto node = trie.node(index);
        for (const auto entry : trie.entries(node)) {
            if (!depth || !entriesLeft) {
                return false;
            }
            --entriesLeft;
            const auto ref = unpackSpellWordRef(entry.value);
            if (ref.len) {
                if (size_t{ref.offset} + ref.len > dict.stringPool.size()) {
                    return false;
                }
                const auto word = dict.stringPool.substr(ref.offset, ref.len);
                if (word.find('\0') != std::string_view::npos ||
                    !utf8::validate(word)) {
                    return false;
                }
                if (ref.flags & kSpellWordFlagApostropheOmitted) {
                    const auto pos = word.find('\'');
                    if (pos == std::string_view::npos) {
                        return false;
                    }
                    contractions.push_back(
                        {withoutApostrophes(lowerAscii(word)), pos});
                }
            }
        }
        for (const auto edge : trie.edges(node)) {
            if (!edgesLeft || edge.label.find('\0') != std::string_view::npos) {
                return false;
            }
            --edgesLeft;
            const auto length = ascii(edge.label)
                                    ? edge.label.size()
                                    : utf8::lengthValidated(edge.label);
            if (length > dict.maxKeyChars - depth ||
                !self(self, edge.child, depth + length)) {
                return false;
            }
        }
        return true;
    };
    return entriesLeft && visit(visit, RadixTrieView::kRoot, 0) && !edgesLeft &&
           !entriesLeft;
}

} // namespace

struct EnglishPredictor::Dictionary {
    // The view borrows either the file mapping or the stream's owned storage.
    MappedBuffer mapping;
    std::vector<char> storage;
    SpellDictView view{};
    // Only the spellings with an omitted apostrophe need extra metadata.
    std::vector<Contraction> contractions;

    bool init(std::span<const std::byte> bytes) {
        const auto parsed = parseSpellDict(bytes);
        if (!parsed || !validDictionary(*parsed, contractions)) {
            return false;
        }
        std::ranges::sort(contractions, {}, &Contraction::key);
        view = *parsed;
        return true;
    }

    std::optional<uint16_t> literalCost(std::string_view word) const {
        if (word.empty() || word.size() > view.maxKeyChars || !ascii(word)) {
            return std::nullopt;
        }
        const auto prefix = view.trie.walkPrefix(word);
        if (!prefix || !prefix->remainingLabel.empty()) {
            return std::nullopt;
        }
        // An omitted apostrophe can share a key with an unrelated word.
        // "we'll" must not supply the cost or literal membership of "well".
        for (const auto entry :
             view.trie.entries(view.trie.node(prefix->node))) {
            const auto ref = unpackSpellWordRef(entry.value);
            if (!(ref.flags & kSpellWordFlagApostropheOmitted)) {
                return entry.weight;
            }
        }
        return std::nullopt;
    }
};

EnglishPredictor::EnglishPredictor() = default;
EnglishPredictor::~EnglishPredictor() = default;

bool EnglishPredictor::load(const UnixFD &fd) {
    dictionary_.reset();
    if (!fd.isValid()) {
        return false;
    }
    auto dict = std::make_unique<Dictionary>();
    try {
        dict->mapping = MappedBuffer(fd);
    } catch (const std::exception &) {
        return false;
    }
    if (!dict->init(dict->mapping.span())) {
        return false;
    }
    dictionary_ = std::move(dict);
    return true;
}

bool EnglishPredictor::load(std::istream &stream) {
    dictionary_.reset();
    auto dict = std::make_unique<Dictionary>();
    dict->storage.assign(std::istreambuf_iterator<char>(stream),
                         std::istreambuf_iterator<char>());
    if (stream.bad() || !dict->init(std::as_bytes(std::span(dict->storage)))) {
        return false;
    }
    dictionary_ = std::move(dict);
    return true;
}

bool EnglishPredictor::contains(std::string_view word) const {
    return dictionary_ && dictionary_->literalCost(word).has_value();
}

size_t EnglishPredictor::historyPrefixLength(std::string_view prefix) const {
    if (!dictionary_ || prefix.size() < 2 ||
        prefix.size() > dictionary_->view.maxKeyChars) {
        return prefix.size();
    }
    const auto &aliases = dictionary_->contractions;
    const auto lower = lowerAscii(prefix);
    size_t length = prefix.size();
    auto it = std::ranges::lower_bound(aliases, lower, {}, &Contraction::key);
    for (; it != aliases.end() && it->key.starts_with(lower); ++it) {
        length = std::min(length, it->apostrophe);
    }
    // Never enumerate the entire history for a leading apostrophe.
    return std::max(size_t{1}, length);
}

bool EnglishPrediction::isCommon(bool automaticCompletion) const {
    return word.size() >= 5 &&
           cost <= (automaticCompletion ? completionCost : commonCost);
}

bool EnglishPredictor::isCommon(std::string_view word,
                                bool automaticCompletion) const {
    if (!dictionary_ || word.size() < 5 || word.size() > kSpellWordMaxLen) {
        return false;
    }
    const auto cost = dictionary_->literalCost(lowerAscii(word));
    return cost && *cost <= (automaticCompletion ? completionCost : commonCost);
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
    // An apostrophe restored by the dictionary consumes no typed position.
    const auto omitted = input_.find('\'') == std::string_view::npos
                             ? std::ranges::count(word, '\'')
                             : 0;
    size_t index = 0;
    for (auto &c : word) {
        if (omitted && c == '\'') {
            continue;
        }
        c = letter(c, index++, word.size() - omitted);
    }
}

size_t
EnglishPredictor::wildcardPosition(const std::vector<std::string> &letters) {
    return std::ranges::find(letters, "*") - letters.begin();
}

std::vector<EnglishPrediction> EnglishPredictor::match(
    const std::vector<std::string> &letters, size_t limit,
    const std::function<bool(const EnglishPrediction &)> &accept,
    std::optional<size_t> preferredMaxLength,
    const LearnedFrequencies &learnedFrequencies, bool exactOnly,
    const std::function<int32_t(std::string_view)> &learnedLookup) const {
    if (!dictionary_ || !limit || letters.empty()) {
        return {};
    }
    const auto &dict = dictionary_->view;
    const auto &trie = dict.trie;
    const auto star = wildcardPosition(letters);
    const bool wildcard = star < letters.size();
    const auto prefix = std::span(letters).first(star);
    const auto suffix = std::span(letters).subspan(star + wildcard);
    const auto minLength = prefix.size() + suffix.size();
    const bool trailingWildcard = wildcard && suffix.empty();
    if (prefix.empty() || minLength > dict.maxKeyChars ||
        std::ranges::find(suffix, "*") != suffix.end() ||
        std::ranges::any_of(letters,
                            [](const auto &set) { return set.empty(); })) {
        return {};
    }
    const bool apostrophe = std::ranges::any_of(letters, [](const auto &set) {
        return set.find('\'') != std::string::npos;
    });
    const auto skipFlag = apostrophe ? kSpellWordFlagApostropheOmitted
                                     : kSpellWordFlagHasApostrophe;

    struct RankedMatch {
        EnglishPrediction prediction;
        int32_t learned;
        size_t length;
        bool otherPrefix;
    };
    const auto rank = [&](const RankedMatch &m) {
        const bool exact = m.length == minLength;
        return std::tuple{trailingWildcard && exact,
                          -m.learned,
                          !wildcard && !exact,
                          m.otherPrefix,
                          m.prediction.cost,
                          m.length,
                          std::string_view(m.prediction.word)};
    };
    const auto less = [&](const RankedMatch &left, const RankedMatch &right) {
        return rank(left) < rank(right);
    };
    std::array<std::vector<RankedMatch>, 2> groups;
    std::string key;
    key.reserve(dict.maxKeyChars);
    std::string bestPrefix;
    uint16_t bestCost = std::numeric_limits<uint16_t>::max();

    const auto collect = [&](const RadixTrieView::Node &node, bool findPrefix) {
        const auto length = key.size();
        if (length < minLength) {
            return;
        }
        for (size_t i = 0; i < suffix.size(); ++i) {
            if (suffix[i].find(key[length - suffix.size() + i]) ==
                std::string::npos) {
                return;
            }
        }
        const auto entries = trie.entries(node);
        std::vector<std::string> seen;
        for (const auto entry : entries) {
            const auto ref = unpackSpellWordRef(entry.value);
            if (ref.flags & skipFlag) {
                continue;
            }
            const auto text = ref.len
                                  ? dict.stringPool.substr(ref.offset, ref.len)
                                  : std::string_view(key);
            if (ref.len && !ascii(text)) {
                continue;
            }
            EnglishPrediction prediction{ref.len ? lowerAscii(text) : key,
                                         entry.weight, length};
            if (accept && !accept(prediction)) {
                continue;
            }
            if (findPrefix) {
                if (bestPrefix.empty() || entry.weight < bestCost) {
                    bestPrefix = key;
                    bestCost = entry.weight;
                }
                continue;
            }
            // The compiler sorts entries by increasing cost. Keep only the
            // best accepted variant of each case-folded spelling at this key.
            if (entries.size() > 1) {
                if (std::ranges::find(seen, prediction.word) != seen.end()) {
                    continue;
                }
                seen.push_back(prediction.word);
            }
            int32_t learned = 0;
            if (learnedLookup) {
                learned = learnedLookup(prediction.word);
                if (learned <= 0) {
                    continue;
                }
            } else if (!learnedFrequencies.empty()) {
                const auto it = learnedFrequencies.find(prediction.word);
                if (it != learnedFrequencies.end() && it->second > 0) {
                    learned = it->second;
                }
            }
            auto &group =
                groups[preferredMaxLength && length > *preferredMaxLength];
            RankedMatch item{std::move(prediction), learned, length,
                             !key.starts_with(bestPrefix)};
            if (group.size() == limit) {
                if (!less(item, group.front())) {
                    continue;
                }
                std::pop_heap(group.begin(), group.end(), less);
                group.pop_back();
            }
            group.push_back(std::move(item));
            std::push_heap(group.begin(), group.end(), less);
        }
    };

    // Index history only if a cost cutoff is actually reached. A learned
    // spelling protects its own branch, including an apostrophe-free alias.
    std::optional<std::vector<std::string>> learnedKeys;
    const auto hasLearned = [&] {
        if (learnedFrequencies.empty()) {
            return false;
        }
        if (!learnedKeys) {
            auto &keys = learnedKeys.emplace();
            keys.reserve(learnedFrequencies.size());
            for (const auto &[word, count] : learnedFrequencies) {
                if (count > 0) {
                    keys.push_back(apostrophe ? word
                                              : withoutApostrophes(word));
                }
            }
            std::ranges::sort(keys);
        }
        const auto it = std::ranges::lower_bound(*learnedKeys, key);
        return it != learnedKeys->end() && it->starts_with(key);
    };

    // Beyond the exact length, no descendant can outrank a completion
    // on length alone. A strictly worse minimum cost can then rule out a
    // whole branch, provided neither history nor prefix preference can win.
    const auto canSkip = [&](const RadixTrieView::Node &node, size_t length) {
        // Dictionary cost cannot bound an unqueried word's history frequency.
        // Walk matching dictionary entries, keeping only the bounded heaps;
        // neither enumerate history nor prune a potentially learned winner.
        if (learnedLookup) {
            return false;
        }
        if (length <= minLength) {
            return false;
        }
        const auto full = [&](const auto &group) {
            if (group.size() < limit) {
                return false;
            }
            const auto &worst = group.front();
            return !(trailingWildcard && worst.length == minLength) &&
                   !worst.otherPrefix &&
                   node.minWeight() > worst.prediction.cost;
        };
        const bool outside =
            preferredMaxLength
                ? (length > *preferredMaxLength || full(groups[0])) &&
                      full(groups[1])
                : full(groups[0]);
        return outside && !hasLearned();
    };

    // Only follow matching compressed edges. With a grouped trailing star,
    // choose the most frequent exact spelling before ranking completions.
    const auto visit = [&](auto &&self, uint32_t index,
                           bool findPrefix) -> void {
        const auto node = trie.node(index);
        const auto length = key.size();
        if (canSkip(node, length)) {
            return;
        }
        collect(node, findPrefix);
        if ((exactOnly || findPrefix) && length == minLength) {
            return;
        }
        for (const auto edge : trie.edges(node)) {
            if ((exactOnly || findPrefix) &&
                length + edge.label.size() > minLength) {
                continue;
            }
            bool matches = true;
            for (size_t i = 0; i < edge.label.size(); ++i) {
                const char c = edge.label[i];
                if (static_cast<unsigned char>(c) >= 0x80 ||
                    (length + i < prefix.size() &&
                     prefix[length + i].find(c) == std::string::npos)) {
                    matches = false;
                    break;
                }
            }
            if (matches) {
                key.append(edge.label);
                self(self, edge.child, findPrefix);
                key.resize(length);
            }
        }
    };
    if (trailingWildcard && !exactOnly &&
        std::ranges::any_of(prefix,
                            [](const auto &set) { return set.size() > 1; })) {
        visit(visit, RadixTrieView::kRoot, true);
    }
    visit(visit, RadixTrieView::kRoot, false);
    std::vector<EnglishPrediction> result;
    result.reserve(groups[0].size() + groups[1].size());
    for (auto &group : groups) {
        std::sort_heap(group.begin(), group.end(), less);
        for (auto &match : group) {
            result.push_back(std::move(match.prediction));
        }
    }
    return result;
}

} // namespace fcitx
