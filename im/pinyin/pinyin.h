/*
 * SPDX-FileCopyrightText: 2017-2017 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _PINYIN_PINYIN_H_
#define _PINYIN_PINYIN_H_

#include "customphrase.h"
#include "englishprediction.h"
#include "shuangpincandidate.h"
#include "symboldictionary.h"
#include "workerthread.h"
#include "pinyinviewport_public.h"
#include <cstddef>
#include <cstdint>
#include <fcitx-config/configuration.h>
#include <fcitx-config/enum.h>
#include <fcitx-config/iniparser.h>
#include <fcitx-config/option.h>
#include <fcitx-config/rawconfig.h>
#include <fcitx-utils/event.h>
#include <fcitx-utils/eventloopinterface.h>
#include <fcitx-utils/handlertable.h>
#include <fcitx-utils/i18n.h>
#include <fcitx-utils/inputbuffer.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/keysym.h>
#include <fcitx-utils/misc.h>
#include <fcitx-utils/standardpaths.h>
#include <fcitx-utils/trackableobject.h>
#include <fcitx-utils/unixfd.h>
#include <fcitx/action.h>
#include <fcitx/addoninstance.h>
#include <fcitx/addonmanager.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/instance.h>
#include <fcitx/text.h>
#include <future>
#include <libime/core/historybigram.h>
#include <libime/pinyin/pinyincontext.h>
#include <libime/pinyin/pinyinime.h>
#include <libime/pinyin/pinyinprediction.h>
#include <list>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fcitx {

class PinyinLookup;

template <typename Base = NoAnnotation>
struct OptionalHideInDescriptionBase : public Base {
    void setHidden(bool hidden) { hidden_ = hidden; }

    bool skipDescription() { return hidden_; }
    using Base::dumpDescription;
    using Base::skipSave;

private:
    bool hidden_ = false;
};

using OptionalHideInDescription = OptionalHideInDescriptionBase<>;

class OptionalHiddenSubConfigOption : public SubConfigOption {
public:
    using SubConfigOption::SubConfigOption;

    void setHidden(bool hidden) { hidden_ = hidden; }

    bool skipDescription() const override { return hidden_; }

private:
    bool hidden_ = false;
};

enum class SwitchInputMethodBehavior { Clear, CommitPreedit, CommitDefault };

FCITX_CONFIG_ENUM_NAME_WITH_I18N(SwitchInputMethodBehavior, N_("Clear"),
                                 N_("Commit current preedit"),
                                 N_("Commit default selection"))

enum class ShuangpinProfileEnum {
    Xiaohe,
    MS,
    Ziguang,
    GB,
    Ziranma,
    ABC,
    Zhongwenzhixing,
    PinyinJiajia,
    Custom
};

FCITX_CONFIG_ENUM_NAME_WITH_I18N(ShuangpinProfileEnum, N_("Xiaohe"), N_("MS"),
                                 N_("Ziguang"), N_("GB Standard"),
                                 N_("Ziranma"), N_("ABC"),
                                 N_("Zhongwenzhixing"), N_("PinyinJiajia"),
                                 N_("Custom"))

enum class PreeditMode { No, ComposingPinyin, CommitPreview };

FCITX_CONFIG_ENUM_NAME_WITH_I18N(PreeditMode, N_("Do not show"),
                                 N_("Composing pinyin"), N_("Commit preview"))

enum class PinyinAnnotation { None, Rare, Auto, Always };

// Keep the stored names compatible with existing configurations.
FCITX_CONFIG_ENUM_NAME(PinyinAnnotation, "Do not show", "Only rare characters",
                         "Automatic", "Always show")

struct PinyinAnnotationI18NAnnotation : public NoAnnotation {
    void dumpDescription(RawConfig &config) const {
        static constexpr const char *labels[] = {
            N_("Do not show"), N_("Only rare characters"),
            N_("Only polyphonic characters"), N_("All single characters")};
        for (size_t i = 0; i < std::size(labels); ++i) {
            config.setValueByPath("EnumI18n/" + std::to_string(i), _(labels[i]));
        }
    }
};

enum class PinyinAnnotationPlacement { Top, Right };

FCITX_CONFIG_ENUM_NAME_WITH_I18N(PinyinAnnotationPlacement, N_("Top"),
                                 N_("Right"))

enum class BackspaceBehaviorOnPrediction {
    OnlyClearCandidates,
    ClearCandidatesAndBackspace,
    BackspaceWhenNotUsingOnScreenKeyboard
};

FCITX_CONFIG_ENUM_NAME_WITH_I18N(
    BackspaceBehaviorOnPrediction, N_("Only Clear candidates"),
    N_("Clear candidates & backspace"),
    N_("Backspace when not using on-screen keyboard"))

enum class CorrectionLayout {
    None,
    Qwerty,
};

FCITX_CONFIG_ENUM_NAME_WITH_I18N(CorrectionLayout, N_("None"), N_("QWERTY"))

FCITX_CONFIGURATION(
    FuzzyConfig, Option<bool> ue{this, "VE_UE", _("ue -> ve"), true};
    Option<bool> commonTypo{this, "NG_GN", _("Common Typo"), true};
    Option<bool> lowerCaseMatchLetter{this, "LowerCaseMatchLetter",
                                      _("Match Letter in lower case"), true};
    Option<bool> inner{this, "Inner", _("Inner Segment (xian -> xi'an)"), true};
    Option<bool> innerShort{this, "InnerShort",
                            _("Inner Segment for Short Pinyin (qie -> qi'e)"),
                            true};
    Option<bool> partialFinal{this, "PartialFinal",
                              _("Match partial finals (e -> en, eng, ei)"),
                              false};
    Option<bool> v{this, "V_U", _("u <-> v"), true};
    Option<bool> an{this, "AN_ANG", _("an <-> ang"), false};
    Option<bool> en{this, "EN_ENG", _("en <-> eng"), false};
    Option<bool> ian{this, "IAN_IANG", _("ian <-> iang"), false};
    Option<bool> in{this, "IN_ING", _("in <-> ing"), false};
    Option<bool> ou{this, "U_OU", _("u <-> ou"), false};
    Option<bool> uan{this, "UAN_UANG", _("uan <-> uang"), false};
    Option<bool> c{this, "C_CH", _("c <-> ch"), false};
    Option<bool> f{this, "F_H", _("f <-> h"), false};
    Option<bool> l{this, "L_N", _("l <-> n"), false};
    Option<bool> r{this, "L_R", _("l <-> r"), false};
    Option<bool> s{this, "S_SH", _("s <-> sh"), false};
    Option<bool> z{this, "Z_ZH", _("z <-> zh"), false};
    OptionWithAnnotation<CorrectionLayout, CorrectionLayoutI18NAnnotation>
        correction{this, "Correction", _("Correction Layout"),
                   (isAndroid() || isIOS()) ? CorrectionLayout::Qwerty
                                            : CorrectionLayout::None};)

FCITX_CONFIGURATION(
    PinyinEngineConfig,
    HiddenOption<bool> compactTypoDefaultApplied{
        this, "CompactTypoDefaultApplied", "", false};
    HiddenOption<bool> abbreviationConfigMigrated{
        this, "AbbreviationConfigMigrated", "", false};
    OptionWithAnnotation<
        ShuangpinProfileEnum,
        OptionalHideInDescriptionBase<ShuangpinProfileEnumI18NAnnotation>>
        shuangpinProfile{this, "ShuangpinProfile", _("Shuangpin Profile"),
                         ShuangpinProfileEnum::Ziranma};
    OptionWithAnnotation<bool, OptionalHideInDescription> showShuangpinMode{
        this, "ShowShuangpinMode", _("Show current shuangpin mode"), false};
    ConditionalHidden<isIOS(), Option<int, IntConstrain>> pageSize{
        this, "PageSize", _("Candidates Per Page"), 7, IntConstrain(3, 10)};
    Option<bool> spellEnabled{this, "SpellEnabled",
                              _("Show English Candidates"), true};
    Option<bool> englishWildcardEnabled{
        this, "EnglishWildcardEnabled", _("Enable English wildcard matching"),
        true};
    Option<bool> symbolsEnabled{this, "SymbolsEnabled",
                                _("Show symbol candidates"), true};
    Option<bool> foldSymbolCandidates{this, "FoldSymbolCandidates",
                                      _("Fold emoji"), false};
    Option<int, IntConstrain, DefaultMarshaller<int>, OptionalHideInDescription>
        firstPageSymbolQuota{this, "FirstPageSymbolQuota",
                             _("First-page emoji and symbol maximum"), -1,
                             IntConstrain(-1, 99)};
    Option<int, IntConstrain, DefaultMarshaller<int>, OptionalHideInDescription>
        firstPageMixedEnglishQuota{this, "FirstPageMixedEnglishQuota",
                                   _("First-page mixed-Pinyin English maximum"), -1,
                                   IntConstrain(-1, 99)};
    Option<int, IntConstrain, DefaultMarshaller<int>, OptionalHideInDescription>
        firstPageAbbreviationQuota{this, "FirstPageAbbreviationQuota",
                                   _("First-page Shuangpin abbreviation maximum"), -1,
                                   IntConstrain(-1, 99)};
    Option<int, IntConstrain, DefaultMarshaller<int>, OptionalHideInDescription>
        firstPageCorrectionQuota{this, "FirstPageCorrectionQuota",
                                 _("First-page Shuangpin correction maximum"), -1,
                                 IntConstrain(-1, 99)};
    Option<int, IntConstrain, DefaultMarshaller<int>, OptionalHideInDescription>
        firstPageTwoKeyWordQuota{this, "FirstPageTwoKeyWordQuota",
                                 _("First-page two-key Shuangpin word maximum"), -1,
                                 IntConstrain(-1, 99)};
    Option<bool> chaiziEnabled{this, "ChaiziEnabled",
                               _("Show Chaizi candidates"), true};
    Option<bool> extBEnabled{
        this, "ExtBEnabled",
        _("Enable more Characters after Unicode CJK Extension B"),
        !(isAndroid() || isIOS())};
    Option<bool> strokeCandidateEnabled{
        this, "StrokeCandidateEnabled",
        _("Show stroke candidates when typing with h(一), s(丨), p(丿), n(㇏), "
          "z(𠃍)"),
        true};
    OptionWithAnnotation<bool, OptionalHideInDescription> cloudPinyinEnabled{
        this, "CloudPinyinEnabled", _("Enable Cloud Pinyin"), false};
    OptionalHiddenSubConfigOption cloudpinyin{
        this, "CloudPinyin", _("Configure Cloud Pinyin"),
        "fcitx://config/addon/cloudpinyin"};
    Option<int, IntConstrain, DefaultMarshaller<int>, OptionalHideInDescription>
        cloudPinyinIndex{this, "CloudPinyinIndex",
                         _("Cloud Pinyin Candidate Order"), 2,
                         IntConstrain(1, 10)};
    OptionWithAnnotation<bool, OptionalHideInDescription> cloudPinyinAnimation{
        this, "CloudPinyinAnimation",
        _("Show animation when Cloud Pinyin is loading"), true};
    OptionWithAnnotation<bool, OptionalHideInDescription>
        keepCloudPinyinPlaceHolder{this, "KeepCloudPinyinPlaceHolder",
                                   _("Always show Cloud Pinyin place holder"),
                                   false};
    OptionWithAnnotation<PreeditMode, PreeditModeI18NAnnotation> preeditMode{
        this, "PreeditMode", _("Preedit Mode"),
        isAndroid() ? PreeditMode::No : PreeditMode::ComposingPinyin};
    OptionWithAnnotation<PinyinAnnotation, PinyinAnnotationI18NAnnotation>
        pinyinAnnotation{this, "PinyinAnnotation",
                         _("Pinyin Annotation Target"), PinyinAnnotation::Rare};
    OptionWithAnnotation<PinyinAnnotationPlacement,
                         PinyinAnnotationPlacementI18NAnnotation>
        pinyinAnnotationPlacement{this, "PinyinAnnotationPlacement",
                                  _("Pinyin Annotation Placement"),
                                  PinyinAnnotationPlacement::Right};
    Option<bool> preeditCursorPositionAtBeginning{
        this, "PreeditCursorPositionAtBeginning",
        _("Fix embedded preedit cursor at the beginning of the preedit"),
        !isAndroid() && !isApple() && !isEmscripten()};
    Option<bool> showActualPinyinInPreedit{
        this, "PinyinInPreedit", _("Show complete pinyin in preedit"), false};
    Option<bool> predictionEnabled{this, "Prediction", _("Enable Prediction"),
                                   isAndroid() || isIOS()};
    OptionWithAnnotation<bool, ToolTipAnnotation> keepCurrentContext{
        this,
        "KeepCurrentContext",
        _("Keep the current typed text for next input prediction"),
        true,
        {},
        {},
        {_("Keep the current typed text for future prediction.")}};
    Option<int, IntConstrain> predictionSize{this, "PredictionSize",
                                             _("Number of Predictions"), 49,
                                             IntConstrain(3, 100)};
    OptionWithAnnotation<BackspaceBehaviorOnPrediction,
                         BackspaceBehaviorOnPredictionI18NAnnotation>
        backspaceBehaviorOnPrediction{
            this, "BackspaceBehaviorOnPrediction",
            _("Backspace behavior on prediction"),
            BackspaceBehaviorOnPrediction::OnlyClearCandidates};
    OptionWithAnnotation<SwitchInputMethodBehavior,
                         SwitchInputMethodBehaviorI18NAnnotation>
        switchInputMethodBehavior{this, "SwitchInputMethodBehavior",
                                  _("Action when switching input method"),
                                  SwitchInputMethodBehavior::CommitPreedit};
    Option<bool> learning{this, "Learning", _("Learning"), true};
    KeyListOption forgetWord{this,
                             "ForgetWord",
                             _("Forget word"),
                             {Key("Control+7")},
                             KeyListConstrain()};
    KeyListOption prevPage{
        this,
        "PrevPage",
        _("Previous Page"),
        {Key(FcitxKey_minus), Key(FcitxKey_Up), Key(FcitxKey_KP_Up),
         Key(FcitxKey_Page_Up)},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess})};
    KeyListOption nextPage{
        this,
        "NextPage",
        _("Next Page"),
        {Key(FcitxKey_equal), Key(FcitxKey_Down), Key(FcitxKey_KP_Down),
         Key(FcitxKey_Page_Down)},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess})};
    KeyListOption prevCandidate{
        this,
        "PrevCandidate",
        _("Previous Candidate"),
        {Key("Shift+Tab")},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess})};
    KeyListOption nextCandidate{
        this,
        "NextCandidate",
        _("Next Candidate"),
        {Key("Tab")},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess})};
    KeyListOption currentCandidate{
        this,
        "CurrentCandidate",
        _("Select Current Candidate"),
        {Key(FcitxKey_space), Key(FcitxKey_KP_Space)},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess})};
    KeyListOption commitRawInput{
        this,
        "CommitRawInput",
        _("Commit Raw Input"),
        {Key("Return"), Key("KP_Enter"), Key("Control+Return"),
         Key("Control+KP_Enter"), Key("Shift+Return"), Key("Shift+KP_Enter"),
         Key("Control+Shift+Return"), Key("Control+Shift+KP_Enter")},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess})};
    KeyListOption secondCandidate{
        this,
        "SecondCandidate",
        _("Select Second Candidate"),
        {},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess,
                          KeyConstrainFlag::AllowModifierOnly})};
    KeyListOption thirdCandidate{
        this,
        "ThirdCandidate",
        _("Select Third Candidate"),
        {},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess,
                          KeyConstrainFlag::AllowModifierOnly})};
    Option<bool> useKeypadAsSelectionKey{
        this, "UseKeypadAsSelection", _("Use Keypad as Selection key"), false};
    KeyListOptionWithAnnotation<ToolTipAnnotation> selectCharFromPhrase{
        this,
        "ChooseCharFromPhrase",
        _("Choose Character from Phrase"),
        {Key("[")},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess}),
        {},
        {_("N-th key in the option will select the N-th character in the "
           "current candidate.")}};
    Option<Key, KeyConstrain> selectLastCharFromPhrase{
        this, "ChooseLastCharFromPhrase",
        _("Choose Last Character from Phrase"), Key("]"),
        KeyConstrain{KeyConstrainFlag::AllowModifierLess}};
    Option<bool> useBackSpaceToUnselect{
        this, "BackSpaceToUnselect", _("Use BackSpace to cancel the selection"),
        true};
    KeyListOption selectByStroke{
        this,
        "FilterByStroke",
        _("Filter by stroke"),
        {Key("grave")},
        KeyListConstrain({KeyConstrainFlag::AllowModifierLess})};
    Option<int, IntConstrain> nbest{this, "Number of sentence",
                                    _("Number of Full-Sentence Candidates"), 2,
                                    IntConstrain(1, 3)};
    Option<int, IntConstrain, DefaultMarshaller<int>, ToolTipAnnotation>
        wordCandidateLimit{this,
                           "WordCandidateLimit",
                           _("Number of Phrase Candidates"),
                           15,
                           IntConstrain(0),
                           {},
                           {_("Set to 0 will show all candidates.")}};
    Option<int, IntConstrain, DefaultMarshaller<int>, ToolTipAnnotation>
        longWordLimit{this,
                      "LongWordLengthLimit",
                      _("Long Word Completion Start Length (0 to disable)"),
                      3,
                      IntConstrain(0, 10),
                      {},
                      {_("Prefix completion candidates start at the Nth "
                         "syllable (N is the "
                         "configured value; values below 3 use 3).")}};
    Option<int, IntConstrain, DefaultMarshaller<int>, ToolTipAnnotation>
        longWordCandidateLimit{
            this,
            "LongWordCandidateLimit",
            _("Maximum Number of Chinese Completion Candidates"),
            7,
            IntConstrain(0),
            {},
            {_("Set to 0 to disable Chinese prefix completion candidates.")}};
    Option<int, IntConstrain, DefaultMarshaller<int>, ToolTipAnnotation>
        englishLongWordCandidateLimit{
            this,
            "EnglishLongWordCandidateLimit",
            _("Maximum Number of English Completion Candidates"),
            3,
            IntConstrain(0),
            {},
            {_("Set to 0 to disable automatic English completions.")}};
    Option<int, IntConstrain, DefaultMarshaller<int>, OptionalHideInDescription>
        partialSpLength{this, "PartialSpLength",
                        _("Minimum length for abbreviated pinyin"), 2,
                        IntConstrain(0, 4)};
    OptionWithAnnotation<bool, OptionalHideInDescription> shuangpinInitialFuzzy{
        this, "ShuangpinInitialFuzzy", _("Fuzzy abbreviations"), false};
    ExternalOption dictmanager{this, "DictManager", _("Manage Dictionaries"),
                               "fcitx://config/addon/pinyin/dictmanager"};
    ExternalOption customphrase{this, "CustomPhrase", _("Manage Custom Phrase"),
                                "fcitx://config/addon/pinyin/customphrase"};
    SubConfigOption punctuationMap{
        this, "Punctuation", _("Punctuation"),
        "fcitx://config/addon/punctuation/punctuationmap/zh_CN"};
    SubConfigOption chttrans{
        this, "Chttrans",
        _("Configure Simplified/Traditional Chinese Conversion"),
        "fcitx://config/addon/chttrans"};
    Option<Key, KeyConstrain> quickphraseKey{
        this,
        "QuickPhraseKey",
        _("Key to trigger quickphrase"),
        Key{FcitxKey_semicolon},
        {KeyConstrainFlag::AllowModifierLess}};
    Option<bool> useVAsQuickphrase{this, "VAsQuickphrase",
                                   _("Use V to trigger quickphrase"), false};
    ExternalOption quickphrase{this, "QuickPhrase", _("Quick Phrase"),
                               "fcitx://config/addon/quickphrase/editor"};
    Option<std::vector<std::string>, ListConstrain<RegexConstrain>,
           DefaultMarshaller<std::vector<std::string>>, ToolTipAnnotation>
        quickphraseTriggerRegex{
            {.parent = this,
             .path = "QuickPhraseTriggerRegex",
             .description = _("Regular expression to trigger quick phrase"),
             .defaultValue = {".(/|@)$", "^(www|bbs|forum|mail)\\.",
                              "^(http|https|ftp|telnet|mailto):"},
             .annotation = {_("Enter quickphrase mode when current input "
                              "matches any regular "
                              "expression from the list.")}}};
    Option<FuzzyConfig> fuzzyConfig{this, "Fuzzy", _("Fuzzy Pinyin")};
    HiddenOption<bool> firstRun{this, "FirstRun", "FirstRun", true};)

struct EventSourceTime;
class CandidateList;
class CandidateWord;
class PinyinEngine;

enum class PinyinMode { Normal, ForgetCandidate, Punctuation };

class PinyinState : public InputContextProperty {
public:
    PinyinState(PinyinEngine *engine);

    libime::PinyinContext context_;
    // The ordinary IME profile stays shared; compact input overrides only
    // this input context. Retain the projection until its source or groups
    // change.
    std::vector<std::string> groupedKeys_;
    // Complete layout notifications do not disturb temporary addon modes.
    // Apply this partition when ordinary mode/group events reach the engine.
    std::vector<std::string> configuredGroupedKeys_;
    // The last entry is the open group; a trailing empty entry marks its end.
    std::optional<std::vector<std::string>> pendingGroupedKeys_;
    std::shared_ptr<const libime::ShuangpinProfile> groupedSourceProfile_;
    std::shared_ptr<const libime::ShuangpinProfile> groupedProfile_;
    std::string groupedPinPrefix_;
    std::shared_ptr<const libime::ShuangpinProfile> pinProfile_;
    std::string pinPrefix_;
    // Exact source spellings, keyed by encoded syllable + grouped input.
    std::unordered_map<std::string, std::string> groupedPreeditCodes_;
    bool groupedInput_ = false;
    // The selected onscreen layout remains compact while a physical keyboard
    // temporarily switches the input routing back to ordinary shuangpin.
    bool compactLayout_ = false;
    // Popup letters preserve composing text, including an already selected
    // Hanzi prefix. Capitalized English adds spelling candidates.
    InputBuffer literalInput_;
    bool englishInput_ = false;
    // Preserve exact swipe aliases and group representatives for pin lookup
    // when a popup or wildcard moves compact input to the literal buffer.
    std::optional<std::string> englishGroupedCode_;
    // Preserved composing text before an English suffix started by a popup.
    std::string englishInputPrefix_;
    // The last selected standalone English word can seed a learned phrase
    // when the next Chinese candidate is committed.
    std::string lastEnglishCommit_;
    // One allowed-letter set for each English composing position. Singleton
    // sets are exact keys; compact taps retain every letter in their group.
    std::vector<std::string> englishGroups_;
    // Offsets entered via popup or other actions excluded from phrase matching.
    // Ordinary taps need no per-keystroke allocation.
    std::vector<size_t> nonTapPositions_;
    bool lastIsPunc_ = false;

    struct ShuangpinSelection {
        std::string scope;
        std::string input;
        std::string prefix;
        std::string word;
        size_t selectedLength;
        bool correction;
    };
    std::optional<ShuangpinSelection> pendingShuangpinSelection_;
    // Eligibility from the current candidate build; selection never decodes
    // again.
    std::string shuangpinCorrectionScope_;

    PinyinMode mode_ = PinyinMode::Normal;

    // Forget candidate
    std::shared_ptr<CandidateList> forgetCandidateList_;

    std::unique_ptr<EventSourceTime> cancelLastEvent_;

    std::optional<std::vector<libime::HistoryBigram::WordWithCode>>
        predictWords_;

    int keyReleased_ = -1;
    // Runtime viewport capacity, never written to the input-method config.
    int candidateViewportPageSize_ = 0;
    // A decoded choice can contain several lattice words. Keep its boundary
    // separate from the decoder's word history, which must remain original.
    struct Selection {
        size_t inputEnd;
        size_t textEnd;
        bool symbol;
    };
    std::vector<Selection> selections_;
    std::string scheme_;
    bool previewRawTail_ = false;
    // Cache only single-character conversion decisions, never input phrases.
    uint64_t blockCacheVersion_ = 0;
    uint64_t blockCacheConversion_ = 0;
    std::string blockCacheScheme_;
    // One byte per BMP code point. Supplementary characters share a
    // direct-mapped cache with the full code point as a collision tag.
    std::vector<uint8_t> convertedBlocks_;
    std::vector<uint32_t> supplementaryBlocks_;
    int keyReleasedIndex_ = -2;
    uint64_t lastKeyPressedTime_ = 0;
};

class PinyinEngine final : public InputMethodEngineV3,
                           public TrackableObject<PinyinEngine> {
public:
    PinyinEngine(Instance *instance);
    ~PinyinEngine() override;
    Instance *instance() { return instance_; }
    void activate(const InputMethodEntry &entry,
                  InputContextEvent &event) override;
    void deactivate(const InputMethodEntry &entry,
                    InputContextEvent &event) override;
    void keyEvent(const InputMethodEntry &entry, KeyEvent &keyEvent) override;
    void reloadConfig() override;
    void reset(const InputMethodEntry &entry,
               InputContextEvent &event) override;
    void doReset(InputContext *inputContext) const;
    void selectEnglishCandidate(InputContext *inputContext,
                                const std::string &text, std::string word);
    void save() override;
    auto &factory() { return factory_; }
    std::string subMode(const InputMethodEntry &entry,
                        InputContext &inputContext) override;
    void invokeActionImpl(const InputMethodEntry &entry,
                          InvokeActionEvent &event) override;

    const Configuration *getConfig() const override;
    const Configuration *
    getConfigForInputMethod(const InputMethodEntry &entry) const override;

    void setConfig(const RawConfig &config) override;

    void setConfigForInputMethod(const InputMethodEntry &entry,
                                 const RawConfig &config) override;

    void setSubConfig(const std::string &path,
                      const fcitx::RawConfig &config) override;

    libime::PinyinIME *ime() { return ime_.get(); }
    const auto &config() const { return config_; }
    bool shouldShowPinyinAnnotation(std::string_view candidate) const;
    std::string candidatePinyinAnnotation(std::string_view candidate,
                                         std::string_view fullPinyin = {});
    bool candidatePinyinAnnotationOnTop(const CandidateWord *candidate) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidatePinyinAnnotationOnTop);
    bool candidateIsPreferredFallback(const CandidateWord *candidate) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateIsPreferredFallback);
    bool candidateIsShuangpinCorrection(const CandidateWord *candidate) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateIsShuangpinCorrection);
    bool candidateIsLua(const CandidateWord *candidate) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateIsLua);

    void initPredict(InputContext *inputContext);
    void updatePredict(InputContext *inputContext);

    void updateUI(InputContext *inputContext, bool selectedSymbol = false);
    void commitCandidate(InputContext *ic, const std::string &text,
                         bool prediction = false, bool rawTail = false) const;
    std::optional<std::string> replacementPreview(InputContext *ic) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, replacementPreview);
    std::vector<CandidateAction>
    preeditSyllableActions(InputContext *inputContext) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, preeditSyllableActions);
    std::string compactKeyGroup(InputContext *ic, uint32_t sym) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, compactKeyGroup);
    bool filterAndroidCandidates(
        InputContext *inputContext,
        const std::function<bool(const CandidateWord &)> &visible) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, filterAndroidCandidates);
    int refreshAndroidCandidateFilter(InputContext *inputContext) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, refreshAndroidCandidateFilter);
    void refreshCandidatePreedit(InputContext *inputContext) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, refreshCandidatePreedit);
    void updateFilter(InputContext *inputContext);
    bool candidateViewportPolicyEnabled(InputContext *inputContext) const;
    std::optional<std::span<const int>> candidateViewportState(
        InputContext *inputContext, uint64_t &generation, bool &fold) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateViewportState);
    std::vector<int> candidateViewportOrder(InputContext *inputContext, bool &fold) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateViewportOrder);
    std::span<const int> candidateFollowingIndices(InputContext *inputContext) const;
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateFollowingIndices);
    uint64_t candidateViewportGeneration(InputContext *inputContext) const;
    bool setCandidateViewport(
        InputContext *inputContext, int firstPageSize,
        const std::vector<const CandidateWord *> &firstPageCandidates,
        const CandidateWord *firstSymbolSource, bool automaticSymbols);
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateViewportPolicyEnabled);
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, candidateViewportGeneration);
    FCITX_ADDON_EXPORT_FUNCTION(PinyinEngine, setCandidateViewport);
    void prepareShuangpinSelection(InputContext *inputContext,
                                   size_t selectLength, std::string word,
                                   bool correction = false);
    void
    forgetShuangpinSelection(InputContext *inputContext,
                             const CandidateWord &candidate,
                             std::optional<bool> isOnFirstPage = std::nullopt);

    void resetForgetCandidate(InputContext *inputContext) const;
    void forgetCandidate(InputContext *inputContext, size_t index);
    void updateCustomPhrase(InputContext *inputContext,
                            const CandidateWord &candidate, bool remove);

    FCITX_ADDON_DEPENDENCY_LOADER(cloudpinyin, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(pinyinhelper, instance_->addonManager());

    const auto &selectionKeys() const { return selectionKeys_; }

private:
    bool isRareReading(const std::string &encoded, std::string_view word) const;
    bool shouldLearn(const InputContext *inputContext) const;
    // Loaded when first asked for.
    const EnglishPredictor &englishPredictor();

    void cloudPinyinSelected(InputContext *inputContext,
                             const std::string &selected,
                             const std::string &word,
                             const std::string &fullPinyin);

    bool handleCloudpinyinTrigger(KeyEvent &event);
    bool handle2nd3rdSelection(KeyEvent &event);
    bool handleCandidateList(KeyEvent &event,
                             const std::shared_future<uint32_t> &keyChr);
    bool handleNextPage(KeyEvent &event) const;
    bool handleStrokeFilter(KeyEvent &event,
                            const std::shared_future<uint32_t> &keyChr);
    bool handleForgetCandidate(KeyEvent &event);
    bool handleEnglishWildcard(KeyEvent &event);
    bool handlePunc(KeyEvent &event,
                    const std::shared_future<uint32_t> &keyChr);
    bool handlePuncCandidate(KeyEvent &event);
    bool handleCompose(KeyEvent &event);
    void resetPredict(InputContext *inputContext);

    std::string evaluateCustomPhrase(InputContext *inputContext,
                                     std::string_view key);

    void populateConfig();

    void applyShuangpinProfile(const InputMethodEntry &entry);

    void applyCurrentShuangpinProfile();

    // Per-input-method configuration support: pinyin and shuangpin entries
    // store their settings in "conf/pinyin/<uniqueName>.conf" under PkgConfig,
    // independently from the global "conf/pinyin.conf" (the addon default).
    std::filesystem::path perImConfigPath(const std::string &uniqueName) const;
    // Loads (or creates) the cached per-IM config. Mutable member map is used
    // so that the const getConfigForInputMethod() can lazily populate it.
    PinyinEngineConfig &ensurePerImConfig(const std::string &uniqueName) const;
    // Applies runtime state derived from config_ (fuzzy flags, preedit mode,
    // dict flags, ...) to ime_. Expected to be called whenever config_ gains
    // new values.
    void applyImeRuntime();
    // Switches config_ between the global config and the per-IM config of
    // entry, then re-applies the runtime state.
    void applyActiveEntryConfig(const InputMethodEntry &entry);
    // Refreshes predictionAction_ short text/icon from current config_.
    void applyPredictionActionState(InputContext *inputContext);
    // Refreshes candidate and preedit toggle actions from current config_.
    void applyCandidateActionState(InputContext *inputContext);
    // The entry of the most recently active input context, may be null.
    const InputMethodEntry *activeInputMethodEntry() const;
    // The per-IM config of the active input method iff it is a pinyin or
    // shuangpin IM.
    PinyinEngineConfig *activePerImConfig(std::string *uniqueNameOut);

    void updateForgetCandidate(InputContext *inputContext);

    void updatePreedit(InputContext *inputContext) const;
    void updatePuncCandidate(InputContext *inputContext,
                             const std::string &original,
                             const std::vector<std::string> &candidates) const;
    void updatePuncPreedit(InputContext *inputContext) const;

    bool applyCandidateBlocks(InputContext *ic, CommonCandidateList &list,
                              class PinyinCandidatePresentation *presentation,
                              bool tabChanged = false) const;
    std::optional<std::string> projectCandidate(
        InputContext *ic, const std::string &text, bool prediction,
        bool rawTail, bool commit) const;
    void commitDefault(InputContext *ic) const;
    std::string decodedSentence(InputContext *inputContext, bool &raw) const;
    std::pair<Text, Text> preedit(InputContext *inputContext) const;
    std::string preeditCommitString(InputContext *inputContext) const;
    std::string preeditCommitString(InputContext *inputContext,
                                    bool withSeparator) const;
    std::pair<std::string, size_t> preeditWithCursor(
        InputContext *inputContext, bool forCommit = false,
        std::vector<libime::PinyinPreeditSyllable> *syllables = nullptr,
        std::optional<size_t> cursorOverride = std::nullopt) const;
    void setGroupedInput(InputContext *inputContext, bool grouped,
                         const std::vector<std::string> *groups = nullptr);

#ifdef FCITX_HAS_LUA
    std::vector<std::string>
    luaCandidateTrigger(InputContext *ic, const std::string &candidateString,
                        const char *function = "candidateTrigger");
#endif
    void loadBuiltInDict();
    void loadExtraDict();
    void loadCustomPhrase();
    void loadSymbols(const UnixFD &file);
    void loadDict(const std::string &fullPath,
                  std::list<std::unique_ptr<TaskToken>> &taskTokens);
    void savePins(bool grouped);

    Instance *instance_;
    PinyinEngineConfig config_;
    // Pristine global config, the only source that is written back to
    // "conf/pinyin.conf". config_ may be temporarily overlaid with per-IM
    // values for the active pinyin/shuangpin input method.
    PinyinEngineConfig globalConfig_;
    mutable std::unordered_map<std::string, std::unique_ptr<PinyinEngineConfig>>
        perImConfigs_;
    std::unique_ptr<libime::PinyinIME> ime_;
    std::unique_ptr<PinyinLookup> fallbackLookup_;
    std::unordered_map<std::string, std::string> rareReadings_;
    libime::HistoryBigram shuangpinHistory_;
    ShuangpinCorrectionPlacements shuangpinPlacements_;
    std::vector<std::regex> quickphraseTriggerRegex_;
    KeyList selectionKeys_;
    KeyList numpadSelectionKeys_;
    FactoryFor<PinyinState> factory_;
    SimpleAction predictionAction_;
    SimpleAction spellAction_;
    SimpleAction symbolsAction_;
    SimpleAction foldSymbolsAction_;
    SimpleAction fullPinyinAction_;
    SimpleAction extBAction_;
    libime::PinyinPrediction prediction_;
    std::unique_ptr<EventSource> deferEvent_;
    std::unique_ptr<EventSource> deferredPreload_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> event_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> candidateViewportEvent_;
    CustomPhraseDict customPhrase_;
    std::optional<CustomPhraseDict> groupedPins_;
    std::optional<CustomPhraseDict> candidatePins_;
    bool groupedPinsDirty_ = false;
    bool candidatePinsDirty_ = false;
    SymbolDict symbols_;
    std::unique_ptr<EnglishPredictor> englishPredictor_;
    WorkerThread worker_;
    std::list<std::unique_ptr<TaskToken>> persistentTask_;
    std::list<std::unique_ptr<TaskToken>> tasks_;

    FCITX_ADDON_DEPENDENCY_LOADER(quickphrase, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(fullwidth, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(chttrans, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(punctuation, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(notifications, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(spell, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(imeapi, instance_->addonManager());

    static constexpr size_t NumBuiltInDict = 2;
};

} // namespace fcitx

#endif // _PINYIN_PINYIN_H_
