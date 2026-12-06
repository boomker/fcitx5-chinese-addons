/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _FCITX_PINYIN_SHUANGPINCANDIDATE_H_
#define _FCITX_PINYIN_SHUANGPINCANDIDATE_H_

#include <libime/core/historybigram.h>
#include <libime/core/lattice.h>
#include <libime/core/userlanguagemodel.h>
#include <libime/pinyin/pinyincontext.h>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fcitx {

struct ShuangpinCorrection {
    std::string word;
    std::string encodedPinyin;
    std::string code;
    size_t inputLength = 2;
    // Decoder-comparable score, including the correction and end-of-sentence costs.
    float score = 0;
};

// A verified full-input recovery may outrank a head that is too short for
// the complete two-key syllables in the unselected input. Longer heads can
// be valid initial abbreviations and keep their existing order.
bool preferShuangpinCorrectionForLength(
    std::string_view input, const ShuangpinCorrection &correction,
    std::string_view firstCandidate);

enum class ShuangpinCorrectionPlacement {
    Default,
    Adaptive,
    Deferred,
    AfterLegal
};
using ShuangpinCorrectionPlacements =
    std::unordered_map<std::string, ShuangpinCorrectionPlacement>;

ShuangpinCorrectionPlacement
shuangpinCorrectionPlacement(const libime::HistoryBigram &history,
                             const ShuangpinCorrectionPlacements &placements,
                             std::string_view scope);
// A first reset off the homepage moves behind all legal candidates. On-page
// learning resets to Default; resetting Default moves it off the homepage.
ShuangpinCorrectionPlacement resetShuangpinCorrection(
    libime::HistoryBigram &history, ShuangpinCorrectionPlacements &placements,
    std::string_view scope, std::string_view word, bool isOnFirstPage = true);

// Stable across restarts and correction-option changes; isolates scheme and
// input.
std::string shuangpinSelectionScope(const libime::ShuangpinProfile &profile,
                                    std::string_view keys);
bool hasShuangpinSelections(const libime::HistoryBigram &history,
                            std::string_view scope);
void learnShuangpinSelection(libime::HistoryBigram &history,
                             std::string_view scope, std::string_view word);
// Stable ties preserve the supplied engine order, including the initial
// fallback slot. An optional correction index refers to words, not display
// slots: its first two selections add no promotion, later selections advance
// gradually, including promotion to the first position.
std::vector<size_t>
rankShuangpinCandidates(std::span<const std::string_view> words,
                        const libime::HistoryBigram &history,
                        std::string_view scope,
                        std::optional<size_t> correctionIndex = std::nullopt);

// At most three full-input corrections. Two-key recovery keeps its scoped
// personal/contextual choice; longer inputs use constrained recovery decoding.
// Other entries preserve useful static-frequency
// and contextual alternatives for later pages. This does not change input,
// shared fuzzy options, context, or dictionary history.
std::vector<ShuangpinCorrection>
shuangpinCorrections(const libime::PinyinContext &context,
                     const libime::HistoryBigram *history = nullptr);

// The primary correction, retained for callers that only need eligibility.
std::optional<ShuangpinCorrection>
shuangpinCorrection(const libime::PinyinContext &context,
                    const libime::HistoryBigram *history = nullptr);

// Fully spelled words and words the user has learned are never suppressed.
bool isRareShuangpinAbbreviation(const libime::SentenceResult &candidate,
                                 const libime::UserLanguageModel &model);

// Long-word completions have more syllables than matched input segments.
// Keep common and learned completions eligible for the automatic first page.
bool isRareShuangpinCompletion(const libime::SentenceResult &candidate,
                              const libime::UserLanguageModel &model);

} // namespace fcitx

#endif
