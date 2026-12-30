/*
 * SPDX-FileCopyrightText: 2024-2024 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */

#include "pinyincandidate.h"
#include "candidatepresentation.h"
#include "../../modules/cloudpinyin/cloudpinyin_public.h"
#include "pinyin.h"
#include "pinyinhelper_public.h"
#include <algorithm>
#include <boost/container_hash/hash.hpp>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <fcitx-utils/event.h>
#include <fcitx-utils/eventloopinterface.h>
#include <fcitx-utils/i18n.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/utf8.h>
#include <fcitx/candidateaction.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>
#include <format>
#include <functional>
#include <libime/core/historybigram.h>
#include <libime/core/lattice.h>
#include <libime/pinyin/pinyincontext.h>
#include <libime/pinyin/pinyindecoder.h>
#include <libime/pinyin/pinyindictionary.h>
#include <libime/pinyin/pinyinencoder.h>
#include <libime/pinyin/shuangpinprofile.h>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fcitx {

namespace {

using PinyinCacheKey = std::tuple<std::string, std::string>;
using PinyinCacheLookupKey = std::tuple<std::string_view, std::string_view>;

struct PinyinCacheKeyHash {
    using is_transparent = void;

    size_t operator()(PinyinCacheLookupKey key) const noexcept {
        const auto &[pinyin, candidatePinyin] = key;
        size_t seed = 0;
        boost::hash_combine(seed, pinyin);
        boost::hash_combine(seed, candidatePinyin);
        return seed;
    }
};

using PinyinCache =
    std::unordered_map<PinyinCacheKey, std::optional<libime::PinyinSyllable>,
                       PinyinCacheKeyHash, std::equal_to<>>;

// Helper function to produce the pinyin that matches the best to
// the encoded candidate pinyin.
std::optional<libime::PinyinSyllable>
bestMatchPinyin(std::string_view pinyin, std::string_view candidatePinyin,
                const libime::PinyinContext &context, PinyinCache &cache) {
    if (candidatePinyin.size() < 2) {
        return std::nullopt;
    }

    // Cache hit rate should be very high since there could be only few pinyin
    // matches, so we can use the cache to avoid repeated computation.
    if (auto it = cache.find(PinyinCacheLookupKey{pinyin, candidatePinyin});
        it != cache.end()) {
        return it->second;
    }

    libime::MatchedPinyinSyllablesWithFuzzyFlags syls;
    syls = context.useShuangpin()
               ? libime::PinyinEncoder::shuangpinToSyllablesWithFuzzyFlags(
                     pinyin, *context.shuangpinProfile(), context.fuzzyFlags())
               : libime::PinyinEncoder::stringToSyllablesWithFuzzyFlags(
                     pinyin, context.ime()->correctionProfile().get(),
                     context.fuzzyFlags());
    std::optional<libime::PinyinSyllable> syl;

    if (!syls.empty() && !syls.front().second.empty()) {
        auto candidateInitial =
            static_cast<libime::PinyinInitial>(candidatePinyin[0]);
        auto candidateFinal =
            static_cast<libime::PinyinFinal>(candidatePinyin[1]);

        for (const auto &initial : syls) {
            for (const auto &[final, fuzzy] : initial.second) {
                if (candidateInitial == initial.first) {
                    if (candidateFinal == final ||
                        (final == libime::PinyinFinal::Invalid && !syl)) {
                        syl.emplace(initial.first, final);
                    }
                }
            }
        }
    }

    cache.try_emplace(
        PinyinCacheKey{std::string(pinyin), std::string(candidatePinyin)}, syl);

    return syl;
}

bool isSinglePinyin(const libime::PinyinContext &context, size_t idx) {
    if (idx >= context.candidatesToCursor().size()) {
        return false;
    }
    const auto &result = context.candidatesToCursor()[idx];
    size_t totalSize = 0;
    for (const auto &node : result.sentence()) {
        totalSize +=
            node->as<libime::PinyinLatticeNode>().encodedPinyin().size();
        if (totalSize > 2) {
            return false;
        }
    }
    return totalSize == 2;
}

} // namespace

PinyinPredictCandidateWord::PinyinPredictCandidateWord(PinyinEngine *engine,
                                                       std::string word)
    : CandidateWord(Text(word)), engine_(engine), word_(std::move(word)) {}

void PinyinPredictCandidateWord::select(InputContext *inputContext) const {
    engine_->commitCandidate(inputContext, word_, true);
    auto *state = inputContext->propertyFor(&engine_->factory());
    if (!state->predictWords_) {
        state->predictWords_.emplace();
    }
    auto &predictWords = *state->predictWords_;
    predictWords.push_back({word_, ""});
    // Max history size.
    constexpr size_t maxHistorySize = 5;
    if (predictWords.size() > maxHistorySize) {
        predictWords.erase(predictWords.begin(), predictWords.begin() +
                                                     predictWords.size() -
                                                     maxHistorySize);
    }
    engine_->updatePredict(inputContext);
}

PinyinPredictDictCandidateWord::PinyinPredictDictCandidateWord(
    PinyinEngine *engine, std::string word)
    : CandidateWord(Text(word)), engine_(engine), word_(std::move(word)) {}

void PinyinPredictDictCandidateWord::select(InputContext *inputContext) const {
    engine_->commitCandidate(inputContext, word_, true);
    auto *state = inputContext->propertyFor(&engine_->factory());
    if (!state->predictWords_) {
        state->predictWords_.emplace();
    }
    // Append to last word, instead of push back.
    if (!state->predictWords_->empty()) {
        state->predictWords_->back().first.append(word_);
        state->predictWords_->back().second.clear();
    }
    engine_->updatePredict(inputContext);
}

InsertableAsCustomPhraseInterface::~InsertableAsCustomPhraseInterface() =
    default;

PinyinCandidateIndexInterface::~PinyinCandidateIndexInterface() = default;

PinyinAbstractCandidateWord::PinyinAbstractCandidateWord(size_t selectLength,
                                                         CandidateOrder order)
    : selectLength_(selectLength), order_(std::move(order)) {}

PinyinAbstractCandidateWord::~PinyinAbstractCandidateWord() = default;

StrokeCandidateWord::StrokeCandidateWord(PinyinEngine *engine, std::string hz,
                                         size_t selectLength,
                                         CandidateOrder order)
    : PinyinAbstractCandidateWord(selectLength, order), engine_(engine),
      hz_(std::move(hz)) {
    setText(Text(hz_));
    const auto annotation = engine_->candidatePinyinAnnotation(hz_);
    if (!annotation.empty()) {
        setComment(Text(std::format("({})", annotation)));
    }
}

void StrokeCandidateWord::select(InputContext *inputContext) const {
    engine_->commitCandidate(inputContext, hz_);
    engine_->doReset(inputContext);
}

CustomPhraseCandidateWord::CustomPhraseCandidateWord(
    PinyinEngine *engine, size_t selectLength, CandidateOrder order,
    std::string value, std::string pinRecord)
    : PinyinAbstractCandidateWord(selectLength, order), engine_(engine),
      pinRecord_(std::move(pinRecord)) {
    setText(Text(std::move(value)));
}

void CustomPhraseCandidateWord::select(InputContext *inputContext) const {
    auto *state = inputContext->propertyFor(&engine_->factory());
    auto &context = state->context_;
    if (!state->groupedInput_) {
        engine_->prepareShuangpinSelection(inputContext, selectLength_,
                                           text().toString());
    }
    context.selectCustom(selectLength_, text().toString());
    engine_->updateUI(inputContext);
}

PinyinPunctuationCandidateWord::PinyinPunctuationCandidateWord(
    const PinyinEngine *engine, std::string word, bool isHalf)
    : engine_(engine), word_(std::move(word)) {
    setText(Text(word_));
    if (isHalf) {
        setComment(Text(_("(Half)")));
    }
}

void PinyinPunctuationCandidateWord::select(InputContext *inputContext) const {
    inputContext->commitString(word_);
    engine_->doReset(inputContext);
}

ForgetCandidateWord::ForgetCandidateWord(PinyinEngine *engine, Text text,
                                         size_t index)
    : engine_(engine), index_(index) {
    setText(std::move(text));
}

void ForgetCandidateWord::select(InputContext *inputContext) const {
    engine_->forgetCandidate(inputContext, index_);
}

LuaCandidateWord::LuaCandidateWord(PinyinEngine *engine, size_t selectLength,
                                   std::string word, std::string input,
                                   bool groupedCode)
    : engine_(engine), selectLength_(selectLength), word_(std::move(word)),
      input_(std::move(input)), groupedCode_(groupedCode) {
    setText(Text(word_));
}

void LuaCandidateWord::select(InputContext *inputContext) const {
    auto *state = inputContext->propertyFor(&engine_->factory());
    if (isCodeTrigger()) {
        if ((groupedCode_ ? (!state->groupedInput_ || !state->compactLayout_)
                          : (state->groupedInput_ || state->compactLayout_)) ||
            !state->literalInput_.empty() || state->context_.selectedLength() ||
            state->context_.cursor() != state->context_.size() ||
            state->context_.hasSelectedSyllable(0, state->context_.size()) ||
            state->context_.userInput() != input_) {
            return;
        }
        // A raw-code result consumes the entire composition without learning
        // a fabricated Chinese reading or leaving an undecoded suffix behind.
        const auto word = word_;
        engine_->commitCandidate(inputContext, word);
        engine_->doReset(inputContext);
        return;
    }
    auto segmentLength =
        state->context_.size() - state->context_.selectedLength();
    segmentLength = std::min(segmentLength, selectLength_);
    state->context_.selectCustom(segmentLength, word_);
    engine_->updateUI(inputContext);
}

SymbolCandidateWord::SymbolCandidateWord(PinyinEngine *engine,
                                         std::string symbol,
                                         std::string encodedPinyin,
                                         size_t selectLength, bool isFull,
                                         int pinyinCandidateIndex,
                                         const CandidateWord *source)
    : engine_(engine), symbol_(std::move(symbol)),
      candidateSegmentLength_(selectLength), isFull_(isFull),
      encodedPinyin_(std::move(encodedPinyin)),
      pinyinCandidateIndex_(pinyinCandidateIndex) {
    setText(Text(symbol_));
    setSourceCandidate(source);
}

std::string SymbolCandidateWord::customPhraseString() const {
    if (isFull_) {
        return symbol_;
    }
    return "";
}

void SymbolCandidateWord::select(InputContext *inputContext) const {
    selectSymbol(inputContext, symbol_);
}

void SymbolCandidateWord::setFoldedSymbols(std::vector<std::string> symbols) {
    foldedSymbols_ = std::move(symbols);
    // Hint that there is more behind this symbol.
    setComment(foldedSymbols_.empty() ? Text() : Text("…"));
    setSpaceBetweenComment(false);
}

std::unique_ptr<SymbolCandidateWord>
SymbolCandidateWord::cloneSymbol(std::string symbol) const {
    auto copy = std::make_unique<SymbolCandidateWord>(
        engine_, std::move(symbol), encodedPinyin_, candidateSegmentLength_,
        isFull_, pinyinCandidateIndex_, sourceCandidate());
    copy->setDeferredFromFirstPage(deferredFromFirstPage_);
    return copy;
}

void SymbolCandidateWord::setSourceComment(std::string_view source) {
    setComment(Text(std::format("({})", source)));
    setSpaceBetweenComment(false);
}

void SymbolCandidateWord::selectFoldedSymbol(InputContext *inputContext,
                                             size_t index) const {
    if (index < foldedSymbols_.size()) {
        selectSymbol(inputContext, foldedSymbols_[index]);
    }
}

void SymbolCandidateWord::selectSymbol(InputContext *inputContext,
                                       const std::string &symbol) const {
    auto *state = inputContext->propertyFor(&engine_->factory());
    auto segmentLength =
        state->context_.size() - state->context_.selectedLength();
    segmentLength = std::min(segmentLength, candidateSegmentLength_);
    state->context_.selectCustom(segmentLength, symbol, encodedPinyin_);
    engine_->updateUI(inputContext, true);
}

SpellCandidateWord::SpellCandidateWord(PinyinEngine *engine, std::string word,
                                       size_t inputLength, CandidateOrder order,
                                       size_t matchedLength)
    : PinyinAbstractCandidateWord(inputLength, order), engine_(engine),
      word_(std::move(word)), matchedLength_(matchedLength ? matchedLength : inputLength) {
    setText(Text(word_));
}

void SpellCandidateWord::select(InputContext *inputContext) const {
    auto *state = inputContext->propertyFor(&engine_->factory());
    auto &context = state->context_;
    if (!state->groupedInput_) {
        engine_->prepareShuangpinSelection(inputContext, selectLength_, word_);
    }
    context.selectCustom(selectLength_, word_);
    engine_->updateUI(inputContext);
}

PinyinCandidateWord::PinyinCandidateWord(PinyinEngine *engine,
                                         InputContext *inputContext, Text text,
                                         size_t selectLength, size_t idx,
                                         CandidateOrder order)
    : PinyinAbstractCandidateWord(selectLength, order), engine_(engine),
      inputContext_(inputContext), idx_(idx) {
    setText(std::move(text));
}

void PinyinCandidateWord::select(InputContext *inputContext) const {
    if (inputContext != inputContext_) {
        return;
    }
    auto *state = inputContext->propertyFor(&engine_->factory());
    auto &context = state->context_;
    if (idx_ >= context.candidatesToCursor().size()) {
        return;
    }
    const auto word = text().toString();
    const auto &sentence = context.candidatesToCursor()[idx_].sentence();
    const bool correction =
        utf8::length(word) == 1 &&
        std::ranges::any_of(sentence, [](const libime::LatticeNode *node) {
            return node->as<libime::PinyinLatticeNode>().isCorrection();
        });
    engine_->prepareShuangpinSelection(inputContext, selectLength_, word,
                                       correction);
    context.selectCandidatesToCursor(idx_);
    engine_->updateUI(inputContext);
}

std::string PinyinCandidateWord::customPhraseString() const {
    auto *state = inputContext_->propertyFor(&engine_->factory());
    auto &context = state->context_;
    if (idx_ >= context.candidatesToCursor().size()) {
        return "";
    }
    const auto candidatePyLength =
        context.candidatesToCursor()[idx_].sentence().back()->to()->index();
    const auto selectedLength = state->context_.selectedLength();
    const auto currentSearch = (state->context_.cursor() == selectedLength)
                                   ? state->context_.size()
                                   : state->context_.cursor();
    if (currentSearch == candidatePyLength + selectedLength) {
        return text().toString();
    }
    return "";
}

void PinyinCandidateWord::setPinyinInComment() {
    if (!engine_->shouldShowPinyinAnnotation(text().toString())) {
        return;
    }
    auto *state = inputContext_->propertyFor(&engine_->factory());
    auto &context = state->context_;
    if (idx_ >= context.candidatesToCursor().size()) {
        return;
    }
    const auto &result = context.candidatesToCursor()[idx_];
    auto fullPinyin = context.candidateFullPinyin(result);
    const auto annotation =
        engine_->candidatePinyinAnnotation(text().toString(), fullPinyin);
    if (!annotation.empty()) {
        setComment(Text(std::format("({})", annotation)));
    }
}

CustomCloudPinyinCandidateWord::CustomCloudPinyinCandidateWord(
    PinyinEngine *engine, const std::string &pinyin,
    const std::string &selectedSentence, InputContext *inputContext,
    CloudPinyinSelectedCallback callback, CandidateOrder order)
    : CloudPinyinCandidateWord(engine->cloudpinyin(), pinyin, selectedSentence,
                               *engine->config().keepCloudPinyinPlaceHolder,
                               inputContext, std::move(callback)),
      PinyinAbstractCandidateWord(pinyin.size(), order) {
    if (filled() || !*engine->config().cloudPinyinAnimation) {
        return;
    }
    setText(Text(std::string(ProgerssString[tick_])));
    // This should be high accuracy since it's per 120ms.
    timeEvent_ = engine->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + TickPeriod, 1000,
        [this, ref = this->watch()](EventSourceTime *, uint64_t time) {
            if (!ref.isValid()) {
                return true;
            }
            if (filled()) {
                timeEvent_.reset();
                return true;
            }
            tick_ = (time / TickPeriod) % ProgerssString.size();
            setText(Text(std::string(ProgerssString[tick_])));
            this->inputContext()->updateUserInterface(
                UserInterfaceComponent::InputPanel);
            timeEvent_->setTime(timeEvent_->time() + TickPeriod);
            timeEvent_->setOneShot();
            return true;
        });
}

void CustomCloudPinyinCandidateWord::select(InputContext *inputContext) const {
    if ((!filled() || word().empty()) && order() == 0) {
        auto candidateList = inputContext->inputPanel().candidateList();
        for (int i = 0; i < candidateList->size(); i++) {
            if (&candidateList->candidate(i) != this) {
                candidateList->candidate(i).select(inputContext);
                return;
            }
        }
    }
    CloudPinyinCandidateWord::select(inputContext);
}

enum {
    PINYIN_FORGET,
    PINYIN_CUSTOMPHRASE,
    PINYIN_DELETE_CUSTOMPHRASE,
    // First of one action per folded symbol.
    PINYIN_FOLDED_SYMBOL = 100,
};

// Marks the actions that stand for folded symbols. The Android UI lists them
// in a bubble of their own instead of the action menu.
constexpr std::string_view FoldedSymbolIcon = "folded-symbol";
constexpr std::string_view UnpinCandidateIcon = "unpin-candidate";

namespace {

const SymbolCandidateWord *
foldedSymbolCandidate(const CandidateWord &candidate) {
    const auto *symbol = dynamic_cast<const SymbolCandidateWord *>(&candidate);
    return symbol && !symbol->foldedSymbols().empty() ? symbol : nullptr;
}

} // namespace

PinyinActionableCandidateList::PinyinActionableCandidateList(
    PinyinEngine *engine, InputContext *inputContext)
    : engine_(engine), inputContext_(inputContext) {}

bool PinyinActionableCandidateList::canBeInsertedAsCustomPhrase(
    const CandidateWord &candidate) const {
    const auto *insertable =
        dynamic_cast<const InsertableAsCustomPhraseInterface *>(&candidate);
    if (!insertable || insertable->customPhraseString().empty()) {
        return false;
    }
    const auto *state = inputContext_->propertyFor(&engine_->factory());
    const auto &context = state->context_;
    return !state->groupedInput_ || isPinyinCandidate(candidate) ||
           !context.hasSelectedSyllable(context.selectedLength(),
                                        context.size());
}

bool PinyinActionableCandidateList::hasAction(
    const CandidateWord &candidate) const {
    return isPinyinCandidate(candidate) || isShuangpinCorrection(candidate) ||
           canBeInsertedAsCustomPhrase(candidate) ||
           foldedSymbolCandidate(candidate);
}

std::vector<CandidateAction> PinyinActionableCandidateList::candidateActions(
    const CandidateWord &candidate) const {
    std::vector<CandidateAction> result;
    if (const auto *symbol = foldedSymbolCandidate(candidate)) {
        // Choosing among the folded symbols is all this candidate offers.
        const auto &symbols = symbol->foldedSymbols();
        for (size_t i = 0; i < symbols.size(); i++) {
            CandidateAction action;
            action.setId(PINYIN_FOLDED_SYMBOL + static_cast<int>(i));
            action.setText(symbols[i]);
            action.setIcon(std::string(FoldedSymbolIcon));
            result.push_back(std::move(action));
        }
        return result;
    }
    if (isPinyinCandidate(candidate) || isShuangpinCorrection(candidate)) {
        CandidateAction action;
        action.setId(PINYIN_FORGET);
        action.setText(_("Forget candidate"));
        result.push_back(std::move(action));
    }
    // If it's not custom phrase, or order is not at the top.
    const auto *customPhrase =
        dynamic_cast<const PinyinAbstractCandidateWord *>(&candidate);
    if (canBeInsertedAsCustomPhrase(candidate) &&
        (!customPhrase || !customPhrase->isCustomPhrase() ||
         customPhrase->order() != 0)) {
        CandidateAction action;
        action.setId(PINYIN_CUSTOMPHRASE);
        action.setText(_("Pin to top as custom phrase"));
        action.setIcon("pin-candidate");
        result.push_back(std::move(action));
    }
    if (isCustomPhrase(candidate)) {
        CandidateAction action;
        action.setId(PINYIN_DELETE_CUSTOMPHRASE);
        action.setText(_("Delete from custom phrase"));
        // Candidate-menu removal is a pin toggle. The settings page still
        // owns actual custom phrase deletion and never comes through here.
        action.setIcon(std::string(UnpinCandidateIcon));
        result.push_back(std::move(action));
    }

    return result;
}

void PinyinActionableCandidateList::triggerAction(
    const CandidateWord &candidate, int id) {
    triggerAction(candidate, id, {});
}

void PinyinActionableCandidateList::triggerAction(
    const CandidateWord &candidate, int id,
    const CandidateActionContext &context) {
    switch (id) {
    case PINYIN_FORGET: {
        if (const auto *pinyinCandidate =
                dynamic_cast<const PinyinCandidateWord *>(&candidate)) {
            engine_->forgetCandidate(inputContext_,
                                     pinyinCandidate->candidateIndex());
        } else if (isShuangpinCorrection(candidate)) {
            engine_->forgetShuangpinSelection(inputContext_, candidate,
                                              context.isOnFirstPage);
        }
    } break;
    case PINYIN_CUSTOMPHRASE:
    case PINYIN_DELETE_CUSTOMPHRASE: {
        // A menu may outlive its composition, even at the same bulk index.
        const auto list = inputContext_->inputPanel().candidateList();
        if (list && list->toActionable() == this &&
            !foldedSymbolCandidate(candidate) &&
            canBeInsertedAsCustomPhrase(candidate) &&
            (id != PINYIN_DELETE_CUSTOMPHRASE || isCustomPhrase(candidate))) {
            engine_->updateCustomPhrase(inputContext_, candidate,
                                        id == PINYIN_DELETE_CUSTOMPHRASE);
        }
        break;
    }
    default:
        if (const auto *symbol = foldedSymbolCandidate(candidate);
            symbol && id >= PINYIN_FOLDED_SYMBOL) {
            symbol->selectFoldedSymbol(inputContext_,
                                       id - PINYIN_FOLDED_SYMBOL);
        }
        break;
    }
}

PinyinTabbedCandidateList::PinyinTabbedCandidateList(
    PinyinEngine *engine, InputContext *inputContext,
    CommonCandidateList *candidateList)
    : engine_(engine), inputContext_(inputContext),
      candidateList_(candidateList) {}

std::span<const CandidateAction> PinyinTabbedCandidateList::tabActions() {
    if (inStrokeFilterMode()) {
        return strokeActions_;
    }
    if (!actions_) {
        buildTabActions();
    }
    return *actions_;
}

std::vector<libime::PinyinSyllable>
PinyinTabbedCandidateList::shuangpinSyllables(size_t from, size_t &to) const {
    const auto &context = inputContext_->propertyFor(&engine_->factory())->context_;
    const auto input = std::string_view(context.userInput());
    to = from;
    while (to < input.size() && to < from + 2 && input[to] != '\'') {
        // A pending pair must not consume a previously confirmed tail.
        if (to > from && (context.syllableSelected(to, to + 1) ||
                          context.syllableSelected(to, to + 2))) {
            break;
        }
        ++to;
    }
    const auto flags = context.fuzzyFlags();
    auto matches = libime::PinyinEncoder::shuangpinToSyllablesWithFuzzyFlags(
        input.substr(from, to - from), *context.shuangpinProfile(),
        flags.unset(libime::PinyinFuzzyFlag::Correction));
    const auto hasSyllable = [](const auto &matches) {
        return std::ranges::any_of(matches, [](const auto &match) {
            return match.first != libime::PinyinInitial::Invalid &&
                   !match.second.empty();
        });
    };
    if (!hasSyllable(matches) &&
        flags.test(libime::PinyinFuzzyFlag::Correction)) {
        matches = libime::PinyinEncoder::shuangpinToSyllablesWithFuzzyFlags(
            input.substr(from, to - from), *context.shuangpinProfile(), flags);
    }
    if (to - from == 2 && !hasSyllable(matches)) {
        // Match the parser's single-key fallback for an invalid pair.
        to = from + 1;
        matches = libime::PinyinEncoder::shuangpinToSyllablesWithFuzzyFlags(
            input.substr(from, 1), *context.shuangpinProfile(), flags);
    }
    std::vector<libime::PinyinSyllable> choices;
    for (const auto &[initial, finals] : matches) {
        if (initial == libime::PinyinInitial::Invalid) {
            continue;
        }
        for (const auto &[final, fuzzy] : finals) {
            choices.emplace_back(initial, final);
        }
    }
    return choices;
}

std::vector<CandidateAction> PinyinTabbedCandidateList::preeditSyllableActions(
    const std::vector<libime::PinyinPreeditSyllable> &syllables) {
    preeditSyllableActions_.clear();
    if (inStrokeFilterMode() || syllables.empty()) {
        return {};
    }
    if (!actions_) {
        buildTabActions();
    }
    auto *state = inputContext_->propertyFor(&engine_->factory());
    auto &context = state->context_;
    std::vector<CandidateAction> actions;
    std::unordered_set<std::string> labels;
    const auto pending = context.nextSyllableOffset();
    auto input = std::string_view(context.userInput());
    auto tailEnd = input.size();
    // The right endpoint follows the unconfirmed input, even across
    // separators and multiple confirmations made in reverse order.
    while (tailEnd > pending &&
           (input[tailEnd - 1] == '\'' ||
            context.hasSelectedSyllable(tailEnd - 1, tailEnd))) {
        --tailEnd;
    }
    const auto isComplete = [](libime::PinyinFinal final) {
        return final != libime::PinyinFinal::Invalid &&
               !libime::PinyinEncoder::isFinalLetter(final);
    };
    const auto append = [&](size_t from, size_t to, const auto &choices) {
        if (from >= to || to > context.size() ||
            context.syllableSelected(from, to)) {
            return;
        }
        for (const auto &syllable : choices) {
            // A group can include both a bare initial and a complete vowel.
            if (to == tailEnd && !isComplete(syllable.final())) {
                continue;
            }
            const auto label =
                libime::PinyinEncoder::initialFinalToPinyinString(
                    syllable.initial(), syllable.final());
            if (label.empty()) {
                continue;
            }
            // Within a group, a shared label confirms its earliest range.
            if (!labels.insert(label).second) {
                continue;
            }
            const auto id = PREEDIT_SYLLABLE_ACTION_BASE +
                            static_cast<int>(preeditSyllableActions_.size());
            preeditSyllableActions_.push_back({from, to, syllable});
            CandidateAction action;
            action.setId(id);
            action.setText(label);
            actions.push_back(std::move(action));
        }
    };
    using Range = std::pair<size_t, size_t>;
    std::map<Range, std::vector<libime::PinyinSyllable>> groups;
    if (context.useShuangpin()) {
        // Use the same pair boundaries and correction fallback as the expanded
        // panel, even when the best sentence displays two abbreviated initials.
        for (auto from = pending; from < input.size();) {
            if (input[from] == '\'') {
                ++from;
                continue;
            }
            if (context.syllableSelected(from, from + 1)) {
                ++from;
                continue;
            }
            if (context.syllableSelected(from, from + 2)) {
                from += 2;
                continue;
            }
            size_t to;
            auto choices = shuangpinSyllables(from, to);
            groups.emplace(Range{from, to}, std::move(choices));
            from = to;
        }
    } else if (candidateList_) {
        PinyinCache cache;
        for (size_t i = 0; i < candidateList_->originSize(); ++i) {
            const auto *candidate = dynamic_cast<const PinyinCandidateWord *>(
                &candidateList_->originCandidate(i));
            if (!candidate || !candidate->isPinyinCandidate() ||
                candidate->candidateIndex() < 0 ||
                static_cast<size_t>(candidate->candidateIndex()) >=
                    context.candidatesToCursor().size()) {
                continue;
            }
            const auto &result =
                context.candidatesToCursor()[candidate->candidateIndex()];
            for (const auto *node : result.sentence()) {
                const auto encoded = std::string_view(
                    node->as<libime::PinyinLatticeNode>().encodedPinyin());
                const auto &path = node->path();
                size_t syllableIndex = 0;
                for (size_t j = 1; j < path.size(); ++j) {
                    auto from = context.selectedLength() + path[j - 1]->index();
                    auto to = context.selectedLength() + path[j]->index();
                    if (to > input.size()) {
                        continue;
                    }
                    while (from < to && input[from] == '\'') {
                        ++from;
                    }
                    while (to > from && input[to - 1] == '\'') {
                        --to;
                    }
                    if (from == to) {
                        continue;
                    }
                    if (syllableIndex * 2 + 2 <= encoded.size() &&
                        from >= pending) {
                        if (const auto syllable = bestMatchPinyin(
                                input.substr(from, to - from),
                                encoded.substr(syllableIndex * 2, 2), context,
                                cache)) {
                            groups[{from, to}].push_back(*syllable);
                        }
                    }
                    ++syllableIndex;
                }
            }
        }
        if (tailEnd > pending) {
            const auto tail = input.substr(pending, tailEnd - pending);
            const auto completeTail = [&]() {
                std::vector<libime::PinyinSyllable> choices;
                if (tail.find('\'') != std::string_view::npos) {
                    return choices;
                }
                const auto matches =
                    libime::PinyinEncoder::stringToSyllablesWithFuzzyFlags(
                        tail, context.ime()->correctionProfile().get(),
                        context.fuzzyFlags().unset(
                            libime::PinyinFuzzyFlag::Correction));
                for (const auto &[initial, finals] : matches) {
                    for (const auto &[final, fuzzy] : finals) {
                        if (isComplete(final)) {
                            choices.emplace_back(initial, final);
                        }
                    }
                }
                return choices;
            }();
            if (!completeTail.empty()) {
                // The whole pending tail is one complete pinyin syllable.
                // Candidate paths may also expose shorter dictionary splits
                // such as "chu + a" for "chua". Keep alternatives for the
                // parsed syllable range and suppress those inner suffixes.
                std::erase_if(groups, [pending, tailEnd](const auto &group) {
                    return group.first.second == tailEnd &&
                           group.first.first != pending;
                });
                // Preserve same-range corrections from the expanded panel
                // (e.g. ke -> le). append() already deduplicates the labels.
                auto &wholeTail = groups[{pending, tailEnd}];
                wholeTail.insert(wholeTail.end(), completeTail.begin(),
                                 completeTail.end());
            }
        }
    }
    std::optional<size_t> head;
    // Skip prefixes with no available actions and expose the first position
    // that can still be explicitly confirmed, including alternate boundaries.
    for (const auto &[range, choices] : groups) {
        if (head && range.first != *head) {
            break;
        }
        const auto before = actions.size();
        append(range.first, range.second, choices);
        if (actions.size() != before) {
            head = range.first;
        }
    }
    const auto headSize = actions.size();
    // Long Shuangpin compositions retain separate endpoints even when the
    // last two pending pairs share a label. Full pinyin shares alternatives
    // when only two positions remain, regardless of confirmation order.
    if (syllables.size() >= 3 &&
        (context.useShuangpin() ||
         std::ranges::count_if(syllables, [&](const auto &span) {
             return span.from >= pending && span.to <= tailEnd &&
                    !context.hasSelectedSyllable(span.from, span.to);
         }) >= 3)) {
        labels.clear();
    }
    for (const auto &[range, choices] : groups) {
        if (range.second == tailEnd && (!head || range.first != *head)) {
            append(range.first, range.second, choices);
        }
    }
    if (headSize && actions.size() > headSize) {
        CandidateAction separator;
        separator.setId(SEPARATOR_ACTION);
        separator.setSeparator(true);
        actions.insert(actions.begin() + headSize, std::move(separator));
    }
    return actions;
}

void PinyinTabbedCandidateList::buildTabActions() {
    if (actions_) {
        return;
    }
    std::vector<CandidateAction> actions;
    actionIdToCandidates_.clear();

    auto *state = inputContext_->propertyFor(&engine_->factory());
    auto &context = state->context_;
    auto selectedLen = context.selectedLength();
    std::string_view fullInput = context.userInput();

    std::map<std::tuple<std::string, std::optional<libime::PinyinSyllable>>,
             int, std::less<>>
        syllableToId;

    if (!candidateList_) {
        actions_ = std::move(actions);
        return;
    }

    PinyinCache cache;

    if (context.useShuangpin()) {
        syllableFrom_ = context.nextSyllableOffset();
        const auto choices = shuangpinSyllables(syllableFrom_, syllableTo_);
        std::unordered_set<std::string> labels;
        for (const auto &syllable : choices) {
            auto label = libime::PinyinEncoder::initialFinalToPinyinString(
                syllable.initial(), syllable.final());
            if (label.empty() || !labels.insert(label).second) {
                continue;
            }
            CandidateAction action;
            action.setId(actions.size());
            action.setText(std::move(label));
            actions.push_back(std::move(action));
            syllableActions_.push_back(syllable);
            actionIdToCandidates_.emplace_back();
        }
    } else {
        for (size_t i = 0; i < candidateList_->originSize(); i++) {
            const auto *candidate = &candidateList_->originCandidate(i);
            const auto *pinyinCandidate =
                dynamic_cast<const PinyinCandidateWord *>(candidate);
            if (!pinyinCandidate || !pinyinCandidate->isPinyinCandidate()) {
                continue;
            }
            if (static_cast<size_t>(pinyinCandidate->candidateIndex()) >=
                context.candidatesToCursor().size()) {
                continue;
            }
            const auto &result =
                context.candidatesToCursor()[pinyinCandidate->candidateIndex()];
            const auto &sentence = result.sentence();
            if (sentence.empty()) {
                continue;
            }
            const auto &path = sentence[0]->path();
            if (path.size() < 2) {
                continue;
            }
            std::string_view syllable;
            for (size_t i = 1; i < path.size(); i++) {
                auto start = selectedLen + path[i - 1]->index();
                auto n = path[i]->index() - path[i - 1]->index();
                auto segment = fullInput.substr(start, n);
                if (!segment.starts_with('\'')) {
                    syllable = segment;
                    break;
                }
            }
            if (syllable.empty()) {
                continue;
            }
            auto actualPinyin = bestMatchPinyin(
                syllable,
                std::string_view(sentence[0]
                                     ->as<libime::PinyinLatticeNode>()
                                     .encodedPinyin())
                    .substr(0, 2),
                context, cache);

            auto it = syllableToId.find(std::tuple{syllable, actualPinyin});
            if (it == syllableToId.end()) {
                it = syllableToId
                         .emplace(std::make_tuple(syllable, actualPinyin),
                                  actions.size())
                         .first;
                CandidateAction action;
                action.setId(actions.size());
                action.setText(
                    actualPinyin
                        ? libime::PinyinEncoder::initialFinalToPinyinString(
                              actualPinyin->initial(), actualPinyin->final())
                        : std::string(syllable));
                action.setCheckable(true);
                action.setChecked(checkedPinyinActionId_ == action.id());
                actions.push_back(std::move(action));
                actionIdToCandidates_.emplace_back();
            }
            actionIdToCandidates_[it->second].insert(
                pinyinCandidate->candidateIndex());
        }
    }

    CandidateAction separator;
    separator.setId(SEPARATOR_ACTION);
    separator.setSeparator(true);
    actions.push_back(separator);

    CandidateAction action;
    action.setId(SINGLE_ACTION);
    action.setText("单字");
    action.setCheckable(true);
    action.setChecked(checkedSingleAction_);
    actions.push_back(std::move(action));

    actions.push_back(std::move(separator));

    CandidateAction stroke;
    stroke.setId(STROKE_ACTION);
    stroke.setText("笔画");
    actions.push_back(std::move(stroke));

    actions_ = std::move(actions);

    strokeActions_.clear();
    strokeActions_.emplace_back();
    strokeActions_.back().setId(STROKE_SUB_ACTION_H);
    strokeActions_.back().setText("一");
    strokeActions_.emplace_back();
    strokeActions_.back().setId(STROKE_SUB_ACTION_S);
    strokeActions_.back().setText("丨");
    strokeActions_.emplace_back();
    strokeActions_.back().setId(STROKE_SUB_ACTION_P);
    strokeActions_.back().setText("ノ");
    strokeActions_.emplace_back();
    strokeActions_.back().setId(STROKE_SUB_ACTION_N);
    strokeActions_.back().setText("㇏");
    strokeActions_.emplace_back();
    strokeActions_.back().setId(STROKE_SUB_ACTION_Z);
    strokeActions_.back().setText("𠃍");
    strokeActions_.emplace_back();
    strokeActions_.back().setId(SEPARATOR_ACTION);
    strokeActions_.back().setSeparator(true);
    strokeActions_.emplace_back();
    strokeActions_.back().setId(STROKE_SUB_ACTION_RETURN);
    strokeActions_.back().setText("返回");
}

void PinyinTabbedCandidateList::triggerTabAction(int id) {

    auto currentCandidateList = inputContext_->inputPanel().candidateList();
    const auto *presentation = dynamic_cast<const PinyinCandidatePresentation *>(
        currentCandidateList.get());
    if (!currentCandidateList ||
        (currentCandidateList.get() != candidateList_ &&
         (!presentation || presentation->original().get() != candidateList_))) {
        return;
    }

    if (inStrokeFilterMode()) {
        triggerStrokeAction(id);
    } else {
        triggerMainAction(id);
    }
}

void PinyinTabbedCandidateList::triggerStrokeAction(int id) {
    assert(inStrokeFilterMode());

    switch (id) {
    case STROKE_SUB_ACTION_H:
    case STROKE_SUB_ACTION_S:
    case STROKE_SUB_ACTION_P:
    case STROKE_SUB_ACTION_N:
    case STROKE_SUB_ACTION_Z:
        pushStroke(STROKE_SUB_ACTION_H - id + '1');
        break;
    case STROKE_SUB_ACTION_RETURN:
        resetStrokeFilterMode();
        break;
    default:
        return;
    }
}

void PinyinTabbedCandidateList::pushStroke(char stroke) {
    strokeBuffer_.type(stroke);
    engine_->updateFilter(inputContext_);
}

bool PinyinTabbedCandidateList::popStroke() {
    if (strokeBuffer_.backspace()) {
        engine_->updateFilter(inputContext_);
        return true;
    }
    return false;
}

std::optional<int> PinyinTabbedCandidateList::idToActionIndex(int id) const {
    assert(actions_.has_value() && actions_->size() >= 2);
    if (id < 0) {
        if (id == SINGLE_ACTION) {
            return actionIdToCandidates_.size() + 1;
        }
    } else if (id >= 0 && id < static_cast<int>(actionIdToCandidates_.size())) {
        return id;
    }
    return std::nullopt;
}

void PinyinTabbedCandidateList::triggerMainAction(int id) {
    if (!actions_) {
        return;
    }
    auto *state = inputContext_->propertyFor(&engine_->factory());
    if (id >= PREEDIT_SYLLABLE_ACTION_BASE) {
        const auto index =
            static_cast<size_t>(id - PREEDIT_SYLLABLE_ACTION_BASE);
        if (index < preeditSyllableActions_.size()) {
            const auto action = preeditSyllableActions_[index];
            if (state->context_.selectSyllable(action.from, action.to,
                                               action.syllable)) {
                engine_->updateUI(inputContext_);
            }
        }
        return;
    }
    if (state->context_.useShuangpin() && id >= 0) {
        if (static_cast<size_t>(id) < syllableActions_.size() &&
            state->context_.selectSyllable(syllableFrom_, syllableTo_,
                                           syllableActions_[id])) {
            engine_->updateUI(inputContext_);
        }
        return;
    }
    std::optional<int> checkableActionIndex;
    // negative id is special action.
    if (id == STROKE_ACTION) {
        setStrokeFilterMode();
    } else if (checkableActionIndex = idToActionIndex(id);
               !checkableActionIndex) {
        return;
    }

    // If triggered action is checkable, update the action checked state
    // correspondingly.
    if (checkableActionIndex) {
        if (id == SINGLE_ACTION) {
            checkedSingleAction_ = !checkedSingleAction_;
            (*actions_)[*checkableActionIndex].setChecked(checkedSingleAction_);
        } else {
            if (checkedPinyinActionId_) {
                if (auto oldIndex = idToActionIndex(*checkedPinyinActionId_)) {
                    (*actions_)[*oldIndex].setChecked(false);
                }
            }

            if (checkedPinyinActionId_ == id) {
                // If the same action is triggered, uncheck it.
                checkedPinyinActionId_.reset();
            } else {
                checkedPinyinActionId_ = id;
                (*actions_)[*checkableActionIndex].setChecked(true);
            }
        }
    }
    engine_->updateFilter(inputContext_);
}

bool PinyinTabbedCandidateList::filterByCheckedAction(
    const CandidateWord &candidate) const {
    if (!checked()) {
        return true;
    }

    const auto *pinyinCandidate =
        dynamic_cast<const PinyinCandidateIndexInterface *>(&candidate);
    if (!pinyinCandidate) {
        return false;
    }

    if (checkedSingleAction_) {
        auto *state = inputContext_->propertyFor(&engine_->factory());
        auto &context = state->context_;
        if (!isSinglePinyin(context, pinyinCandidate->candidateIndex())) {
            return false;
        }
    }

    if (checkedPinyinActionId_) {
        const auto id = checkedPinyinActionId_.value();
        if (id < 0 || id >= static_cast<int>(actionIdToCandidates_.size())) {
            return false;
        }
        const auto &candidateSet = actionIdToCandidates_[id];
        if (!candidateSet.contains(pinyinCandidate->candidateIndex())) {
            return false;
        }
    }

    return true;
}

bool PinyinTabbedCandidateList::filterByStroke(
    const CandidateWord &candidate) const {
    if (!engine_->pinyinhelper()) {
        return true;
    }

    if (!inStrokeFilterMode() || strokeBuffer_.empty()) {
        return true;
    }

    // For stroke candidates, skip if we are doing stroke filter.
    if (dynamic_cast<const StrokeCandidateWord *>(&candidate)) {
        return false;
    }

    auto str = candidate.text().toStringForCommit();
    if (auto length = utf8::lengthValidated(str);
        length != utf8::INVALID_LENGTH && length >= 1) {
        auto charRange = utf8::MakeUTF8CharRange(str);
        for (auto iter = std::begin(charRange), end = std::end(charRange);
             iter != end; ++iter) {
            std::string chr(iter.charRange().first, iter.charRange().second);
            auto stroke = engine_->pinyinhelper()
                              ->call<IPinyinHelper::reverseLookupStroke>(chr);
            if (stroke.starts_with(strokeBuffer_.userInput())) {
                return true;
            }
        }
    }
    return false;
}

bool PinyinTabbedCandidateList::filter(const CandidateWord &candidate) const {
    return filterByCheckedAction(candidate) && filterByStroke(candidate);
}

void PinyinTabbedCandidateList::setStrokeFilterMode() {
    strokeBuffer_.clear();
    strokeFilterMode_ = true;
}

void PinyinTabbedCandidateList::resetStrokeFilterMode() {
    strokeBuffer_.clear();
    strokeFilterMode_ = false;
    engine_->updateFilter(inputContext_);
}

} // namespace fcitx
