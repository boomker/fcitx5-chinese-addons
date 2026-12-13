/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _FCITX_PINYIN_CANDIDATEBALANCE_H_
#define _FCITX_PINYIN_CANDIDATEBALANCE_H_

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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
    // Number of extra candidates always listed after this one, including Lua
    // results and symbols when folding is disabled.
    size_t attachedCount = 0;
    // Whether a foldable run of symbols such as emoji follows this one.
    bool hasSymbol = false;
    bool bestAbbreviation = false;
    // Number of symbols attached to this candidate, including choices folded
    // behind a visible symbol head.
    size_t symbolCount = 0;
    // Common English candidates deferred by length or rank cannot use the
    // homepage's shared word allowance.
    bool englishFirstPageEligible = true;
};

struct CandidatePlacement {
    // Index into the candidates that were passed in.
    size_t index = 0;
    // Whether only the first symbol of the candidate is listed, with the
    // others folded into it. All symbols are listed otherwise.
    bool foldSymbols = false;
    // An independent run that would use another front-page symbol slot is
    // listed in full immediately after the front page instead.
    bool deferSymbols = false;

    bool operator==(const CandidatePlacement &other) const = default;
};

// Promote a root through movable slots only; keep explicit pins and each
// root's symbol-folding metadata at their original identities.
bool promoteCandidatePreservingPins(
    std::span<CandidatePlacement> placements,
    std::span<const CandidateInfo> candidates, size_t preferredIndex);

// Both functions below take the candidates in engine order and place every
// one of them exactly once. They share two rules:
//
// - A single character that is merely a guess, such as a correction, does not
//   lead the list while the input spells a character or a dictionary word.
//   The first of those leads instead.
// - The front page has at most one symbol. The first run is folded into its
//   first symbol; independent runs that would also land there wait until
//   immediately after the front page. Runs behind it are listed in full.

struct TwoKeyBalanceLimits {
    // Number of candidates that count as the front page.
    size_t frontSize = 5;
    // Words (Chinese and English together) allowed on the front page.
    size_t frontPhrases = 2;
};

// Lay out the candidates of a two key shuangpin input. The two keys spell one
// syllable, but abbreviation matching also reads them as the initials of a two
// character word, which buries the characters of the syllable.
//
// When exact syllable characters can fill the page alongside one Chinese word
// and one English word (when available), they take priority over extra Chinese
// abbreviation words and symbol entries. If the characters run out, held-back
// words take the room that is left.
//
// Behind the front page come the remaining characters of the syllable, then
// the remaining words, then the rare English words, and finally everything
// else. Engine order is kept inside each of these groups.
std::vector<CandidatePlacement>
balanceTwoKeyCandidates(std::span<const CandidateInfo> candidates,
                        const TwoKeyBalanceLimits &limits = {});

// Lay out the candidates of any other input. Engine order is kept, except that
// rare English words wait until the front page is full and every candidate
// that spells exactly the input has been placed.
std::vector<CandidatePlacement>
arrangeCandidates(std::span<const CandidateInfo> candidates,
                  size_t frontSize = 5);

// Personal preference already determined the order; only apply symbol folding.
std::vector<CandidatePlacement>
placeCandidatesInOrder(std::span<const CandidateInfo> candidates,
                       size_t frontSize = 5);

struct FirstPageCandidateInfo {
    bool fixed = false;
    bool abbreviation = false;
    bool bestAbbreviation = false;
    bool fallback = false;
    bool deferredFallback = false;
    bool rareEnglish = false;
    bool rareCompletion = false;
    bool luaCandidate = false;
};

struct FirstPageCandidateOrder {
    std::vector<size_t> indices;
    size_t firstPageSize = 0;
};

// Page mapping only: keep every fixed slot and the ordinary relative order.
// Reserve the second slot for recovery only with at least four visible items,
// and one available front slot for the best abbreviation; other abbreviations
// wait behind the front page. Fixed user slots win over requested hints.
FirstPageCandidateOrder
abbreviationFirstPageOrder(std::span<const FirstPageCandidateInfo> candidates,
                           size_t capacity);

// Whether word is an everyday English word of two to four letters.
bool isCommonShortEnglishWord(std::string_view word);

// The words of the spell checker's English dictionary that are used often.
class FrequentEnglishWords {
public:
    // Read a dictionary in the format of spell/en_dict.fscd. Malformed data
    // leaves the words that were read up to that point.
    void load(std::string_view data);

    // Look up the word ignoring case. Only words of at least five letters are
    // kept. Homepage completions require a higher dictionary weight.
    bool contains(std::string_view word,
                  bool automaticCompletion = false) const;

private:
    std::vector<std::pair<std::string, unsigned>> words_;
};

} // namespace fcitx

#endif // _FCITX_PINYIN_CANDIDATEBALANCE_H_
