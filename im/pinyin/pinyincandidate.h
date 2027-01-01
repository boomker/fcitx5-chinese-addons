/*
 * SPDX-FileCopyrightText: 2024-2024 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _PINYIN_PINYINCANDIDATE_H_
#define _PINYIN_PINYINCANDIDATE_H_

#include "../../modules/cloudpinyin/cloudpinyin_public.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <fcitx-utils/event.h>
#include <fcitx-utils/eventloopinterface.h>
#include <fcitx-utils/inputbuffer.h>
#include <fcitx/candidateaction.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/text.h>
#include <libime/core/lattice.h>
#include <libime/pinyin/pinyincontext.h>
#include <libime/pinyin/pinyinencoder.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fcitx {

class PinyinEngine;

class PinyinPredictCandidateWord : public CandidateWord {
public:
    PinyinPredictCandidateWord(PinyinEngine *engine, std::string word);

    void select(InputContext *inputContext) const override;

    PinyinEngine *engine_;
    std::string word_;
};

class PinyinPredictDictCandidateWord : public CandidateWord {
public:
    PinyinPredictDictCandidateWord(PinyinEngine *engine, std::string word);

    void select(InputContext *inputContext) const override;

    PinyinEngine *engine_;
    std::string word_;
};

class InsertableAsCustomPhraseInterface {
public:
    virtual ~InsertableAsCustomPhraseInterface();
    virtual std::string customPhraseString() const = 0;
};

class PinyinCandidateIndexInterface {
public:
    virtual ~PinyinCandidateIndexInterface();
    virtual int candidateIndex() const = 0;
};

using CandidateOrder = std::pair<size_t, size_t>;

class PinyinAbstractCandidateWord : virtual public CandidateWord {
public:
    explicit PinyinAbstractCandidateWord(size_t selectLength,
                                         CandidateOrder order);

    virtual ~PinyinAbstractCandidateWord();

    size_t order() const { return order_.first; };
    CandidateOrder sortOrder() const { return order_; };
    size_t selectLength() const { return selectLength_; }
    virtual bool isPinyinCandidate() const { return false; }
    virtual bool isCustomPhrase() const { return false; }
    // The original record survives evaluation and merging with a decoder word.
    virtual std::string_view pinRecord() const { return {}; }
    virtual bool isShuangpinCorrection() const { return false; }
    bool isPreferredFallback() const { return preferredFallback_; }
    void setPreferredFallback(bool preferred) { preferredFallback_ = preferred; }
    // The frontend already uses this flag to skip a candidate on the first
    // page while keeping its native index available for later pages.
    void deferFromFirstPage(bool defer = true) { setDeferredFallback(defer); }

    void setSortOrder(CandidateOrder order) { order_ = order; }

protected:
    const size_t selectLength_;
    CandidateOrder order_;

private:
    bool preferredFallback_ = false;
};

class StrokeCandidateWord : public PinyinAbstractCandidateWord {
public:
    StrokeCandidateWord(PinyinEngine *engine, std::string hz,
                        size_t selectLength,
                        CandidateOrder order);

    void select(InputContext *inputContext) const override;

private:
    PinyinEngine *engine_;
    std::string hz_;
};

class CustomPhraseCandidateWord : public PinyinAbstractCandidateWord,
                                  public InsertableAsCustomPhraseInterface {
public:
    CustomPhraseCandidateWord(PinyinEngine *engine, size_t selectLength,
                              CandidateOrder order, std::string value,
                              std::string pinRecord);

    void select(InputContext *inputContext) const override;

    std::string customPhraseString() const override {
        return pinRecord_.substr(1);
    }
    std::string_view pinRecord() const override { return pinRecord_; }

    bool isCustomPhrase() const override { return true; }

private:
    PinyinEngine *engine_;
    std::string pinRecord_;
};

class PinyinPunctuationCandidateWord : public CandidateWord {
public:
    PinyinPunctuationCandidateWord(const PinyinEngine *engine, std::string word,
                                   bool isHalf);

    void select(InputContext *inputContext) const override;

    const std::string &word() const { return word_; }

private:
    const PinyinEngine *engine_;
    std::string word_;
};

class ForgetCandidateWord : public CandidateWord {
public:
    ForgetCandidateWord(PinyinEngine *engine, Text text, size_t index);

    void select(InputContext *inputContext) const override;

private:
    PinyinEngine *engine_;
    size_t index_;
};

class LuaCandidateWord : public CandidateWord {
public:
    LuaCandidateWord(PinyinEngine *engine, size_t selectLength,
                     std::string word, std::string input = {},
                     bool groupedCode = false);

    void select(InputContext *inputContext) const override;
    bool isCodeTrigger() const { return !input_.empty(); }

private:
    PinyinEngine *engine_;
    size_t selectLength_ = 0;
    std::string word_;
    std::string input_;
    bool groupedCode_ = false;
};

class SymbolCandidateWord : public CandidateWord,
                            public InsertableAsCustomPhraseInterface,
                            public PinyinCandidateIndexInterface {
public:
    SymbolCandidateWord(PinyinEngine *engine, std::string symbol,
                        std::string encodedPinyin, size_t selectLength,
                        bool isFull, int pinyinCandidateIndex,
                        const CandidateWord *source = nullptr);

    void select(InputContext *inputContext) const override;

    std::string customPhraseString() const override;
    int candidateIndex() const override { return pinyinCandidateIndex_; }

    // The symbols that would follow this one as candidates of their own. They
    // are folded into this candidate and offered as its actions instead.
    const std::vector<std::string> &foldedSymbols() const {
        return foldedSymbols_;
    }
    void setFoldedSymbols(std::vector<std::string> symbols);
    bool isDeferredFromFirstPage() const { return deferredFromFirstPage_; }
    void setDeferredFromFirstPage(bool deferred) {
        deferredFromFirstPage_ = deferred;
        setDeferredFallback(deferred);
    }
    std::unique_ptr<SymbolCandidateWord> cloneSymbol(std::string symbol) const;
    // Identify the original text when this symbol is moved to a later page.
    void setSourceComment(std::string_view source);
    // Select foldedSymbols()[index] the way this candidate would be selected.
    void selectFoldedSymbol(InputContext *inputContext, size_t index) const;

private:
    void selectSymbol(InputContext *inputContext,
                      const std::string &symbol) const;

    PinyinEngine *engine_;
    std::string symbol_;
    std::vector<std::string> foldedSymbols_;
    bool deferredFromFirstPage_ = false;
    size_t candidateSegmentLength_ = 0;
    const bool isFull_ = false;
    std::string encodedPinyin_;
    int pinyinCandidateIndex_;
};

class SpellCandidateWord : public PinyinAbstractCandidateWord,
                           public InsertableAsCustomPhraseInterface {
public:
    SpellCandidateWord(PinyinEngine *engine, std::string word,
                       size_t inputLength, CandidateOrder order,
                       size_t matchedLength = 0);

    void select(InputContext *inputContext) const override;

    std::string customPhraseString() const override { return word_; }
    bool preferSymbol() const { return preferSymbol_; }
    void setPreferSymbol(bool value) { preferSymbol_ = value; }
    bool isRareEnglish() const { return rareEnglish_; }
    size_t matchedLength() const { return matchedLength_; }
    void setRareEnglish(bool rare) { rareEnglish_ = rare; }

private:
    PinyinEngine *engine_;
    std::string word_;
    bool rareEnglish_ = false;
    bool preferSymbol_ = false;
    size_t matchedLength_ = 0;
};

class PinyinCandidateWord : public PinyinAbstractCandidateWord,
                            public InsertableAsCustomPhraseInterface,
                            public PinyinCandidateIndexInterface {
public:
    PinyinCandidateWord(PinyinEngine *engine, InputContext *inputContext,
                        Text text, size_t selectLength, size_t idx,
                        CandidateOrder order);

    void select(InputContext *inputContext) const override;

    std::string customPhraseString() const override;
    int candidateIndex() const override { return idx_; }
    bool isPinyinCandidate() const override { return true; }

    bool isCustomPhrase() const override { return pinRecord_ != nullptr; }
    void setCustomPhrase(std::string_view record) {
        pinRecord_ = std::make_unique<std::string>(record);
    }
    std::string_view pinRecord() const override {
        return pinRecord_ ? std::string_view(*pinRecord_) : std::string_view{};
    }

    void setAbbreviationHint(bool abbreviation, bool best) {
        setAbbreviation(abbreviation, best);
    }
    bool isRareCompletion() const { return rareCompletion_; }
    void setRareCompletion(bool rare) { rareCompletion_ = rare; }

    void setPinyinInComment();

private:
    PinyinEngine *engine_;
    InputContext *inputContext_;
    size_t idx_;
    std::unique_ptr<std::string> pinRecord_;
    bool rareCompletion_ = false;
};

class CustomCloudPinyinCandidateWord
    : public CloudPinyinCandidateWord,
      public PinyinAbstractCandidateWord,
      public InsertableAsCustomPhraseInterface {
public:
    CustomCloudPinyinCandidateWord(PinyinEngine *engine,
                                   const std::string &pinyin,
                                   const std::string &selectedSentence,
                                   InputContext *inputContext,
                                   CloudPinyinSelectedCallback callback,
                                   CandidateOrder order);

    void select(InputContext *inputContext) const override;

    std::string customPhraseString() const override {
        return filled() ? word() : "";
    }

private:
    static constexpr std::array<std::string_view, 4> ProgerssString = {
        "◐",
        "◓",
        "◑",
        "◒",
    };
    int tick_ = (now(CLOCK_MONOTONIC) / TickPeriod) % ProgerssString.size();
    std::unique_ptr<EventSourceTime> timeEvent_;
    static constexpr uint64_t TickPeriod = 180000;
};

class PinyinActionableCandidateList : public ContextualActionableCandidateList {
public:
    PinyinActionableCandidateList(PinyinEngine *engine,
                                  InputContext *inputContext);

    bool hasAction(const CandidateWord &candidate) const override;

    std::vector<CandidateAction>
    candidateActions(const CandidateWord &candidate) const override;

    void triggerAction(const CandidateWord &candidate, int id) override;
    void triggerAction(const CandidateWord &candidate, int id,
                       const CandidateActionContext &context) override;

private:
    static bool isPinyinCandidate(const CandidateWord &candidate) {
        return dynamic_cast<const PinyinCandidateWord *>(&candidate);
    }
    static bool isShuangpinCorrection(const CandidateWord &candidate) {
        const auto *pinyin =
            dynamic_cast<const PinyinAbstractCandidateWord *>(&candidate);
        return pinyin && pinyin->isShuangpinCorrection();
    }

    bool canBeInsertedAsCustomPhrase(const CandidateWord &candidate) const;

    static bool isCustomPhrase(const CandidateWord &candidate) {
        if (const auto *pinyinCandidate =
                dynamic_cast<const PinyinAbstractCandidateWord *>(&candidate);
            pinyinCandidate && pinyinCandidate->isCustomPhrase()) {
            return true;
        }
        return false;
    }

    PinyinEngine *engine_;
    InputContext *inputContext_;
};

class PinyinTabbedCandidateList : public TabbedCandidateList {
public:
    PinyinTabbedCandidateList(PinyinEngine *engine, InputContext *inputContext,
                              CommonCandidateList *candidateList);

    std::span<const CandidateAction> tabActions() override;

    void triggerTabAction(int id) override;
    std::vector<CandidateAction> preeditSyllableActions(
        const std::vector<libime::PinyinPreeditSyllable> &syllables);
    bool inStrokeFilterMode() const { return strokeFilterMode_; }
    bool hasFilter() const { return checked() || !strokeBuffer_.empty(); }
    const std::string &strokeBuffer() const {
        return strokeBuffer_.userInput();
    }
    void setStrokeFilterMode();
    void resetStrokeFilterMode();
    void pushStroke(char stroke);
    // Return whether pop is successful.
    bool popStroke();

    bool checked() const {
        return checkedPinyinActionId_.has_value() || checkedSingleAction_;
    }

    // Owned by one composition. Tab changes reapply the combined filter;
    // a viewport-only refresh can reuse the already filtered original.
    uint64_t blockedVersion = 0;
    uint64_t conversionVersion = 0;
    bool hasBlockedWords = false;
    bool defaultBlocked = false;
    TrackableObjectReference<const CloudPinyinCandidateWord> pendingCloud;

    bool filter(const CandidateWord &candidate) const;

private:
    void triggerStrokeAction(int id);
    void triggerMainAction(int id);
    bool filterByCheckedAction(const CandidateWord &candidate) const;
    bool filterByStroke(const CandidateWord &candidate) const;

    std::optional<int> idToActionIndex(int id) const;

    void buildTabActions();
    std::vector<libime::PinyinSyllable> shuangpinSyllables(size_t from,
                                                       size_t &to) const;

    enum ActionId {
        SINGLE_ACTION = -1,
        STROKE_ACTION = -2,
        STROKE_SUB_ACTION_H = -3,
        STROKE_SUB_ACTION_S = -4,
        STROKE_SUB_ACTION_P = -5,
        STROKE_SUB_ACTION_N = -6,
        STROKE_SUB_ACTION_Z = -7,
        STROKE_SUB_ACTION_RETURN = -8,
        SEPARATOR_ACTION = -9,
    };

    PinyinEngine *engine_;
    InputContext *inputContext_;
    CommonCandidateList *candidateList_;

    // Lazily initialized actions, since it requires scan all actions.
    std::optional<std::vector<CandidateAction>> actions_;
    std::vector<CandidateAction> strokeActions_;
    std::optional<int> checkedPinyinActionId_ = std::nullopt;
    bool checkedSingleAction_ = false;
    bool strokeFilterMode_ = false;
    InputBuffer strokeBuffer_;
    std::vector<std::unordered_set<int>> actionIdToCandidates_;
    size_t syllableFrom_ = 0;
    size_t syllableTo_ = 0;
    std::vector<libime::PinyinSyllable> syllableActions_;
    struct PreeditSyllableAction {
        size_t from;
        size_t to;
        libime::PinyinSyllable syllable;
    };
    static constexpr int PREEDIT_SYLLABLE_ACTION_BASE = 0x10000;
    std::vector<PreeditSyllableAction> preeditSyllableActions_;
};

} // namespace fcitx

#endif // _PINYIN_PINYINCANDIDATE_H_
