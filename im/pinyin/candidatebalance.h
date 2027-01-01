/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _FCITX_PINYIN_CANDIDATEBALANCE_H_
#define _FCITX_PINYIN_CANDIDATEBALANCE_H_

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace fcitx {

// What a candidate is, relative to the input that is still pending.
enum class CandidateKind {
    // A character spelled by exactly the input.
    Single,
    // Any other single character: a correction, a match of the leading part
    // of the input only, a character unknown to the language model.
    LooseSingle,
    // A dictionary word spelled by exactly the input.
    Phrase,
    // Several dictionary words the engine chained to spell exactly the input.
    Sentence,
    // A longer candidate that only matches through a correction, or that
    // matches the leading part of the input only.
    LoosePhrase,
    // An English word that is common enough to stay where the engine put it.
    CommonEnglish,
    // Any other English word.
    RareEnglish,
    // A single character fixed at its position by the user or the engine.
    PinnedSingle,
    // A longer candidate fixed at its position by the user or the engine.
    PinnedPhrase,
};

struct CandidateInfo {
    CandidateKind kind = CandidateKind::LooseSingle;
    bool hasSymbol = false;
};

struct CandidatePlacement {
    // Index into the candidates that were passed in.
    size_t index = 0;
    // Whether only the first symbol of the candidate is listed, with the
    // others folded into it. All symbols are listed otherwise.
    bool foldSymbols = false;
    bool operator==(const CandidatePlacement &other) const = default;
};

// Promote a root through movable slots only; keep explicit pins and each
// root's symbol-folding metadata at their original identities.
bool promoteCandidatePreservingPins(
    std::span<CandidatePlacement> placements,
    std::span<const CandidateInfo> candidates, size_t preferredIndex);

// Keep the decoder order until explicit preferences have been applied.
std::vector<CandidatePlacement>
placeCandidatesInOrder(std::span<const CandidateInfo> candidates);

struct FirstPageCandidateInfo {
    bool fixed = false;
    bool deferredFallback = false;
    std::optional<size_t> source;
    bool symbol = false;
    bool preferredSymbol = false;
    bool mixedPinyinEnglish = false;
    bool pureAbbreviation = false;
    bool correction = false;
    bool twoKeyChineseWord = false;
};

// Missing limits mean unlimited. Zero is a real limit that defers every
// candidate in that category from the first page.
struct FirstPageCandidateQuotas {
    std::optional<size_t> symbols;
    std::optional<size_t> mixedPinyinEnglish;
    std::optional<size_t> pureAbbreviations;
    std::optional<size_t> corrections;
    std::optional<size_t> twoKeyChineseWords;

    bool configured() const {
        return symbols || mixedPinyinEnglish || pureAbbreviations ||
               corrections || twoKeyChineseWords;
    }
};

struct FirstPageCandidateOrder {
    std::vector<size_t> indices;
    size_t firstPageSize = 0;
};

// Select in native order, with fixed positions and source dependencies.
// All unselected candidates follow the page in their original order.
FirstPageCandidateOrder
abbreviationFirstPageOrder(std::span<const FirstPageCandidateInfo> candidates,
                           size_t capacity,
                           const FirstPageCandidateQuotas &quotas = {});

// Whether word is an everyday English word of two to four letters.
bool isCommonShortEnglishWord(std::string_view word);

} // namespace fcitx

#endif // _FCITX_PINYIN_CANDIDATEBALANCE_H_
