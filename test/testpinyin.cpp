/*
 * SPDX-FileCopyrightText: 2020~2020 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "../im/pinyin/pinyin.h"
#include "../im/pinyin/rarepinyinreadings.h"
#include "../im/pinyin/standardhanzi.h"
#include "../modules/pinyinhelper/pinyinhelper_public.h"
#include "testdir.h"
#include "testfrontend_public.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <fcitx-config/rawconfig.h>
#include <fcitx-utils/charutils.h>
#include <fcitx-utils/event.h>
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/eventloopinterface.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/keysym.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/macros.h>
#include <fcitx-utils/signals.h>
#include <fcitx-utils/standardpaths.h>
#include <fcitx-utils/testing.h>
#include <fcitx-utils/utf8.h>
#include <fcitx/addoninstance.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidateaction.h>
#include <fcitx/globalconfig.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/userinterfacemanager.h>
#include <initializer_list>
#include <iterator>
#include <libime/pinyin/shuangpinprofile.h>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(__ANDROID__) && defined(FCITX_HAS_LUA)
#include <fcitx/addonfactory.h>
#include <luaaddon_public.h>
#endif

using namespace fcitx;

namespace {

std::unique_ptr<EventSourceTime> endTestEvent;
void testPunctuationPart2(Instance *instance);
void confirmGroupedSyllable(InputContext *ic, std::string_view syllable);
std::vector<std::string> allCandidateTexts(InputContext *ic);

int findCandidate(InputContext *ic, std::string_view word) {
    auto candList = ic->inputPanel().candidateList();
    for (int i = 0; i < candList->toBulk()->totalSize(); i++) {
        const auto &candidate = candList->toBulk()->candidateFromAll(i);
        if (candidate.text().toString() == word) {
            return i;
        }
    }
    return -1;
}

int findCandidateOrDie(InputContext *ic, std::string_view word) {
    auto index = findCandidate(ic, word);
    FCITX_ASSERT(index >= 0) << "Failed to find candidate " << word;
    return index;
}

void findAndSelectCandidate(InputContext *ic, std::string_view word) {
    auto candList = ic->inputPanel().candidateList();
    candList->toBulk()
        ->candidateFromAll(findCandidateOrDie(ic, word))
        .select(ic);
}

void sendControlSpace(AddonInstance *testfrontend, InputContext *ic) {
    for (int i = 0; i < 2; i++) {
        testfrontend->call<ITestFrontend::keyEvent>(ic->uuid(),
                                                    Key("Control_L"), false);
        testfrontend->call<ITestFrontend::keyEvent>(
            ic->uuid(), Key("Control+space"), false);
        testfrontend->call<ITestFrontend::keyEvent>(ic->uuid(),
                                                    Key("Control+space"), true);
        testfrontend->call<ITestFrontend::keyEvent>(
            ic->uuid(), Key("Control+Control_L"), true);
        ic->reset();
    }
}

void setup(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        RawConfig hotkeys;
        hotkeys.setValueByPath("Hotkey/TriggerKeys/0", "Control+space");
        instance->globalConfig().load(hotkeys, true);
        auto *pinyin = instance->addonManager().addon("pinyin", true);
        FCITX_ASSERT(pinyin);
        RawConfig pinyinDefaults;
        pinyinDefaults.setValueByPath("PartialSpLength", "2");
        pinyinDefaults.setValueByPath("Fuzzy/NG_GN", "True");
        pinyinDefaults.setValueByPath("CompactTypoDefaultApplied", "True");
        pinyin->setConfig(pinyinDefaults);
        auto defaultGroup = instance->inputMethodManager().currentGroup();
        defaultGroup.inputMethodList().clear();
        defaultGroup.inputMethodList().push_back(
            InputMethodGroupItem("keyboard-us"));
        defaultGroup.inputMethodList().push_back(
            InputMethodGroupItem("pinyin"));
        defaultGroup.inputMethodList().push_back(
            InputMethodGroupItem("shuangpin"));
        defaultGroup.inputMethodList().push_back(
            InputMethodGroupItem("shuangpin-xiaohe"));
        defaultGroup.setDefaultInputMethod("");
        instance->inputMethodManager().setGroup(std::move(defaultGroup));
    });
}

void testBasic(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *pinyin = instance->addonManager().addon("pinyin");
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        testfrontend->call<ITestFrontend::pushCommitExpectation>("呵");
        testfrontend->call<ITestFrontend::pushCommitExpectation>("ni");
        testfrontend->call<ITestFrontend::pushCommitExpectation>("ni");
        testfrontend->call<ITestFrontend::pushCommitExpectation>("你hao");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("`"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(
            uuid, Key(FcitxKey_BackSpace), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("s"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("z"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("s"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("1"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("KP_Enter"),
                                                    false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        // Make a partial selection, we do search because the data might change.
        findAndSelectCandidate(ic, "你");
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        // Test switch input method.
        testfrontend->call<ITestFrontend::pushCommitExpectation>("nihao");
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        sendControlSpace(testfrontend, ic);

        testfrontend->call<ITestFrontend::pushCommitExpectation>("你hao");
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        // Make a partial selection, we do search because the data might change.
        findAndSelectCandidate(ic, "你");
        sendControlSpace(testfrontend, ic);

        RawConfig config;
        config.setValueByPath("SwitchInputMethodBehavior",
                              "Commit default selection");
        pinyin->setConfig(config);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        auto sentence =
            ic->inputPanel().candidateList()->candidate(0).text().toString();
        testfrontend->call<ITestFrontend::pushCommitExpectation>(sentence);
        sendControlSpace(testfrontend, ic);

        config.setValueByPath("SwitchInputMethodBehavior", "Clear");
        pinyin->setConfig(config);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        sendControlSpace(testfrontend, ic);
    });
}

void testPinyinCandidateOptionActions(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        ic->focusIn();
        instance->setCurrentInputMethod(ic, "pinyin", true);

        auto *entry = instance->inputMethodEntry(ic);
        auto *engine = instance->inputMethodEngine(ic);
        FCITX_ASSERT(entry);
        FCITX_ASSERT(engine);
        RawConfig saved;
        engine->getConfigForInputMethod(*entry)->save(saved);
        const auto *otherEntry =
            instance->inputMethodManager().entry("shuangpin-xiaohe");
        FCITX_ASSERT(otherEntry);
        RawConfig otherSaved;
        engine->getConfigForInputMethod(*otherEntry)->save(otherSaved);

        const std::array options = {
            std::pair{"pinyin-english", "SpellEnabled"},
            std::pair{"pinyin-symbols", "SymbolsEnabled"},
            std::pair{"pinyin-fold-symbols", "FoldSymbolCandidates"},
            std::pair{"pinyin-full-pinyin", "PinyinInPreedit"},
            std::pair{"pinyin-extb", "ExtBEnabled"}};
        for (const auto &[actionName, optionName] : options) {
            auto *action = instance->userInterfaceManager().lookupAction(
                std::string(actionName));
            FCITX_ASSERT(action);
            FCITX_ASSERT(action->isParent(&ic->statusArea()));
            const auto before = action->icon(ic);
            action->activate(ic);
            FCITX_ASSERT(action->icon(ic) != before);
            RawConfig toggled;
            engine->getConfigForInputMethod(*entry)->save(toggled);
            FCITX_ASSERT(toggled.get(optionName)->value() !=
                         saved.get(optionName)->value());
            RawConfig other;
            engine->getConfigForInputMethod(*otherEntry)->save(other);
            FCITX_ASSERT(other.get(optionName)->value() ==
                         otherSaved.get(optionName)->value());
            action->activate(ic);
            FCITX_ASSERT(action->icon(ic) == before);
            RawConfig restored;
            engine->getConfigForInputMethod(*entry)->save(restored);
            FCITX_ASSERT(restored.get(optionName)->value() ==
                         saved.get(optionName)->value());
        }

        const auto type = [testfrontend, uuid](std::string_view keys) {
            for (const char key : keys) {
                testfrontend->call<ITestFrontend::keyEvent>(
                    uuid, Key(static_cast<KeySym>(key)), false);
            }
        };
        instance->setCurrentInputMethod(ic, "shuangpin-xiaohe", true);
        const auto *shuangpinEntry = instance->inputMethodEntry(ic);
        RawConfig savedShuangpin;
        engine->getConfigForInputMethod(*shuangpinEntry)->save(savedShuangpin);
        RawConfig shuangpin;
        // The named entry must override the base profile on every toggle.
        shuangpin.setValueByPath("ShuangpinProfile", "MS");
        shuangpin.setValueByPath("PreeditMode", "Composing pinyin");
        shuangpin.setValueByPath("PinyinInPreedit", "False");
        engine->setConfigForInputMethod(*shuangpinEntry, shuangpin);
        ic->setCapabilityFlags(CapabilityFlag::Preedit);
        auto *fullPinyin =
            instance->userInterfaceManager().lookupAction("pinyin-full-pinyin");
        type("hc");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "hc");
        fullPinyin->activate(ic);
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "hao");
        fullPinyin->activate(ic);
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "hc");
        // The selected shuangpin profile must survive toggling a display option.
        ic->reset();
        type("hc");
        fullPinyin->activate(ic);
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "hao");
        ic->reset();
        engine->setConfigForInputMethod(*shuangpinEntry, savedShuangpin);

        instance->setCurrentInputMethod(ic, "pinyin", true);
        RawConfig symbols;
        symbols.setValueByPath("SymbolsEnabled", "True");
        symbols.setValueByPath("FoldSymbolCandidates", "False");
        engine->setConfigForInputMethod(*entry, symbols);
        type("kaishi");
        const auto verifyFolded = [ic](bool expected) {
            const auto index = findCandidateOrDie(ic, "▶️");
            auto list = ic->inputPanel().candidateList();
            const auto &head = list->toBulk()->candidateFromAll(index);
            const auto actions = list->toActionable()->candidateActions(head);
            const bool folded = std::any_of(
                actions.begin(), actions.end(), [](const CandidateAction &action) {
                    return action.icon() == "folded-symbol";
                });
            FCITX_ASSERT(folded == expected);
        };
        auto *foldSymbols =
            instance->userInterfaceManager().lookupAction("pinyin-fold-symbols");
        verifyFolded(false);
        foldSymbols->activate(ic);
        verifyFolded(true);
        foldSymbols->activate(ic);
        verifyFolded(false);
        ic->reset();
        engine->setConfigForInputMethod(*entry, saved);
        instance->setCurrentInputMethod(ic, "pinyin", true);
        ic->focusOut();
    });
}

void testSelectByChar(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("g"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("g"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("z"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("u"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("b"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("g"), false);

        testfrontend->call<ITestFrontend::pushCommitExpectation>("你好主病");
        findAndSelectCandidate(ic, "你好");
        auto candidateIdx = findCandidateOrDie(ic, "公主");
        ic->inputPanel().candidateList()->toBulkCursor()->setGlobalCursorIndex(
            candidateIdx);
        // With default config, this should select "主".
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("]"), false);
        findAndSelectCandidate(ic, "病");
    });
}

void testUppercase(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        testfrontend->call<ITestFrontend::pushCommitExpectation>("Apple");

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("A"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("l"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("e"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("space"), false);

        testfrontend->call<ITestFrontend::pushCommitExpectation>("iPhone");

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("P"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("e"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("space"), false);
    });
}

constexpr std::array<std::string_view, 18> groupedKeys = {
    "q",  "we", "rt", "y",  "u", "io", "p", "a",  "sd",
    "fg", "h",  "jk", "l;", "z", "xc", "v", "bn", "m"};

void sendGroupedInput(AddonInstance *frontend, InputContext *ic,
                      std::string_view input) {
    const auto &groups = groupedKeys;
    for (char chr : input) {
        if (chr == '\'') {
            frontend->call<ITestFrontend::keyEvent>(
                ic->uuid(), Key(FcitxKey_apostrophe, KeyState::Virtual), false);
            continue;
        }
        const auto group = std::find_if(
            groups.begin(), groups.end(), [chr](std::string_view letters) {
                return letters.find(chr) != letters.npos;
            });
        FCITX_ASSERT(group != groups.end());
        const auto index = std::distance(groups.begin(), group);
        const Key key(static_cast<KeySym>(0x0200e000 + index),
                      KeyState::Virtual);
        FCITX_ASSERT(Key::keySymToUnicode(key.sym()) == 0);
        FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(ic->uuid(),
                                                                 key, false));
        frontend->call<ITestFrontend::keyEvent>(ic->uuid(), key, true);
    }
}

void configureGroupedShuangpin(Instance *instance, InputContext *ic,
                               std::string_view profile,
                               int partialSpLength = 4) {
    instance->setCurrentInputMethod(ic, "shuangpin", true);
    RawConfig config;
    config.setValueByPath("ShuangpinProfile", std::string(profile));
    config.setValueByPath("Prediction", "False");
    config.setValueByPath("PinyinInPreedit", "False");
    config.setValueByPath("PreeditMode", "Composing pinyin");
    // Keep the historical threshold explicit for existing tests. The two-key
    // regression below passes 2 to exercise the device configuration.
    config.setValueByPath("PartialSpLength", std::to_string(partialSpLength));
    config.setValueByPath("Fuzzy/NG_GN", "True");
    config.setValueByPath("CompactTypoDefaultApplied", "True");
    // Keep Android's saved QWERTY preference enabled. Compact layouts must
    // suppress it at runtime without changing the 26-key preference.
    config.setValueByPath("Fuzzy/Correction", "QWERTY");
    instance->inputMethodEngine(ic)->setConfigForInputMethod(
        *instance->inputMethodEntry(ic), config);
    ic->reset();
}

void testGroupedShuangpinSingleKeys(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        for (const auto *profile : {"Xiaohe", "MS", "Ziguang", "GB Standard",
                                    "Ziranma", "ABC", "Zhongwenzhixing",
                                    "PinyinJiajia"}) {
            const auto uuid = frontend->call<ITestFrontend::createInputContext>(
                "grouped-single-keys");
            auto *ic = instance->inputContextManager().findByUUID(uuid);
            ic->setCapabilityFlags(CapabilityFlag::Sensitive);
            configureGroupedShuangpin(instance, ic, profile, 2);
            RawConfig saved;
            instance->inputMethodEngine(ic)
                ->getConfigForInputMethod(*instance->inputMethodEntry(ic))
                ->save(saved);
            FCITX_ASSERT(saved.get("ShuangpinProfile")->value() == profile)
                << profile << " " << saved.get("ShuangpinProfile")->value();
            auto *state = ic->propertyAs<PinyinState>("pinyinState");
            auto &context = state->context_;
            for (const auto group : groupedKeys) {
                ic->reset();
                const auto key = group.front();
                sendGroupedInput(frontend, ic, group.substr(0, 1));
                FCITX_ASSERT(state->groupedInput_ && context.size() == 1)
                    << profile << " " << key;
                // Keep the decoder's first reading and relative order. Symbol
                // children are separate actions and can share a display text.
                std::unordered_set<std::string> seen;
                std::vector<std::string> expected;
                for (const auto &item : context.candidatesToCursor()) {
                    auto text = item.toString();
                    if (utf8::length(text) == 1 && seen.insert(text).second) {
                        expected.push_back(std::move(text));
                    }
                }
                std::vector<std::string> actual;
                if (const auto list = ic->inputPanel().candidateList()) {
                    const auto *bulk = list->toBulk();
                    for (int i = 0; i < bulk->totalSize(); ++i) {
                        const auto &word = bulk->candidateFromAll(i);
                        auto text = word.text().toString();
                        if (!word.sourceCandidate() && seen.contains(text)) {
                            actual.push_back(std::move(text));
                        }
                    }
                }
                FCITX_ASSERT(actual == expected)
                    << profile << " " << key << " expected " << expected.size()
                    << " single characters, got " << actual.size();
                if (key != 'l' && key != 's') {
                    continue;
                }
                const std::string word = key == 'l' ? "了" : "的";
                FCITX_ASSERT(std::ranges::count(actual, word) == 1)
                    << profile << " " << word;
                const auto &raw = context.candidatesToCursor();
                const auto first =
                    std::ranges::find_if(raw, [&](const auto &item) {
                        return item.toString() == word;
                    });
                FCITX_ASSERT(first != raw.end());
                const auto reading = context.candidateFullPinyin(*first);
                std::string selected;
                ScopedConnection onCommit =
                    instance->connect<Instance::CommitFilter>(
                        [&](InputContext *source, std::string &) {
                            if (source == ic) {
                                selected = context.selectedFullPinyin();
                            }
                        });
                frontend->call<ITestFrontend::pushCommitExpectation>(word);
                findAndSelectCandidate(ic, word);
                FCITX_ASSERT(selected == reading && ic->inputPanel().empty())
                    << profile << " " << word << " " << selected;
            }
            ic->reset();
        }

        // Ordinary 26-key Shuangpin still offers the separate readings.
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "ordinary-single-keys");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe", 2);
        for (const auto &[key, word] :
             {std::pair{"l", "了"}, std::pair{"d", "的"}}) {
            frontend->call<ITestFrontend::keyEvent>(uuid, Key(key), false);
            const auto *state = ic->propertyAs<PinyinState>("pinyinState");
            FCITX_ASSERT(!state->groupedInput_ && !state->compactLayout_);
            const auto &raw = state->context_.candidatesToCursor();
            const auto readings = std::ranges::count_if(
                raw, [&](const auto &item) { return item.toString() == word; });
            FCITX_ASSERT(readings > 1);
            FCITX_ASSERT(std::ranges::count(allCandidateTexts(ic), word) ==
                         readings);
            ic->reset();
        }
    });
}

void testGroupedShuangpinSelectionLengths(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-selection-lengths");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Sensitive);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe", 2);
        auto &context = ic->propertyAs<PinyinState>("pinyinState")->context_;

        // After selecting a prefix, the last initial or pair should behave
        // just like a fresh input. A complete pair wins over an initial.
        for (const auto &[code, word] :
             {std::pair{"nil", "了"}, std::pair{"nis", "的"},
              std::pair{"nilw", "了"}, std::pair{"nisw", "的"}}) {
            sendGroupedInput(frontend, ic, code);
            findAndSelectCandidate(ic, "你");
            FCITX_ASSERT(context.selectedLength() == 2);
            FCITX_ASSERT(std::ranges::count(allCandidateTexts(ic), word) == 1)
                << code << " " << word;
            frontend->call<ITestFrontend::pushCommitExpectation>(
                std::string("你") + word);
            findAndSelectCandidate(ic, word);
            FCITX_ASSERT(ic->inputPanel().empty()) << code;
            ic->reset();
        }

        // Several readings can consume the same initial in a longer code.
        for (const auto &[code, word] :
             {std::pair{"lll", "了"}, std::pair{"sdl", "的"},
              std::pair{"lllq", "了"}}) {
            sendGroupedInput(frontend, ic, code);
            FCITX_ASSERT(std::ranges::count(allCandidateTexts(ic), word) == 1)
                << code << " " << word;
            findAndSelectCandidate(ic, word);
            FCITX_ASSERT(context.selectedLength() == 1);
            ic->reset();
        }

        // Both le and liao are valid here. Select each displayed occurrence
        // independently to verify that it still points to its decoder path.
        std::unordered_set<size_t> lengths;
        for (int occurrence : {0, 1}) {
            sendGroupedInput(frontend, ic, "lwl");
            const auto words = allCandidateTexts(ic);
            FCITX_ASSERT(std::ranges::count(words, "了") == 2);
            auto it = std::ranges::find(words, "了");
            if (occurrence) {
                it = std::find(std::next(it), words.end(), "了");
            }
            auto list = ic->inputPanel().candidateList();
            list->toBulk()
                ->candidateFromAll(std::distance(words.begin(), it))
                .select(ic);
            lengths.insert(context.selectedLength());
            ic->reset();
        }
        FCITX_ASSERT(lengths.contains(1) && lengths.contains(2));
    });
}

void testGroupedShuangpinSchemes(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        for (const auto &[profile, nihao] :
             {std::pair{"Xiaohe", "nihc"}, std::pair{"MS", "nihk"},
              std::pair{"Ziranma", "nihk"}}) {
            const auto uuid = frontend->call<ITestFrontend::createInputContext>(
                "grouped-scheme");
            auto *ic = instance->inputContextManager().findByUUID(uuid);
            configureGroupedShuangpin(instance, ic, profile, 2);

            sendGroupedInput(frontend, ic, "sw");
            auto groupedWords = allCandidateTexts(ic);
            FCITX_ASSERT(std::ranges::count(groupedWords, "的") == 1)
                << groupedWords;
            frontend->call<ITestFrontend::pushCommitExpectation>("的");
            findAndSelectCandidate(ic, "的");
            FCITX_ASSERT(ic->inputPanel().empty());
            ic->reset();

            sendGroupedInput(frontend, ic, "lw");
            groupedWords = allCandidateTexts(ic);
            FCITX_ASSERT(std::ranges::count(groupedWords, "了") == 1)
                << groupedWords;
            frontend->call<ITestFrontend::pushCommitExpectation>("了");
            findAndSelectCandidate(ic, "了");
            FCITX_ASSERT(ic->inputPanel().empty());
            ic->reset();

            sendGroupedInput(frontend, ic, "hi");
            groupedWords = allCandidateTexts(ic);
            const auto source = findCandidateOrDie(ic, "或");
            FCITX_ASSERT(std::ranges::count(groupedWords, "∨") == 1)
                << groupedWords;
            const auto *bulk = ic->inputPanel().candidateList()->toBulk();
            const auto &symbol = bulk->candidateFromAll(findCandidate(ic, "∨"));
            FCITX_ASSERT(symbol.sourceCandidate() ==
                         &bulk->candidateFromAll(source));
            FCITX_ASSERT(std::ranges::find(groupedWords, "v") ==
                         groupedWords.end())
                << groupedWords;
            frontend->call<ITestFrontend::pushCommitExpectation>("或");
            findAndSelectCandidate(ic, "或");
            FCITX_ASSERT(ic->inputPanel().empty());
            ic->reset();

            configureGroupedShuangpin(instance, ic, profile);

            sendGroupedInput(frontend, ic, nihao);
            frontend->call<ITestFrontend::pushCommitExpectation>("你好");
            findAndSelectCandidate(ic, "你好");

            sendGroupedInput(frontend, ic, "vsgo");
            frontend->call<ITestFrontend::pushCommitExpectation>("中国");
            findAndSelectCandidate(ic, "中国");

            if (std::string_view(profile) == "MS") {
                sendGroupedInput(frontend, ic, "y;");
                frontend->call<ITestFrontend::pushCommitExpectation>("应");
                findAndSelectCandidate(ic, "应");
            }
        }

        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "full-pinyin-symbol");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        instance->setCurrentInputMethod(ic, "pinyin", true);
        for (const char key : std::string_view("huo")) {
            frontend->call<ITestFrontend::keyEvent>(
                uuid, Key(std::string(1, key)), false);
        }
        const auto pinyinWords = allCandidateTexts(ic);
        FCITX_ASSERT(findCandidate(ic, "或") >= 0) << pinyinWords;
        FCITX_ASSERT(findCandidate(ic, "∨") >= 0) << pinyinWords;
        ic->reset();
    });
}

void testGroupedShuangpinEditing(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-editing");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Preedit);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");

        sendGroupedInput(frontend, ic, "nihv");
        frontend->call<ITestFrontend::keyEvent>(
            uuid, Key(FcitxKey_BackSpace, KeyState::Virtual), false);
        sendGroupedInput(frontend, ic, "c");
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(ic, "你好");

        sendGroupedInput(frontend, ic, "ni'hc");
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(ic, "你");
        // A selected word does not consume the user's explicit boundary.
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "你'hc");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() ==
                     std::string("你'hc").size());
        findAndSelectCandidate(ic, "好");
    });
}

void testGroupedShuangpinRawCommit(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid =
            frontend->call<ITestFrontend::createInputContext>("grouped-raw");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Preedit);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        sendGroupedInput(frontend, ic, "ni");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() == 2);
        frontend->call<ITestFrontend::pushCommitExpectation>("ni");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        ic->setCapabilityFlags(CapabilityFlags{});
        sendGroupedInput(frontend, ic, "gp");
        // With compact correction disabled, both decoded initials have exact
        // source spellings. Return commits those decoded ordinary keys.
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "f p")
            << ic->inputPanel().preedit().toString();
        FCITX_ASSERT(ic->inputPanel().preedit().cursor() == 3)
            << ic->inputPanel().preedit().cursor();
        frontend->call<ITestFrontend::pushCommitExpectation>("fp");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        // Grouped IO offers its mapped ch initial without an automatic c
        // partner. Confirm it so raw rendering is independent of word ranking.
        sendGroupedInput(frontend, ic, "ip");
        confirmGroupedSyllable(ic, "ch");
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "i p")
            << ic->inputPanel().preedit().toString();
        FCITX_ASSERT(ic->inputPanel().preedit().cursor() == 3)
            << ic->inputPanel().preedit().cursor();
        frontend->call<ITestFrontend::pushCommitExpectation>("ip");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
    });
}

void testShuangpinEncodingCommit(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        for (const bool compact : {false, true}) {
            for (const bool fullPinyin : {false, true}) {
                const auto uuid =
                    frontend->call<ITestFrontend::createInputContext>(
                        "shuangpin-encoding-commit");
                auto *ic = instance->inputContextManager().findByUUID(uuid);
                ic->setCapabilityFlags(CapabilityFlag::Preedit);
                configureGroupedShuangpin(instance, ic, "Xiaohe");
                RawConfig config;
                config.setValueByPath("PinyinInPreedit",
                                      fullPinyin ? "True" : "False");
                instance->inputMethodEngine(ic)->setConfigForInputMethod(
                    *instance->inputMethodEntry(ic), config);
                const auto type = [&](std::string_view input) {
                    if (compact) {
                        sendGroupedInput(frontend, ic, input);
                    } else {
                        for (const char chr : input) {
                            frontend->call<ITestFrontend::keyEvent>(
                                uuid, Key(static_cast<KeySym>(chr)), false);
                        }
                    }
                };
                const auto commit = [&](std::string_view key,
                                        const std::string &expected) {
                    frontend->call<ITestFrontend::pushCommitExpectation>(
                        expected);
                    frontend->call<ITestFrontend::keyEvent>(
                        uuid, Key(std::string(key)), false);
                    FCITX_ASSERT(ic->inputPanel().clientPreedit().empty());
                };
                const auto displayedSuffix = fullPinyin ? "hao" : "hc";
                for (const auto key :
                     {"Return", "KP_Enter", "Shift+Return", "Shift+KP_Enter"}) {
                    const bool separated =
                        std::string_view(key).starts_with("Shift");
                    const auto suffix =
                        compact || separated ? displayedSuffix : "hc";
                    type("nihc");
                    commit(key, std::string(separated ? "ni " : "ni") + suffix);
                    type("ni'hc");
                    commit(key,
                           std::string(!compact || separated ? "ni'" : "ni") +
                               suffix);
                }
                type("ni'hc");
                findAndSelectCandidate(ic, "你");
                commit("Return",
                       compact ? std::string("你") + displayedSuffix : "你'hc");
                type("ni'hc");
                findAndSelectCandidate(ic, "你");
                commit("Shift+Return", fullPinyin ? "你'hao" : "你'hc");

                if (compact) {
                    // The same group sequence also encodes bi/hua. Choosing a
                    // non-first candidate must change the committed encoding.
                    for (const auto key : {"Return", "Shift+Return"}) {
                        type("nihc");
                        const auto index = findCandidateOrDie(ic, "壁画");
                        FCITX_ASSERT(index > 0);
                        const auto list = ic->inputPanel().candidateList();
                        list->toPageable()->setPage(index / list->size());
                        list->toBulkCursor()->setGlobalCursorIndex(index);
                        FCITX_ASSERT(list->cursorIndex() >= 0);
                        commit(key,
                               fullPinyin
                                   ? (std::string_view(key).starts_with("Shift")
                                          ? "bi hua"
                                          : "bihua")
                                   : (std::string_view(key).starts_with("Shift")
                                          ? "bi hx"
                                          : "bihx"));
                    }
                }
            }
        }
    });
}

void testPinyinHighlightedEncodingCommit(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "pinyin-highlighted-encoding-commit");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        instance->setCurrentInputMethod(ic, "pinyin", true);
        RawConfig config;
        config.setValueByPath("Prediction", "False");
        for (const bool fullPinyin : {false, true}) {
            config.setValueByPath("PinyinInPreedit",
                                  fullPinyin ? "True" : "False");
            instance->inputMethodEngine(ic)->setConfigForInputMethod(
                *instance->inputMethodEntry(ic), config);
            for (const auto word : {"西安", "西"}) {
                for (const auto key : {"Return", "Shift+Return"}) {
                    for (const char chr : std::string_view("xian")) {
                        frontend->call<ITestFrontend::keyEvent>(
                            uuid, Key(static_cast<KeySym>(chr)), false);
                    }
                    const auto index = findCandidateOrDie(ic, word);
                    FCITX_ASSERT(index > 0);
                    const auto list = ic->inputPanel().candidateList();
                    list->toPageable()->setPage(index / list->size());
                    list->toBulkCursor()->setGlobalCursorIndex(index);
                    FCITX_ASSERT(list->cursorIndex() >= 0);
                    instance->addonManager()
                        .addon("pinyin")
                        ->call<IPinyinEngine::refreshCandidatePreedit>(ic);
                    const auto &shown = ic->inputPanel().preedit();
                    FCITX_ASSERT(shown.toString() == "xi an")
                        << word << " " << shown.toString();
                    FCITX_ASSERT(shown.cursor() == 5);
                    frontend->call<ITestFrontend::pushCommitExpectation>(
                        std::string_view(key).starts_with("Shift") ? "xi an"
                                                                   : "xian");
                    frontend->call<ITestFrontend::keyEvent>(uuid, Key(key),
                                                            false);
                }
            }
            for (const auto key : {"Control+Left", "Control+BackSpace"}) {
                for (const char chr : std::string_view("xian")) {
                    frontend->call<ITestFrontend::keyEvent>(
                        uuid, Key(static_cast<KeySym>(chr)), false);
                }
                const auto index = findCandidateOrDie(ic, "西安");
                ic->inputPanel()
                    .candidateList()
                    ->toBulkCursor()
                    ->setGlobalCursorIndex(index);
                instance->addonManager()
                    .addon("pinyin")
                    ->call<IPinyinEngine::refreshCandidatePreedit>(ic);
                frontend->call<ITestFrontend::keyEvent>(uuid, Key(key), false);
                const auto &context =
                    ic->propertyAs<PinyinState>("pinyinState")->context_;
                FCITX_ASSERT(context.cursor() == 2) << key << context.cursor();
                FCITX_ASSERT(
                    context.userInput() ==
                    (std::string_view(key) == "Control+Left" ? "xian" : "xi"));
                ic->reset();
            }
        }
    });
}

void testGroupedShuangpinPrivateKeyGuard(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-private-guard");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        constexpr std::array<KeySym, 3> syms = {
            static_cast<KeySym>(0x0200e000), static_cast<KeySym>(0x0200e200),
            static_cast<KeySym>(0x0200e300)};
        for (const auto sym : syms) {
            FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(
                uuid, Key(sym), false));
            FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(
                uuid, Key(sym, KeyStates(KeyState::Virtual) | KeyState::Ctrl),
                false));
        }
        FCITX_ASSERT(!ic->inputPanel().candidateList());

        instance->setCurrentInputMethod(ic, "pinyin", true);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        const auto preedit = ic->inputPanel().preedit().toString();
        for (const auto sym : syms) {
            FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(
                uuid, Key(sym, KeyState::Virtual), false));
        }
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == preedit);
        frontend->call<ITestFrontend::pushCommitExpectation>("ni");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
    });
}

void confirmGroupedSyllable(InputContext *ic, std::string_view syllable) {
    // Each confirmation replaces the list and its action storage.
    auto candidates = ic->inputPanel().candidateList();
    auto *tabbed = candidates->toTabbed();
    FCITX_ASSERT(tabbed);
    const auto actions = tabbed->tabActions();
    const auto action =
        std::ranges::find_if(actions, [syllable](const auto &item) {
            return item.text() == syllable;
        });
    FCITX_ASSERT(action != actions.end()) << syllable;
    const auto id = action->id();
    tabbed->triggerTabAction(id);
}

void testGroupedShuangpinSyllableActions(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-syllable-actions");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Preedit);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        sendGroupedInput(frontend, ic, "nihc");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni hc");
        confirmGroupedSyllable(ic, "bi");
        FCITX_ASSERT(
            ic->inputPanel().clientPreedit().toString().starts_with("bi"));
        confirmGroupedSyllable(ic, "hua");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "bi hx");
        FCITX_ASSERT(findCandidate(ic, "你好") < 0);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
        FCITX_ASSERT(
            ic->inputPanel().clientPreedit().toString().starts_with("bi"));
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni hc");
        confirmGroupedSyllable(ic, "ni");
        confirmGroupedSyllable(ic, "hao");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni hc");
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(ic, "你");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "你hc")
            << ic->inputPanel().clientPreedit().toString();
        findAndSelectCandidate(ic, "好");
    });
}

void testGroupedShuangpinPreeditModes(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        {
            const auto uuid = frontend->call<ITestFrontend::createInputContext>(
                "grouped-highlight");
            auto *ic = instance->inputContextManager().findByUUID(uuid);
            configureGroupedShuangpin(instance, ic, "Xiaohe", 2);
            sendGroupedInput(frontend, ic, "ce"); // xc, we
            auto *pinyin = instance->addonManager().addon("pinyin");
            const auto check = [&](std::string_view expected, int cursor) {
                const auto &preedit = ic->inputPanel().preedit();
                FCITX_ASSERT(preedit.toString() == expected)
                    << preedit.toString() << " expected " << expected;
                FCITX_ASSERT(preedit.cursor() == cursor) << preedit.cursor();
            };
            const auto highlight = [&](std::string_view word) {
                const auto list = ic->inputPanel().candidateList();
                const auto index = findCandidateOrDie(ic, word);
                list->toBulkCursor()->setGlobalCursorIndex(index);
                FCITX_ASSERT(list->toBulkCursor()->globalCursorIndex() ==
                             index);
                pinyin->call<IPinyinEngine::refreshCandidatePreedit>(ic);
            };
            // A measured first row may choose a different default from
            // the language model. Keep the original bulk indices.
            const auto list = ic->inputPanel().candidateList();
            const auto *bulk = list->toBulk();
            const auto *ce =
                &bulk->candidateFromAll(findCandidateOrDie(ic, "测"));
            const auto *xw =
                &bulk->candidateFromAll(findCandidateOrDie(ic, "希望"));
            const std::vector<const CandidateWord *> row = {ce, xw};
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, 7, row, nullptr, false));
            FCITX_ASSERT(&list->candidate(0) == ce && list->cursorIndex() == 0);
            check("ce", 2);
            highlight("希望");
            check("x w", 3);
            highlight("测");
            check("ce", 2);
            frontend->call<ITestFrontend::pushCommitExpectation>("测");
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("space"), false);
            FCITX_ASSERT(ic->inputPanel().empty());

            sendGroupedInput(frontend, ic, "nihc");
            highlight("比");
            check("bi hc", 5);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("Left"), false);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("Left"), false);
            highlight("比");
            check("bi hc", 2);
            ic->reset();
        }
        for (const auto &[profile, code] :
             {std::pair{"Xiaohe", "nihc"}, std::pair{"MS", "nihk"},
              std::pair{"Ziranma", "nihk"}}) {
            const auto uuid = frontend->call<ITestFrontend::createInputContext>(
                "grouped-preedit-mode");
            auto *ic = instance->inputContextManager().findByUUID(uuid);
            ic->setCapabilityFlags(CapabilityFlag::Preedit);
            configureGroupedShuangpin(instance, ic, profile);
            sendGroupedInput(frontend, ic, "n");
            FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "n");
            sendGroupedInput(frontend, ic, "i");
            FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni");
            sendGroupedInput(frontend, ic, "h");
            FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni h");
            sendGroupedInput(frontend, ic, std::string_view(code).substr(3));
            const auto expectedCode =
                std::string("ni ") +
                std::string(std::string_view(code).substr(2));
            FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                         expectedCode);
            FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() == 5);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("Left"), false);
            FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() == 4);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("Left"), false);
            FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() == 2);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("Home"), false);
            FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() == 0);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("End"), false);
            ic->reset();

            RawConfig config;
            config.setValueByPath("PinyinInPreedit", "True");
            instance->inputMethodEngine(ic)->setConfigForInputMethod(
                *instance->inputMethodEntry(ic), config);
            sendGroupedInput(frontend, ic, code);
            FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                         "ni hao");
            FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() == 6);
            confirmGroupedSyllable(ic, "bi");
            FCITX_ASSERT(
                ic->inputPanel().clientPreedit().toString().starts_with("bi"));
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"),
                                                    false);
            FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                         "ni hao");
            confirmGroupedSyllable(ic, "ni");
            confirmGroupedSyllable(ic, "hao");
            FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                         "ni hao");
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("Left"), false);
            FCITX_ASSERT(ic->inputPanel().clientPreedit().cursor() == 4);
            ic->reset();

            if (std::string_view(profile) == "MS") {
                sendGroupedInput(frontend, ic, "y;");
                FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                             "ying");
                ic->reset();
                config.setValueByPath("PinyinInPreedit", "False");
                instance->inputMethodEngine(ic)->setConfigForInputMethod(
                    *instance->inputMethodEntry(ic), config);
                sendGroupedInput(frontend, ic, "y;");
                FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                             "y;");
                ic->reset();
            }
            if (std::string_view(profile) == "Xiaohe") {
                sendGroupedInput(frontend, ic, "aa");
                FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                             "a");
                ic->reset();
                config.setValueByPath("PinyinInPreedit", "False");
                instance->inputMethodEngine(ic)->setConfigForInputMethod(
                    *instance->inputMethodEntry(ic), config);
                sendGroupedInput(frontend, ic, "aa");
                FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                             "aa");
                ic->reset();
            }
        }
    });
}

void testGroupedShuangpinQuickPhraseBoundary(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-quickphrase-boundary");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        sendGroupedInput(frontend, ic, "ni");
        const auto sentence =
            ic->inputPanel().candidateList()->candidate(0).text().toString();
        frontend->call<ITestFrontend::pushCommitExpectation>(sentence);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("@"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        frontend->call<ITestFrontend::pushCommitExpectation>("ni");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
    });
}

void testGroupedShuangpinQuickPhraseTempMode(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-quickphrase-tempmode");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        RawConfig config;
        config.setValueByPath("QuickPhraseKey", "Control+semicolon");
        instance->inputMethodEngine(ic)->setConfigForInputMethod(
            *instance->inputMethodEntry(ic), config);
        FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("Control+semicolon"), false));
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("x"), false);
        sendGroupedInput(frontend, ic, "n");
        frontend->call<ITestFrontend::pushCommitExpectation>("x");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        // The ordinary shortcut still stops at 30 characters.
        FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("Control+semicolon"), false));
        for (int i = 0; i < 31; ++i) {
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("x"), false);
        }
        frontend->call<ITestFrontend::pushCommitExpectation>(std::string(30, 'x'));
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
    });
}

void testGroupedShuangpinModeControl(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-mode-control");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        const Key grouped(static_cast<KeySym>(0x0200e101), KeyState::Virtual);
        const Key normal(static_cast<KeySym>(0x0200e100), KeyState::Virtual);
        FCITX_ASSERT(
            frontend->call<ITestFrontend::sendKeyEvent>(uuid, grouped, false));
        sendGroupedInput(frontend, ic, "nihc");
        const auto preedit = ic->inputPanel().preedit().toString();
        FCITX_ASSERT(
            frontend->call<ITestFrontend::sendKeyEvent>(uuid, grouped, false));
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == preedit);
        const auto sentence =
            ic->inputPanel().candidateList()->candidate(0).text().toString();
        frontend->call<ITestFrontend::pushCommitExpectation>(sentence);
        FCITX_ASSERT(
            frontend->call<ITestFrontend::sendKeyEvent>(uuid, normal, false));
        FCITX_ASSERT(!frontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("space"), false));
        FCITX_ASSERT(!frontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("BackSpace"), false));
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        frontend->call<ITestFrontend::pushCommitExpectation>("ni");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
    });
}

void testGroupedShuangpinHardwareSwitch(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-hardware");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        sendGroupedInput(frontend, ic, "nihc");
        const auto sentence =
            ic->inputPanel().candidateList()->candidate(0).text().toString();
        frontend->call<ITestFrontend::pushCommitExpectation>(sentence);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        frontend->call<ITestFrontend::pushCommitExpectation>("ni");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        sendGroupedInput(frontend, ic, "nihc");
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(ic, "你好");
    });
}

void testGroupedShuangpinContextIsolation(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto firstUuid =
            frontend->call<ITestFrontend::createInputContext>(
                "grouped-context-1");
        const auto secondUuid =
            frontend->call<ITestFrontend::createInputContext>(
                "grouped-context-2");
        auto *first = instance->inputContextManager().findByUUID(firstUuid);
        auto *second = instance->inputContextManager().findByUUID(secondUuid);
        configureGroupedShuangpin(instance, first, "Xiaohe");
        instance->setCurrentInputMethod(second, "shuangpin", true);
        first->focusIn();
        second->focusIn();

        sendGroupedInput(frontend, first, "nihc");
        frontend->call<ITestFrontend::keyEvent>(secondUuid, Key("n"), false);
        frontend->call<ITestFrontend::keyEvent>(secondUuid, Key("i"), false);
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(first, "你好");
        frontend->call<ITestFrontend::pushCommitExpectation>("ni");
        frontend->call<ITestFrontend::keyEvent>(secondUuid, Key("Return"),
                                                false);
    });
}

void sendGroupedProtocol(AddonInstance *frontend, InputContext *ic,
                         uint32_t sym) {
    const Key key(static_cast<KeySym>(sym), KeyState::Virtual);
    FCITX_ASSERT(Key::keySymToUnicode(key.sym()) == 0);
    FCITX_ASSERT(
        frontend->call<ITestFrontend::sendKeyEvent>(ic->uuid(), key, false));
    frontend->call<ITestFrontend::keyEvent>(ic->uuid(), key, true);
}

void testGroupedShuangpinCorrectionScope(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto firstUuid =
            frontend->call<ITestFrontend::createInputContext>(
                "grouped-correction-scope");
        auto *first = instance->inputContextManager().findByUUID(firstUuid);
        configureGroupedShuangpin(instance, first, "Xiaohe");

        const auto typeLetters = [frontend](InputContext *ic,
                                            std::string_view input,
                                            bool virtualKeys) {
            for (const char letter : input) {
                const Key key(static_cast<KeySym>(letter),
                              virtualKeys ? KeyStates{KeyState::Virtual}
                                          : KeyStates{});
                frontend->call<ITestFrontend::keyEvent>(ic->uuid(), key, false);
                frontend->call<ITestFrontend::keyEvent>(ic->uuid(), key, true);
            }
        };
        const auto expectMi = [](InputContext *ic, bool correction) {
            findCandidateOrDie(ic, "米");
            FCITX_ASSERT((findCandidate(ic, "你") >= 0) == correction);
        };

        // m and n are QWERTY neighbours but belong to different compact
        // groups. Thus "你" for mi can only come from neighbour correction.
        typeLetters(first, "mi", true);
        expectMi(first, true);
        first->reset();

        sendGroupedProtocol(frontend, first, 0x0200e101);
        sendGroupedInput(frontend, first, "mi");
        expectMi(first, false);
        first->reset();

        // A raw virtual key may leave the grouped parser without changing
        // the selected 18-key layout. Correction must remain suppressed.
        typeLetters(first, "mi", true);
        expectMi(first, false);
        first->reset();

        // Reapplying the saved preference must not restore compact correction
        // through a new shared profile or cached syllable matches.
        RawConfig config;
        config.setValueByPath("Fuzzy/Correction", "QWERTY");
        instance->inputMethodEngine(first)->setConfigForInputMethod(
            *instance->inputMethodEntry(first), config);
        sendGroupedInput(frontend, first, "mi");
        expectMi(first, false);
        first->reset();

        // Exact compact aliases continue to work even though correction is off.
        sendGroupedInput(frontend, first, "nihc");
        findCandidateOrDie(first, "你好");
        first->reset();

        sendGroupedProtocol(frontend, first, 0x0200e100);
        typeLetters(first, "mi", true);
        expectMi(first, true);
        first->reset();

        // Physical 26-key input temporarily takes over, then compact input
        // suppresses correction again without altering the saved preference.
        sendGroupedProtocol(frontend, first, 0x0200e101);
        typeLetters(first, "mi", false);
        expectMi(first, true);
        first->reset();
        sendGroupedInput(frontend, first, "mi");
        expectMi(first, false);
        first->reset();

        const auto secondUuid =
            frontend->call<ITestFrontend::createInputContext>(
                "ordinary-correction-scope");
        auto *second = instance->inputContextManager().findByUUID(secondUuid);
        instance->setCurrentInputMethod(second, "shuangpin", true);
        first->focusIn();
        second->focusIn();
        sendGroupedInput(frontend, first, "mi");
        expectMi(first, false);
        typeLetters(second, "mi", true);
        expectMi(second, true);
        expectMi(first, false);
        first->reset();
        second->reset();
    });
}

void stageCustomGroups(AddonInstance *frontend, InputContext *ic,
                       const std::vector<std::string> &groups) {
    sendGroupedProtocol(frontend, ic, 0x0200e200);
    for (const auto &group : groups) {
        for (const char letter : group) {
            sendGroupedProtocol(
                frontend, ic, 0x0200e210 + (letter == ';' ? 26 : letter - 'a'));
        }
        sendGroupedProtocol(frontend, ic, 0x0200e201);
    }
}

void configureCustomGroups(AddonInstance *frontend, InputContext *ic,
                           const std::vector<std::string> &groups) {
    stageCustomGroups(frontend, ic, groups);
    sendGroupedProtocol(frontend, ic, 0x0200e202);
    sendGroupedProtocol(frontend, ic, 0x0200e101);
}

void sendCustomGroupedInput(AddonInstance *frontend, InputContext *ic,
                            const std::vector<std::string> &groups,
                            std::string_view input) {
    for (const char letter : input) {
        if (letter == '\'') {
            frontend->call<ITestFrontend::keyEvent>(
                ic->uuid(), Key(FcitxKey_apostrophe, KeyState::Virtual), false);
            continue;
        }
        const auto group =
            std::ranges::find_if(groups, [letter](const auto &group) {
                return group.find(letter) != std::string::npos;
            });
        FCITX_ASSERT(group != groups.end());
        const char representative = group->front();
        sendGroupedProtocol(
            frontend, ic,
            0x0200e300 + (representative == ';' ? 26 : representative - 'a'));
    }
}

const std::vector<std::string> CustomRegroupedKeys = {
    "e",  "wq", "rt", "y",  "u", "io", "p", "a",  "sd",
    "fg", "h",  "jk", "l;", "z", "xc", "v", "bn", "m"};

void sendExactInput(AddonInstance *frontend, InputContext *ic,
                    std::string_view input) {
    sendGroupedProtocol(frontend, ic, 0x0200e101);
    for (char c : input) {
        sendGroupedProtocol(frontend, ic, 0x0200e500 + c - 'a');
    }
}

bool candidateAction(InputContext *ic, std::string_view word, int id,
                     bool trigger = false) {
    const auto list = ic->inputPanel().candidateList();
    const auto &candidate =
        list->toBulk()->candidateFromAll(findCandidateOrDie(ic, word));
    auto *actionable = list->toActionable();
    FCITX_ASSERT(actionable);
    const auto actions = actionable->candidateActions(candidate);
    const bool found = std::ranges::any_of(
        actions, [id](const auto &a) { return a.id() == id; });
    if (trigger) {
        FCITX_ASSERT(found) << word << " missing action " << id;
        actionable->triggerAction(candidate, id);
    }
    return found;
}

std::string candidateActionIcon(InputContext *ic, std::string_view word,
                                int id) {
    const auto list = ic->inputPanel().candidateList();
    const auto &candidate =
        list->toBulk()->candidateFromAll(findCandidateOrDie(ic, word));
    auto *actionable = list->toActionable();
    FCITX_ASSERT(actionable);
    for (const auto &action : actionable->candidateActions(candidate)) {
        if (action.id() == id) {
            return action.icon();
        }
    }
    return {};
}

void testGroupedShuangpinExactQuickPhrase(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-exact-quickphrase");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Sensitive);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        auto *state = ic->propertyAs<PinyinState>("pinyinState");
        sendExactInput(frontend, ic, "www");
        const auto originalCode = state->context_.userInput();
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("period"), false);
        FCITX_ASSERT(state->context_.empty());
        FCITX_ASSERT(ic->inputPanel().preedit().toString().find("www.") !=
                         std::string::npos ||
                     ic->inputPanel().clientPreedit().toString().find("www.") !=
                         std::string::npos);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
        FCITX_ASSERT(state->groupedInput_ &&
                     state->context_.userInput() == originalCode);
        ic->reset();
        // Even exact swipes stop being a shortcut after explicit confirmation.
        sendExactInput(frontend, ic, "ni");
        confirmGroupedSyllable(ic, "ni");
        const auto first = allCandidateTexts(ic).front();
        frontend->call<ITestFrontend::pushCommitExpectation>(first);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("at"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
        ic->reset();
        // The h and p groups are singletons, so the email trigger is safe.
        sendGroupedInput(frontend, ic, "hp");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("at"), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString().find("hp@") !=
                     std::string::npos);
        frontend->call<ITestFrontend::pushCommitExpectation>("hp@");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        // A trigger is part of QuickPhrase's 30-character buffer. Exercise
        // both real compact swipes and the ordinary keyboard, including the
        // original decoder bytes needed after backspace.
        const std::string code = "abcdefghijabcdefghijabcdefghi";
        const auto press = [&](KeySym sym) {
            const Key key(sym, KeyState::Virtual);
            FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(
                uuid, key, false));
            frontend->call<ITestFrontend::keyEvent>(uuid, key, true);
        };
        const auto checkCapacity = [&](bool compact, KeySym trigger) {
            ic->reset();
            if (compact) {
                sendExactInput(frontend, ic, code);
            } else {
                sendGroupedProtocol(frontend, ic, 0x0200e100);
                for (char c : code) {
                    press(static_cast<KeySym>(c));
                }
            }
            const auto original = state->context_.userInput();
            FCITX_ASSERT(original.size() == 29 &&
                         (original != code) == compact);
            const auto text = code + Key::keySymToUTF8(trigger);
            press(trigger);
            FCITX_ASSERT(state->context_.empty());
            FCITX_ASSERT(ic->inputPanel().preedit().toString() == text);
            press(FcitxKey_x);
            FCITX_ASSERT(ic->inputPanel().preedit().toString() == text);
            press(FcitxKey_BackSpace);
            FCITX_ASSERT(state->groupedInput_ == compact);
            FCITX_ASSERT(state->context_.userInput() == original);
            if (compact) {
                sendExactInput(frontend, ic, "j");
            } else {
                press(FcitxKey_j);
            }
            const auto raw = state->context_.userInput();
            FCITX_ASSERT(raw.size() == 30);
            const auto preedit = ic->inputPanel().preedit().toString();
            FCITX_ASSERT(!preedit.empty());
            press(trigger);
            FCITX_ASSERT(state->context_.userInput() == raw)
                << "compact=" << compact
                << " trigger=" << Key::keySymToUTF8(trigger);
            FCITX_ASSERT(ic->inputPanel().preedit().toString() == preedit);
            press(FcitxKey_BackSpace);
            FCITX_ASSERT(state->context_.userInput() == original);
            press(trigger);
            frontend->call<ITestFrontend::pushCommitExpectation>(text);
            press(FcitxKey_Return);
            FCITX_ASSERT(ic->inputPanel().empty());
        };
        for (bool compact : {false, true}) {
            checkCapacity(compact, FcitxKey_at);
            checkCapacity(compact, FcitxKey_slash);
        }
        // A multi-byte trigger takes one slot, just like an ASCII key.
        auto *engine = instance->inputMethodEngine(ic);
        const auto *entry = instance->inputMethodEntry(ic);
        RawConfig saved, config;
        engine->getConfigForInputMethod(*entry)->save(saved);
        config.setValueByPath("QuickPhraseTriggerRegex/0", "＠$");
        engine->setConfigForInputMethod(*entry, config);
        checkCapacity(true, Key::keySymFromUnicode(U'＠'));
        engine->setConfigForInputMethod(*entry, saved);
    });
}

void testGroupedShuangpinStrokeCandidates(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-stroke-candidates");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Sensitive);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        auto *helper = instance->addonManager().addon("pinyinhelper", true);
        FCITX_ASSERT(helper);
        for (const auto *code : {"hhh", "szhh"}) {
            const auto matches =
                helper->call<IPinyinHelper::lookupStroke>(code, 1);
            FCITX_ASSERT(!matches.empty());
            const auto &word = matches.front().first;
            sendGroupedProtocol(frontend, ic, 0x0200e100);
            for (char c : std::string_view(code)) {
                frontend->call<ITestFrontend::keyEvent>(
                    uuid, Key(static_cast<KeySym>(c)), false);
            }
            findCandidateOrDie(ic, word);
            ic->reset();
            sendGroupedInput(frontend, ic, code);
            // s shares a key with d. Only hhh consists of singleton taps.
            FCITX_ASSERT((findCandidate(ic, word) >= 0) ==
                         (std::string_view(code) == "hhh"));
            ic->reset();
            sendExactInput(frontend, ic, code);
            findCandidateOrDie(ic, word);
            FCITX_ASSERT(!candidateAction(ic, word, 1) &&
                         !candidateAction(ic, word, 2));
            frontend->call<ITestFrontend::pushCommitExpectation>(word);
            findAndSelectCandidate(ic, word);
            ic->reset();
        }
    });
}

void testGroupedShuangpinCustomPhraseBoundary(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "grouped-customphrase-boundary");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Sensitive);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        const auto pinned = [&](std::string_view word) {
            FCITX_ASSERT(findCandidateOrDie(ic, word) == 0) << word;
            FCITX_ASSERT(!candidateAction(ic, word, 1) &&
                         candidateAction(ic, word, 2))
                << word;
            FCITX_ASSERT(std::ranges::count(allCandidateTexts(ic), word) == 1);
        };
        sendGroupedInput(frontend, ic, "ni");
        FCITX_ASSERT(candidateAction(ic, "你", 0) &&
                     !candidateAction(ic, "你", 2));
        candidateAction(ic, "你", 1, true);
        pinned("你");
        ic->reset();
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("b"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        // A QWERTY correction may suggest 你 for bi. It must not be pinned.
        FCITX_ASSERT(findCandidate(ic, "你") != 0);
        ic->reset();
        sendExactInput(frontend, ic, "ni");
        FCITX_ASSERT(!candidateAction(ic, "你", 2));
        ic->reset();
        configureCustomGroups(frontend, ic, CustomRegroupedKeys);
        sendCustomGroupedInput(frontend, ic, CustomRegroupedKeys, "ni");
        FCITX_ASSERT(!candidateAction(ic, "你", 2));
        ic->reset();
        configureGroupedShuangpin(instance, ic, "MS");
        sendGroupedInput(frontend, ic, "ni");
        FCITX_ASSERT(!candidateAction(ic, "你", 2));
        ic->reset();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        sendGroupedInput(frontend, ic, "ni");
        pinned("你");
        confirmGroupedSyllable(ic, "bi");
        FCITX_ASSERT(findCandidate(ic, "你") < 0);
        ic->reset();
        sendGroupedInput(frontend, ic, "ni");
        candidateAction(ic, "你", 2, true);
        FCITX_ASSERT(!candidateAction(ic, "你", 2));
        ic->reset();
        for (bool exact : {false, true}) {
            const auto type = [&] {
                if (exact)
                    sendExactInput(frontend, ic, "ni");
                else
                    sendGroupedInput(frontend, ic, "ni");
            };
            type();
            const auto original = allCandidateTexts(ic);
            const std::string word = original.front() == "泥" ? "你" : "泥";
            FCITX_ASSERT(findCandidateOrDie(ic, word) > 0);
            candidateAction(ic, word, 1, true);
            pinned(word);
            FCITX_ASSERT(candidateAction(ic, word, 0));
            frontend->call<ITestFrontend::pushCommitExpectation>(word);
            findAndSelectCandidate(ic, word);
            FCITX_ASSERT(ic->inputPanel().empty());
            type();
            pinned(word);
            FCITX_ASSERT(candidateActionIcon(ic, word, 2) == "unpin-candidate");
            candidateAction(ic, word, 2, true);
            FCITX_ASSERT(allCandidateTexts(ic) == original);
            ic->reset();
            type();
            FCITX_ASSERT(allCandidateTexts(ic) == original);
            ic->reset();
        }
        // Both decoded readings of the same glyph share the same two
        // representatives. Confirming one must never pin the other.
        auto &context = ic->propertyAs<PinyinState>("pinyinState")->context_;
        auto *dict = context.ime()->dict();
        const auto fixture = dict->dictSize();
        dict->addEmptyDict();
        dict->addWord(fixture, "bi", "泥", 10.0F);
        sendGroupedInput(frontend, ic, "ni");
        confirmGroupedSyllable(ic, "ni");
        candidateAction(ic, "泥", 1, true);
        pinned("泥");
        ic->reset();
        sendGroupedInput(frontend, ic, "ni");
        confirmGroupedSyllable(ic, "bi");
        FCITX_ASSERT(candidateAction(ic, "泥", 1) &&
                     !candidateAction(ic, "泥", 2));
        ic->reset();
        sendGroupedInput(frontend, ic, "ni");
        confirmGroupedSyllable(ic, "ni");
        pinned("泥");
        candidateAction(ic, "泥", 2, true);
        ic->reset();
        dict->removeFrom(fixture);

        // Exercise the same actions on a hardware 26-key composition. The
        // compact lookup must not consult this ordinary user shortcut.
        const auto typeOrdinary = [&] {
            sendGroupedProtocol(frontend, ic, 0x0200e100);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        };
        typeOrdinary();
        const auto normalOrder = allCandidateTexts(ic);
        candidateAction(ic, "泥", 1, true);
        FCITX_ASSERT(findCandidateOrDie(ic, "泥") == 0 &&
                     candidateAction(ic, "泥", 2));
        ic->reset();
        sendGroupedInput(frontend, ic, "ni");
        FCITX_ASSERT(!candidateAction(ic, "泥", 2));
        ic->reset();
        typeOrdinary();
        FCITX_ASSERT(findCandidateOrDie(ic, "泥") == 0);
        FCITX_ASSERT(candidateActionIcon(ic, "泥", 2) == "unpin-candidate");
        candidateAction(ic, "泥", 2, true);
        FCITX_ASSERT(allCandidateTexts(ic) == normalOrder);
        ic->reset();

        // A symbol pinned as a standalone phrase must not also appear as
        // a child of 或. Confirming a syllable hides literal pins and actions.
        sendGroupedInput(frontend, ic, "hi");
        candidateAction(ic, "∨", 1, true);
        pinned("∨");
        confirmGroupedSyllable(ic, "huo");
        FCITX_ASSERT(!candidateAction(ic, "∨", 1) &&
                     !candidateAction(ic, "∨", 2));
        ic->reset();
        sendGroupedInput(frontend, ic, "hi");
        candidateAction(ic, "∨", 2, true);
        FCITX_ASSERT(std::ranges::count(allCandidateTexts(ic), "∨") == 1);
        ic->reset();
        sendGroupedInput(frontend, ic, "nihc");
        FCITX_ASSERT(!candidateAction(ic, "你", 1) &&
                     !candidateAction(ic, "你", 2));
        candidateAction(ic, "你好", 1, true);
        pinned("你好");
        confirmGroupedSyllable(ic, "bi");
        FCITX_ASSERT(findCandidate(ic, "你好") < 0);
        ic->reset();
        sendGroupedInput(frontend, ic, "nihc");
        candidateAction(ic, "你好", 2, true);
        ic->reset();
    });
}

void testCustomGroupedShuangpinLayouts(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const std::vector<std::vector<std::string>> layouts = {
            CustomRegroupedKeys,
            {"q", "w", "e", "rt", "y", "u", "io", "p", "a", "sd", "fg", "h",
             "jk", "l;", "z", "xc", "v", "bn", "m"},
            {"q", "we", "rt", "yu", "io", "p", "a", "sd", "fg", "h", "jk", "l;",
             "z", "xc", "v", "bn", "m"},
        };
        for (const auto &[profile, code] :
             {std::pair{"Xiaohe", "nihc"}, std::pair{"MS", "nihk"},
              std::pair{"Ziranma", "nihk"}}) {
            for (const auto &groups : layouts) {
                const auto uuid =
                    frontend->call<ITestFrontend::createInputContext>(
                        "custom-grouped-layout");
                auto *ic = instance->inputContextManager().findByUUID(uuid);
                ic->setCapabilityFlags(CapabilityFlag::Preedit);
                configureGroupedShuangpin(instance, ic, profile);
                configureCustomGroups(frontend, ic, groups);
                sendCustomGroupedInput(frontend, ic, groups, code);
                const auto expected =
                    std::string("ni ") + std::string(code + 2);
                FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() ==
                             expected);
                frontend->call<ITestFrontend::pushCommitExpectation>("你好");
                findAndSelectCandidate(ic, "你好");

                sendCustomGroupedInput(frontend, ic, groups, "q");
                frontend->call<ITestFrontend::pushCommitExpectation>(
                    ic->inputPanel().clientPreedit().toString());
                frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"),
                                                        false);
            }
        }
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "custom-grouped-without-semicolon");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        const std::vector<std::string> oneGroup = {
            "abcdefghijklmnopqrstuvwxyz"};
        configureCustomGroups(frontend, ic, oneGroup);
        sendCustomGroupedInput(frontend, ic, oneGroup, "e");
        frontend->call<ITestFrontend::pushCommitExpectation>(
            ic->inputPanel().preedit().toString());
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);
    });
}

void testCustomGroupedShuangpinAtomicConfig(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "custom-grouped-atomic-config");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        sendGroupedInput(frontend, ic, "nihc");
        const auto oldPreedit = ic->inputPanel().preedit().toString();
        stageCustomGroups(frontend, ic, CustomRegroupedKeys);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == oldPreedit);
        const auto sentence =
            ic->inputPanel().candidateList()->candidate(0).text().toString();
        sendGroupedProtocol(frontend, ic, 0x0200e202);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == oldPreedit);
        frontend->call<ITestFrontend::pushCommitExpectation>(sentence);
        sendGroupedProtocol(frontend, ic, 0x0200e101);
        FCITX_ASSERT(ic->inputPanel().preedit().empty());

        sendCustomGroupedInput(frontend, ic, CustomRegroupedKeys, "nihc");
        const auto customPreedit = ic->inputPanel().preedit().toString();
        auto reordered = CustomRegroupedKeys;
        std::ranges::reverse(reordered);
        configureCustomGroups(frontend, ic, reordered);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);

        auto invalid = CustomRegroupedKeys;
        invalid[1] += 'q';
        configureCustomGroups(frontend, ic, invalid);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);
        invalid = CustomRegroupedKeys;
        invalid[0] = "w";
        configureCustomGroups(frontend, ic, invalid);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);
        invalid = CustomRegroupedKeys;
        invalid.erase(invalid.begin());
        configureCustomGroups(frontend, ic, invalid);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);
        configureCustomGroups(frontend, ic, {});
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);

        sendGroupedProtocol(frontend, ic, 0x0200e200);
        sendGroupedProtocol(frontend, ic, 0x0200e210);
        sendGroupedProtocol(frontend, ic,
                            0x0200e202); // Missing group delimiter.
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);
        sendGroupedProtocol(frontend, ic, 0x0200e200);
        sendGroupedProtocol(frontend, ic,
                            0x0200e2ff); // Invalid config payload.
        sendGroupedProtocol(frontend, ic, 0x0200e202);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);

        // Q is a member of WQ, but cannot independently identify that key.
        sendGroupedProtocol(frontend, ic, 0x0200e300 + ('q' - 'a'));
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == customPreedit);
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(ic, "你好");

        stageCustomGroups(frontend, ic, CustomRegroupedKeys);
        ic->reset();
        sendGroupedProtocol(frontend, ic, 0x0200e202);
        sendCustomGroupedInput(frontend, ic, CustomRegroupedKeys, "q");
        frontend->call<ITestFrontend::pushCommitExpectation>("w");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        // Legacy indexed key presses still select the original partition.
        sendGroupedInput(frontend, ic, "q");
        frontend->call<ITestFrontend::pushCommitExpectation>("q");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("Return"), false);

        configureCustomGroups(frontend, ic, CustomRegroupedKeys);
        sendGroupedInput(frontend, ic, "nihc");
        const auto legacyPreedit = ic->inputPanel().preedit().toString();
        sendGroupedProtocol(frontend, ic, 0x0200e101);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == legacyPreedit);
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(ic, "你好");
    });
}

void testCustomGroupedShuangpinSyllableActions(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "custom-grouped-syllable-actions");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Preedit);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        configureCustomGroups(frontend, ic, CustomRegroupedKeys);
        sendCustomGroupedInput(frontend, ic, CustomRegroupedKeys, "nihc");
        confirmGroupedSyllable(ic, "bi");
        confirmGroupedSyllable(ic, "hua");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "bi hx");
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni hc");
        confirmGroupedSyllable(ic, "ni");
        confirmGroupedSyllable(ic, "hao");
        frontend->call<ITestFrontend::pushCommitExpectation>("你好");
        findAndSelectCandidate(ic, "你好");
    });
}

void testCustomShuangpinRawCodeIsNotFullPinyin(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "custom-raw-code-is-not-full-pinyin");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlags{});
        // Activation reapplies the configured profile. Focus before installing
        // the test mapping so the first key does not overwrite it.
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        auto *state = ic->propertyAs<PinyinState>("pinyinState");
        auto *ime = state->context_.ime();
        const auto previousProfile = ime->shuangpinProfile();
        std::istringstream scheme("ba=ni\nni=mi\n");
        ime->setShuangpinProfile(
            std::make_shared<libime::ShuangpinProfile>(scheme));
        std::vector<std::string> groups;
        for (char letter = 'a'; letter <= 'z'; ++letter) {
            if (letter != 'm') {
                groups.push_back(letter == 'n' ? "nm" : std::string(1, letter));
            }
        }
        configureCustomGroups(frontend, ic, groups);
        auto *dict = ime->dict();
        const auto previousCost =
            dict->lookupWord(libime::PinyinDictionary::UserDict, "ba", "把");
        // Bind the displayed source spelling to ba independent of model data.
        dict->addWord(libime::PinyinDictionary::UserDict, "ba", "把", 100.0f);
        sendCustomGroupedInput(frontend, ic, groups, "ni");
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "ni");
        auto *addon = instance->addonManager().addon("pinyin");
        const auto actions =
            addon->call<IPinyinEngine::preeditSyllableActions>(ic);
        const auto alternative = std::ranges::find_if(
            actions, [](const auto &a) { return a.text() == "ni"; });
        FCITX_ASSERT(alternative != actions.end());
        const auto equivalent = std::ranges::find_if(
            actions, [](const auto &a) { return a.text() == "ba"; });
        FCITX_ASSERT(equivalent != actions.end());
        const auto equivalentId = equivalent->id();
        ic->inputPanel().candidateList()->toTabbed()->triggerTabAction(
            equivalentId);
        FCITX_ASSERT(state->context_.syllableSelected(0, 2));
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
        FCITX_ASSERT(!state->context_.syllableSelected(0, 2));
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "ni");
        const auto restoredActions =
            addon->call<IPinyinEngine::preeditSyllableActions>(ic);
        const auto restoredAlternative = std::ranges::find_if(
            restoredActions, [](const auto &a) { return a.text() == "ni"; });
        FCITX_ASSERT(restoredAlternative != restoredActions.end());
        ic->inputPanel().candidateList()->toTabbed()->triggerTabAction(
            restoredAlternative->id());
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "mi");
        ic->reset();

        // The same input has candidates but no syllable strip when the
        // client renders the preedit instead of the input panel.
        ic->setCapabilityFlags(CapabilityFlag::Preedit);
        sendCustomGroupedInput(frontend, ic, groups, "ni");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "ni");
        FCITX_ASSERT(ic->inputPanel().preedit().empty());
        FCITX_ASSERT(ic->inputPanel().candidateList() &&
                     !ic->inputPanel().candidateList()->empty());
        FCITX_ASSERT(
            addon->call<IPinyinEngine::preeditSyllableActions>(ic).empty());
        ic->reset();
        if (previousCost) {
            dict->addWord(libime::PinyinDictionary::UserDict, "ba", "把",
                          *previousCost);
        } else {
            dict->removeWord(libime::PinyinDictionary::UserDict, "ba", "把");
        }
        ime->setShuangpinProfile(previousProfile);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
    });
}

void testUnmappedShuangpinConfirmation(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "unmapped-shuangpin-confirmation");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        auto &context = ic->propertyAs<PinyinState>("pinyinState")->context_;
        auto *ime = context.ime();
        const auto profile = ime->shuangpinProfile();
        const auto flags = ime->fuzzyFlags();
        std::istringstream scheme("=*\nai=d\n");
        ime->setShuangpinProfile(
            std::make_shared<libime::ShuangpinProfile>(scheme));
        ime->setFuzzyFlags(libime::PinyinFuzzyFlag::Z_ZH);
        for (const bool inEditor : {false, true}) {
            ic->setCapabilityFlags(inEditor ? CapabilityFlags(CapabilityFlag::Preedit)
                                            : CapabilityFlags{});
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("z"), false);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("d"), false);
            confirmGroupedSyllable(ic, "zhai");
            FCITX_ASSERT(context.syllableSelected(0, 2));
            FCITX_ASSERT(context.userInput() == "zd");
            const auto &panel = ic->inputPanel();
            if (inEditor) {
                // The editor can finish composition verbatim on cursor exit.
                FCITX_ASSERT(panel.clientPreedit().toString() == "zd")
                    << panel.clientPreedit().toString();
                FCITX_ASSERT(panel.clientPreedit().cursor() == 2);
            } else {
                FCITX_ASSERT(panel.preedit().toString() == "zd✓");
            }
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
            FCITX_ASSERT(!context.syllableSelected(0, 2));
            FCITX_ASSERT(context.userInput() == "zd");
            ic->reset();
        }
        ime->setFuzzyFlags(flags);
        ime->setShuangpinProfile(profile);
    });
}

void testPolyphonicPhraseReadings(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "polyphonic-phrase-readings");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Sensitive);
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        auto &context = ic->propertyAs<PinyinState>("pinyinState")->context_;
        auto *dict = context.ime()->dict();
        // Force both single-character paths into the decoder even when
        // the language model would normally prune the wrong reading.
        const auto fixture = dict->dictSize();
        dict->addEmptyDict();
        for (const auto &[py, word] : {std::pair{"chang", "长"},
                                       {"zhang", "长"},
                                       {"da", "大"},
                                       {"cheng", "城"}}) {
            dict->addWord(fixture, py, word, 40.0F);
        }
        for (const auto mode : {"26", "18", "pinyin"}) {
            const bool full = std::string_view(mode) == "pinyin";
            const bool grouped = std::string_view(mode) == "18";
            ic->reset();
            instance->setCurrentInputMethod(ic, full ? "pinyin" : "shuangpin",
                                            true);
            RawConfig config;
            config.setValueByPath("PartialSpLength", "2");
            config.setValueByPath("Fuzzy/Correction", "None");
            instance->inputMethodEngine(ic)->setConfigForInputMethod(
                *instance->inputMethodEntry(ic), config);
            const auto check = [&](std::string_view input,
                                   std::string_view word,
                                   std::string_view reading, bool visible) {
                ic->reset();
                if (grouped) {
                    sendGroupedInput(frontend, ic, input);
                } else {
                    for (char key : input) {
                        frontend->call<ITestFrontend::keyEvent>(
                            uuid, Key(static_cast<KeySym>(key)), false);
                    }
                }
                const auto &raw = context.candidatesToCursor();
                std::string rawReadings;
                for (const auto &item : raw) {
                    if (item.toString() == word) {
                        if (!rawReadings.empty()) {
                            rawReadings += ", ";
                        }
                        rawReadings += context.candidateFullPinyin(item);
                    }
                }
                const bool hasReading = std::ranges::any_of(
                    raw, [&](const auto &item) {
                        return item.toString() == word &&
                               context.candidateFullPinyin(item) == reading;
                    });
                FCITX_ASSERT(hasReading)
                    << mode << " " << input << " missing raw " << reading
                    << " candidates=" << rawReadings;
                const auto index = findCandidate(ic, word);
                FCITX_ASSERT((index >= 0) == visible)
                    << mode << " " << input << " " << word;
                if (!visible) {
                    return;
                }

                // The engine clears the selected reading after committing.
                // Observe the actual displayed choice before that happens.
                std::string selected;
                ScopedConnection onCommit =
                    instance->connect<Instance::CommitFilter>(
                        [&](InputContext *source, std::string &) {
                            if (source == ic) {
                                selected = context.selectedFullPinyin();
                            }
                        });
                frontend->call<ITestFrontend::pushCommitExpectation>(
                    std::string(word));
                ic->inputPanel()
                    .candidateList()
                    ->toBulk()
                    ->candidateFromAll(index)
                    .select(ic);
                FCITX_ASSERT(selected == reading)
                    << mode << " " << input << " " << word << " " << selected;
            };
            check(full ? "chang" : "ih", "长", "chang", true);
            check(full ? "zhang" : "vh", "长", "zhang", true);
            check(full ? "changda" : "ihda", "长大", "chang'da", false);
            check(full ? "zhangcheng" : "vhig", "长城", "zhang'cheng", false);
            check(full ? "changd" : "ihd", "长大", "chang'da", false);
            check(full ? "zhangch" : "vhi", "长城", "zhang'cheng", false);
            check(full ? "chda" : "ida", "长大", "chang'da", false);
            check(full ? "zhcheng" : "v'ig", "长城", "zhang'cheng", false);
            check(full ? "chd" : "id", "长大", "chang'da", false);
            check(full ? "zhch" : "vi", "长城", "zhang'cheng", false);
            check(full ? "zhangda" : "vhda", "长大", "zhang'da", true);
            check(full ? "changcheng" : "ihig", "长城", "chang'cheng", true);

            if (full) {
                check("changjiangzhang", "长江长", "chang'jiang'zhang",
                      false);
                check("changjiangchang", "长江长", "chang'jiang'chang",
                      true);
            }

            const auto phraseFixture = dict->dictSize();
            dict->addEmptyDict();
            dict->addWord(phraseFixture, "dian'ying", "电影", 40.0F);

            // The decoder joins 长 and 电影. Only the shorter 长电 has a
            // system reading, and the boundary can include a separator.
            check(full ? "zhangdianying" : "vhdmyk", "长电影",
                  "zhang'dian'ying", false);
            check(full ? "zhang'dian'ying" : "vh'dm'yk", "长电影",
                  "zhang'dian'ying", false);
            check(full ? "changdianying" : "ihdmyk", "长电影",
                  "chang'dian'ying", true);
            dict->removeFrom(phraseFixture);

            const auto longPhraseFixture = dict->dictSize();
            dict->addEmptyDict();
            dict->addWord(longPhraseFixture, "chang'da'yi", "长大衣", 40.0F);
            // An exact longer phrase entry takes precedence over 长大的 prefix.
            check(full ? "changdayi" : "ihdayi", "长大衣", "chang'da'yi", true);
            dict->removeFrom(longPhraseFixture);

            // The final of h is unspecified, while hu explicitly rules out he.
            ic->reset();
            const auto sameInitial = dict->dictSize();
            dict->addEmptyDict();
            dict->addWord(sameInitial, "hu", "和", 40.0F);
            dict->addWord(sameInitial, "hao", "好", 40.0F);
            check(full ? "h'hao" : "h'hc", "和好", "hu'hao", true);
            check(full ? "huhao" : "huhc", "和好", "hu'hao", false);
            ic->reset();
            dict->removeFrom(sameInitial);
        }
        ic->reset();
        dict->removeFrom(fixture);
        configureGroupedShuangpin(instance, ic, "Xiaohe");
    });
}

void testShuangpinAbbreviatedPreeditIsNotACompleteCode(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "shuangpin-abbreviated-preedit-boundaries");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlags{});
        ic->focusIn();
        configureGroupedShuangpin(instance, ic, "Xiaohe");
        auto *state = ic->propertyAs<PinyinState>("pinyinState");
        auto *dict = state->context_.ime()->dict();
        const auto previousCost = dict->lookupWord(
            libime::PinyinDictionary::UserDict, "bu'dui", "不对");
        // Force the decoder to show two initials independently of model data.
        dict->addWord(libime::PinyinDictionary::UserDict, "bu'dui", "不对",
                      100.0f);
        auto *addon = instance->addonManager().addon("pinyin");
        for (const bool fullPinyin : {false, true}) {
            RawConfig config;
            config.setValueByPath("PartialSpLength", "2");
            config.setValueByPath("Fuzzy/Correction", "None");
            config.setValueByPath("PinyinInPreedit",
                                  fullPinyin ? "True" : "False");
            instance->inputMethodEngine(ic)->setConfigForInputMethod(
                *instance->inputMethodEntry(ic), config);
            ic->reset();
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("b"), false);
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("d"), false);
            FCITX_ASSERT(ic->inputPanel().preedit().toString() == "b d");
            const auto highlight = [&](std::string_view word,
                                       std::string_view expected) {
                const auto index = findCandidateOrDie(ic, word);
                ic->inputPanel()
                    .candidateList()
                    ->toBulkCursor()
                    ->setGlobalCursorIndex(index);
                addon->call<IPinyinEngine::refreshCandidatePreedit>(ic);
                const auto &shown = ic->inputPanel().preedit();
                FCITX_ASSERT(shown.toString() == expected)
                    << word << " " << shown.toString();
                FCITX_ASSERT(shown.cursor() ==
                             static_cast<int>(expected.size()));
            };
            highlight("白", fullPinyin ? "bai" : "bd");
            highlight("不对", "b d");
            const auto actions =
                addon->call<IPinyinEngine::preeditSyllableActions>(ic);
            const auto bai = std::ranges::find_if(
                actions, [](const auto &action) { return action.text() == "bai"; });
            FCITX_ASSERT(bai != actions.end());
            FCITX_ASSERT(!bai->isCheckable());
            ic->inputPanel().candidateList()->toTabbed()->triggerTabAction(
                bai->id());
            FCITX_ASSERT(state->context_.syllableSelected(0, 2));
            FCITX_ASSERT(ic->inputPanel().preedit().toString() ==
                         (fullPinyin ? "bai" : "bd"));
            FCITX_ASSERT(state->context_.userInput() == "bd");
            frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"),
                                                    false);
            FCITX_ASSERT(!state->context_.syllableSelected(0, 2));
            FCITX_ASSERT(state->context_.userInput() == "bd");
            FCITX_ASSERT(ic->inputPanel().preedit().toString() == "b d");
        }

        RawConfig complete;
        complete.setValueByPath("PartialSpLength", "0");
        complete.setValueByPath("PinyinInPreedit", "False");
        instance->inputMethodEngine(ic)->setConfigForInputMethod(
            *instance->inputMethodEntry(ic), complete);
        ic->reset();
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("b"), false);
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("d"), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "bd");
        const auto actions =
            addon->call<IPinyinEngine::preeditSyllableActions>(ic);
        const auto bai = std::ranges::find_if(
            actions, [](const auto &action) { return action.text() == "bai"; });
        FCITX_ASSERT(bai != actions.end());
        ic->inputPanel().candidateList()->toTabbed()->triggerTabAction(
            bai->id());
        FCITX_ASSERT(state->context_.syllableSelected(0, 2));
        frontend->call<ITestFrontend::keyEvent>(uuid, Key("BackSpace"), false);
        FCITX_ASSERT(!state->context_.syllableSelected(0, 2));
        FCITX_ASSERT(state->context_.userInput() == "bd");
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "bd");
        ic->reset();
        if (previousCost) {
            dict->addWord(libime::PinyinDictionary::UserDict, "bu'dui",
                          "不对", *previousCost);
        } else {
            dict->removeWord(libime::PinyinDictionary::UserDict, "bu'dui",
                             "不对");
        }
        configureGroupedShuangpin(instance, ic, "Xiaohe");
    });
}

void testCustomGroupedShuangpinSemicolonAndIsolation(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto firstUuid =
            frontend->call<ITestFrontend::createInputContext>(
                "custom-grouped-context-1");
        const auto secondUuid =
            frontend->call<ITestFrontend::createInputContext>(
                "custom-grouped-context-2");
        auto *first = instance->inputContextManager().findByUUID(firstUuid);
        auto *second = instance->inputContextManager().findByUUID(secondUuid);
        configureGroupedShuangpin(instance, first, "MS");
        configureGroupedShuangpin(instance, second, "MS");
        std::vector<std::string> singles;
        for (char letter = 'a'; letter <= 'z'; ++letter) {
            singles.emplace_back(1, letter);
        }
        configureCustomGroups(frontend, first, CustomRegroupedKeys);
        sendCustomGroupedInput(frontend, first, CustomRegroupedKeys, "q");
        const auto preedit = first->inputPanel().preedit().toString();
        configureCustomGroups(frontend, first, singles); // MS requires ';'.
        FCITX_ASSERT(first->inputPanel().preedit().toString() == preedit);
        frontend->call<ITestFrontend::pushCommitExpectation>("w");
        frontend->call<ITestFrontend::keyEvent>(firstUuid, Key("Return"),
                                                false);
        singles.emplace_back(";");
        configureCustomGroups(frontend, first, singles);
        configureCustomGroups(frontend, second, CustomRegroupedKeys);
        first->focusIn();
        second->focusIn();
        sendCustomGroupedInput(frontend, first, singles, "y;");
        frontend->call<ITestFrontend::pushCommitExpectation>("应");
        findAndSelectCandidate(first, "应");
        sendCustomGroupedInput(frontend, first, singles, "q");
        frontend->call<ITestFrontend::pushCommitExpectation>("q");
        frontend->call<ITestFrontend::keyEvent>(firstUuid, Key("Return"),
                                                false);
        sendCustomGroupedInput(frontend, second, CustomRegroupedKeys, "q");
        frontend->call<ITestFrontend::pushCommitExpectation>("w");
        frontend->call<ITestFrontend::keyEvent>(secondUuid, Key("Return"),
                                                false);

        const auto thirdUuid =
            frontend->call<ITestFrontend::createInputContext>(
                "custom-grouped-profile-change");
        auto *third = instance->inputContextManager().findByUUID(thirdUuid);
        configureGroupedShuangpin(instance, third, "Xiaohe");
        singles.pop_back(); // A valid Xiaohe partition may omit ';'.
        configureCustomGroups(frontend, third, singles);
        sendCustomGroupedInput(frontend, third, singles, "e");
        frontend->call<ITestFrontend::pushCommitExpectation>("e");
        frontend->call<ITestFrontend::keyEvent>(thirdUuid, Key("Return"),
                                                false);
        RawConfig changedProfile;
        changedProfile.setValueByPath("ShuangpinProfile", "MS");
        instance->inputMethodEngine(third)->setConfigForInputMethod(
            *instance->inputMethodEntry(third), changedProfile);
        sendGroupedProtocol(frontend, third, 0x0200e300 + ('n' - 'a'));
        FCITX_ASSERT(third->inputPanel().preedit().empty());
        FCITX_ASSERT(!third->inputPanel().candidateList());
        sendGroupedProtocol(frontend, third, 0x0200e300 + ('w' - 'a'));
        frontend->call<ITestFrontend::pushCommitExpectation>("w");
        frontend->call<ITestFrontend::keyEvent>(thirdUuid, Key("Return"),
                                                false);
        changedProfile.setValueByPath("ShuangpinProfile", "Xiaohe");
        instance->inputMethodEngine(third)->setConfigForInputMethod(
            *instance->inputMethodEntry(third), changedProfile);
        sendGroupedProtocol(frontend, third, 0x0200e300 + ('w' - 'a'));
        frontend->call<ITestFrontend::pushCommitExpectation>("w");
        frontend->call<ITestFrontend::keyEvent>(thirdUuid, Key("Return"),
                                                false);
    });
}

enum class CandidateShape { Character, Word, Symbol, Other };

// Tell candidates apart by their text alone, as a user would see them.
CandidateShape candidateShape(const std::string &text) {
    size_t length = 0;
    bool readable = true;
    bool symbol = true;
    for (const uint32_t c : utf8::MakeUTF8CharRange(text)) {
        const bool han = (c >= 0x3400 && c <= 0x9fff) ||
                         (c >= 0xf900 && c <= 0xfaff) ||
                         (c >= 0x20000 && c <= 0x3ffff);
        const bool letter =
            c < 0x80 && (charutils::islower(static_cast<char>(c)) ||
                         charutils::isupper(static_cast<char>(c)));
        readable = readable && (han || letter);
        symbol = symbol && c >= 0x80 && !han;
        length++;
    }
    if (length == 0) {
        return CandidateShape::Other;
    }
    if (readable) {
        return length == 1 ? CandidateShape::Character : CandidateShape::Word;
    }
    return symbol ? CandidateShape::Symbol : CandidateShape::Other;
}

std::vector<std::string> allCandidateTexts(InputContext *ic) {
    std::vector<std::string> texts;
    auto candidateList = ic->inputPanel().candidateList();
    FCITX_ASSERT(candidateList);
    auto *bulk = candidateList->toBulk();
    for (int i = 0; i < bulk->totalSize(); i++) {
        texts.push_back(bulk->candidateFromAll(i).text().toString());
    }
    return texts;
}

#if defined(__ANDROID__) && defined(FCITX_HAS_LUA)
// Stand in for Android's restricted imeapi loader, including duplicate results
// from the original Chinese trigger and a third-party candidate callback.
class LuaAddon : public AddonInstance {
public:
    std::string lastCode;
    RawConfig invokeLuaFunction(InputContext *, const std::string &name,
                                const RawConfig &arg) {
        RawConfig result;
        if (name == "androidCodeTrigger") {
            lastCode = arg.value();
            if (lastCode == "orq" || lastCode == "osj" || lastCode == "ots" ||
                lastCode == "ni" || lastCode == "hao" || lastCode == "irq" ||
                lastCode == "wsm") {
                result["Length"] = "4";
                result["0"] = "date-1";
                result["1"] = "date-2";
                result["2"] = "date-1";
                result["3"] = "date-3";
            }
        } else if (name == "candidateTrigger" && arg.value() == "你") {
            result["Length"] = "2";
            result["0"] = "date-2";
            result["1"] = "other-plugin";
        }
        return result;
    }
    FCITX_ADDON_EXPORT_FUNCTION(LuaAddon, invokeLuaFunction);
};

struct LuaFactory : AddonFactory {
    AddonInstance *create(AddonManager *) override { return new LuaAddon; }
};

void testLuaCodeTrigger(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        auto *addon = instance->addonManager().addon("pinyin");
        auto *lua = static_cast<LuaAddon *>(instance->addonManager().addon("imeapi"));
        FCITX_ASSERT(lua);
        const auto uuid = frontend->call<ITestFrontend::createInputContext>("lua-code");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Preedit);
        auto *state = ic->propertyAs<PinyinState>("pinyinState");
        const auto key = [&](KeySym sym) {
            frontend->call<ITestFrontend::keyEvent>(uuid, Key(sym), false);
        };
        const auto type = [&](std::string_view text) {
            for (const char ch : text) key(static_cast<KeySym>(ch));
        };
        const auto swipe = [&](std::string_view text) {
            for (const char ch : text) {
                sendGroupedProtocol(frontend, ic, 0x0200e500 + (ch - 'a'));
            }
        };
        const auto checkFront = [&] {
            const auto list = ic->inputPanel().candidateList();
            FCITX_ASSERT(list && list->size() >= 3);
            const auto texts = allCandidateTexts(ic);
            for (int i = 0; i < 3; ++i) {
                const auto text = "date-" + std::to_string(i + 1);
                FCITX_ASSERT(texts[i] == text && std::ranges::count(texts, text) == 1);
                FCITX_ASSERT(list->candidate(i).text().toString() == text);
                FCITX_ASSERT(addon->call<IPinyinEngine::candidateIsLua>(&list->candidate(i)));
            }
        };
        const auto checkAbsent = [&] {
            FCITX_ASSERT(!ic->inputPanel().candidateList() || findCandidate(ic, "date-1") < 0);
        };
        for (const std::string_view profile : {"", "Xiaohe", "MS"}) {
            if (profile.empty()) instance->setCurrentInputMethod(ic, "pinyin", true);
            else configureGroupedShuangpin(instance, ic, profile);
            for (const auto *code : {"orq", "osj", "ots", "ni"}) {
                type(code);
                FCITX_ASSERT(lua->lastCode == code)
                    << profile << " expected=" << code << " got=" << lua->lastCode;
                checkFront();
                if (std::string_view(code) == "ni") {
                    FCITX_ASSERT(findCandidate(ic, "你") >= 3);
                    FCITX_ASSERT(findCandidate(ic, "other-plugin") > 3);
                }
                key(FcitxKey_x);
                checkAbsent();
                key(FcitxKey_Left);
                checkAbsent();
                key(FcitxKey_End);
                key(FcitxKey_BackSpace);
                checkFront();
                frontend->call<ITestFrontend::pushCommitExpectation>("date-2");
                findAndSelectCandidate(ic, "date-2");
                FCITX_ASSERT(state->context_.empty() && ic->inputPanel().clientPreedit().empty());
                FCITX_ASSERT(!ic->inputPanel().candidateList());
            }
            for (const auto *text : {"or", "xorq", "o'rq", "oRq"}) {
                type(text);
                checkAbsent();
                ic->reset();
            }
            if (profile.empty()) {
                type("nihao");
                findAndSelectCandidate(ic, "你");
                checkAbsent();
            } else {
                type("wsm");
                checkFront();
                ic->reset();
                lua->lastCode.clear();
                sendGroupedInput(frontend, ic, "orq");
                FCITX_ASSERT(lua->lastCode.empty());
                checkAbsent();
                ic->reset();
                lua->lastCode.clear();
                swipe("or");
                sendGroupedInput(frontend, ic, "q");
                FCITX_ASSERT(lua->lastCode == "orq") << lua->lastCode;
                checkFront();
                frontend->call<ITestFrontend::pushCommitExpectation>("date-1");
                findAndSelectCandidate(ic, "date-1");
                FCITX_ASSERT(state->context_.empty());
                FCITX_ASSERT(!ic->inputPanel().candidateList());
                // Reset clears the composition, but the compact layout stays
                // active until the frontend explicitly switches back to 26 keys.
                ic->reset();
                sendGroupedProtocol(frontend, ic, 0x0200e100);
                FCITX_ASSERT(!state->compactLayout_ && !state->groupedInput_);
            }
            ic->reset();
        }
    });
}
#endif

bool hasAdjacentSymbols(const std::vector<std::string> &texts) {
    for (size_t i = 1; i < texts.size(); i++) {
        if (candidateShape(texts[i - 1]) == CandidateShape::Symbol &&
            candidateShape(texts[i]) == CandidateShape::Symbol) {
            return true;
        }
    }
    return false;
}

void testTwoKeyShuangpinBalance(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid = testfrontend->call<ITestFrontend::createInputContext>(
            "two-key-balance");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        if (!ic) {
            FCITX_FATAL() << "Missing two-key balance input context";
            return;
        }
        instance->setCurrentInputMethod(ic, "shuangpin", true);
        // Abbreviations from two keys on are what floods a syllable with
        // words. The defaults are restored at the end for the other tests.
        const auto configure = [instance, ic](bool twoKeyAbbreviation) {
            RawConfig config;
            config.setValueByPath("ShuangpinProfile", "Xiaohe");
            config.setValueByPath("Prediction", "False");
            config.setValueByPath("SymbolsEnabled", "True");
            config.setValueByPath("FoldSymbolCandidates", "True");
            config.setValueByPath("PageSize", twoKeyAbbreviation ? "5" : "7");
            config.setValueByPath("PartialSpLength",
                                  twoKeyAbbreviation ? "2" : "0");
            config.setValueByPath("Fuzzy/NG_GN", "True");
            config.setValueByPath("CompactTypoDefaultApplied", "True");
            config.setValueByPath("Fuzzy/Correction", "QWERTY");
            instance->inputMethodEngine(ic)->setConfigForInputMethod(
                *instance->inputMethodEntry(ic), config);
            ic->reset();
        };
        const auto type = [testfrontend, uuid](std::string_view keys) {
            for (const char key : keys) {
                testfrontend->call<ITestFrontend::keyEvent>(
                    uuid, Key(static_cast<KeySym>(key)), false);
            }
        };

        // Pages may expose sparse native indices. Every object must remain
        // selectable exactly once, including deferred and low-ranked items.
        constexpr size_t frontSize = 5;
        const auto verifyPage = [ic](bool expectAbbreviation) {
            auto list = ic->inputPanel().candidateList();
            auto *bulk = list ? list->toBulk() : nullptr;
            auto *pages = list ? list->toPageable() : nullptr;
            if (!bulk || !pages) {
                FCITX_FATAL() << "Expected a bulk, pageable candidate list";
                return std::vector<std::string>{};
            }
            pages->setPage(0);
            std::vector<std::string> front;
            int next = 0;
            bool abbreviation = false;
            for (int index = 0; index < bulk->totalSize(); ++index) {
                const auto &word = bulk->candidateFromAll(index);
                abbreviation |= word.isAbbreviation();
                if (word.isDeferredFallback() || next >= list->size()) continue;
                if (word.sourceCandidate() && word.sourceCandidate()->isDeferredFallback()) continue;
                FCITX_ASSERT(&list->candidate(next++) == &word);
                front.push_back(word.text().toString());
            }
            FCITX_ASSERT(next == list->size());
            if (expectAbbreviation) FCITX_ASSERT(abbreviation) << front;
            std::unordered_set<const CandidateWord *> seen;
            for (int page = 0; page < pages->totalPages(); ++page) {
                pages->setPage(page);
                for (int index = 0; index < list->size(); ++index)
                    FCITX_ASSERT(seen.insert(&list->candidate(index)).second);
            }
            FCITX_ASSERT(seen.size() == static_cast<size_t>(bulk->totalSize()));
            for (int index = 0; index < bulk->totalSize(); ++index)
                FCITX_ASSERT(seen.contains(&bulk->candidateFromAll(index)));
            pages->setPage(0);
            return front;
        };
        configure(true);
        type("ks");
        const auto texts = allCandidateTexts(ic);
        const auto front = verifyPage(true);
        FCITX_ASSERT(!front.empty());
        FCITX_ASSERT(candidateShape(front.front()) != CandidateShape::Symbol);
        FCITX_ASSERT(std::ranges::find(front, "空") != front.end()) << front;

        // Exact characters still precede one-key matches in the bulk order;
        // the first page no longer reserves an abbreviation slot.
        FCITX_ASSERT(findCandidateOrDie(ic, "控") < findCandidateOrDie(ic, "可"));
        FCITX_ASSERT(hasAdjacentSymbols(texts));
        auto candidateList = ic->inputPanel().candidateList();
        auto *actionable = candidateList->toActionable();
        FCITX_ASSERT(actionable);
        const CandidateWord *head = nullptr;
        for (int index = 0; index < candidateList->size(); ++index) {
            const auto &word = candidateList->candidate(index);
            if (word.sourceCandidate() && word.comment().toString() == "…") head = &word;
        }
        for (int index = 0; index < candidateList->toBulk()->totalSize(); ++index) {
            const auto &word = candidateList->toBulk()->candidateFromAll(index);
            const auto actions = actionable->candidateActions(word);
            if (word.sourceCandidate() && word.comment().toString() == "…") {
                FCITX_ASSERT(!actions.empty());
                for (const auto &action : actions) {
                    FCITX_ASSERT(action.icon() == "folded-symbol");
                    FCITX_ASSERT(!action.isSeparator());
                }
            } else {
                for (const auto &action : actions)
                    FCITX_ASSERT(action.icon() != "folded-symbol");
            }
        }
        if (head) {
            const auto actions = actionable->candidateActions(*head);
            testfrontend->call<ITestFrontend::pushCommitExpectation>(actions.front().text());
            actionable->triggerAction(*head, actions.front().id());
            FCITX_ASSERT(!ic->inputPanel().candidateList());
        } else {
            // A single-symbol first run needs no folded action.
            ic->reset();
        }

        // Invalid pairs and rare syllables keep all ranked alternatives.
        type("bq");
        verifyPage(true);
        ic->reset();
        type("gw");
        const auto fewCharacters = verifyPage(true);
        FCITX_ASSERT(std::ranges::find(fewCharacters, "给") != fewCharacters.end());
        ic->reset();

        // Valid syllables keep their exact character/dictionary ranking.
        // Invalid pairs expose recovery at its native score-ranked position.
        for (const auto &[input, expected] :
             std::vector<std::pair<std::string_view, std::string_view>>{
                 {"se", "色"},
                 {"no", "挪"},
                 {"we", "巍峨"},
                 {"fe", "反而"},
                 {"os", "种"},
                 {"ra", "他"}}) {
            type(input);
            const auto actual = allCandidateTexts(ic);
            if (input == "os" || input == "ra") {
                FCITX_ASSERT(findCandidateOrDie(ic, expected) >= 0);
                verifyPage(false);
            } else if (input == "we" || input == "fe") {
                // Only a higher-scoring correction may precede the best
                // abbreviation, which must still appear on the first page.
                const int index = findCandidateOrDie(ic, expected);
                auto *bulk = ic->inputPanel().candidateList()->toBulk();
                FCITX_ASSERT(
                    index == 0 ||
                    (index == 1 && bulk->candidateFromAll(0).isFallback()))
                    << input << ": " << actual;
                FCITX_ASSERT(
                    bulk->candidateFromAll(index).isBestAbbreviation());
                const auto visible = verifyPage(true);
                FCITX_ASSERT(std::ranges::find(visible, expected) !=
                             visible.end())
                    << input << ": " << visible;
                if (input == "fe") {
                    // e also abbreviates er: fan'er wins the shared score,
                    // while the original fen'e reading remains selectable.
                    FCITX_ASSERT(findCandidateOrDie(ic, "份额") >= 0);
                }
            } else {
                FCITX_ASSERT(actual.front() == expected)
                    << input << ": " << actual;
            }
            ic->reset();
        }

        // The same emoji rules apply to a longer shuangpin input.
        type("kdui");
        const auto longer = allCandidateTexts(ic);
        FCITX_ASSERT(longer[0] == "开始") << longer;
        FCITX_ASSERT(longer[1] == "▶️") << longer;
        FCITX_ASSERT(ic->inputPanel()
                         .candidateList()
                         ->toBulk()
                         ->candidateFromAll(1)
                         .comment()
                         .toString() == "…");
        FCITX_ASSERT(hasAdjacentSymbols(
            std::vector<std::string>(longer.begin() + frontSize, longer.end())))
            << longer;
        ic->reset();

        // A rare completion is still selectable, but cannot crowd the front
        // page of a longer input. A frequent longer word keeps its position.
        type("isha"); // i and o are adjacent on the same keyboard row.
        FCITX_ASSERT(findCandidateOrDie(ic, "osha") >= 0);
        const auto rarePage = verifyPage(false);
        FCITX_ASSERT(std::ranges::find(rarePage, "osha") == rarePage.end());
        ic->reset();
        type("hello");
        FCITX_ASSERT(findCandidateOrDie(ic, "hello") <
                     static_cast<int>(frontSize))
            << allCandidateTexts(ic);
        ic->reset();

        // Capitals ask for the input as it was typed.
        type("Ks");
        FCITX_ASSERT(findCandidateOrDie(ic, "Ks") < 2);
        ic->reset();

        configure(false);
        type("ks");
        const auto defaults = allCandidateTexts(ic);
        FCITX_ASSERT(defaults[0] == "空") << defaults;
        const auto defaultFrontSize = ic->inputPanel().candidateList()->size();
        FCITX_ASSERT(!hasAdjacentSymbols(std::vector<std::string>(
            defaults.begin(), defaults.begin() + defaultFrontSize)))
            << defaults;
        FCITX_ASSERT(hasAdjacentSymbols(std::vector<std::string>(
            defaults.begin() + defaultFrontSize, defaults.end())))
            << defaults;
        ic->reset();

        // Full pinyin preserves the relative order of characters and split
        // dictionary words, with symbols following their own source.
        instance->setCurrentInputMethod(ic, "pinyin", true);
        configure(true);
        for (const auto input : {"xian", "yue", "bian"}) {
            type(input);
            const auto full = allCandidateTexts(ic);
            FCITX_ASSERT(full.size() > frontSize) << input;
            verifyPage(false);
            if (std::string_view(input) == "xian") {
                FCITX_ASSERT(findCandidateOrDie(ic, "西安") <
                             findCandidateOrDie(ic, "显"))
                    << full;
            } else if (std::string_view(input) == "bian") {
                FCITX_ASSERT(findCandidateOrDie(ic, "彼岸") <
                             findCandidateOrDie(ic, "辨"))
                    << full;
            }
            ic->reset();
        }
        // Full pinyin also folds only the front-page run into its first emoji.
        type("kaishi");
        const auto fullStart = allCandidateTexts(ic);
        FCITX_ASSERT(fullStart[0] == "开始") << fullStart;
        FCITX_ASSERT(fullStart[1] == "▶️") << fullStart;
        candidateList = ic->inputPanel().candidateList();
        const auto &fullHead = candidateList->toBulk()->candidateFromAll(1);
        const auto fullActions =
            candidateList->toActionable()->candidateActions(fullHead);
        FCITX_ASSERT(fullActions.size() == 1);
        FCITX_ASSERT(fullActions.front().text() == "🔛");
        FCITX_ASSERT(fullActions.front().icon() == "folded-symbol");
        ic->reset();
        configure(false);
    });
}

void testForget(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        auto *candidateList = ic->inputPanel().candidateList().get();
        const auto &cand = candidateList->candidate(0);
        auto *actionable = candidateList->toActionable();
        FCITX_ASSERT(actionable);
        FCITX_ASSERT(actionable->hasAction(cand));
        auto actions = actionable->candidateActions(cand);
        FCITX_ASSERT(!actions.empty());
        FCITX_ASSERT(actions[0].id() == 0);
        actionable->triggerAction(cand, 0);
        FCITX_ASSERT(ic->inputPanel().candidateList());
    });
}

void testRareReadingRanking(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "rare-reading-ranking");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        ic->setCapabilityFlags(CapabilityFlag::Sensitive);
        ic->focusIn();
        instance->setCurrentInputMethod(ic, "pinyin", true);
        const auto &context = ic->propertyAs<PinyinState>("pinyinState")->context_;
        const auto type = [&](std::string_view code) {
            ic->reset();
            for (char key : code) {
                frontend->call<ITestFrontend::keyEvent>(
                    uuid, Key(static_cast<KeySym>(key)), false);
            }
            const auto list = ic->inputPanel().candidateList();
            FCITX_ASSERT(list && list->size() && list->toBulk()) << code;
            return list;
        };
        RawConfig config;
        config.setValueByPath("Fuzzy/Correction", "QWERTY");
        for (int size : {5, 7}) {
            config.setValueByPath("PageSize", std::to_string(size));
            instance->inputMethodEngine(ic)->setConfigForInputMethod(
                *instance->inputMethodEntry(ic), config);
            // Only matching rare-character slots can change. In particular,
            // 适 and 栝 compete for the single 铦 slot, never the 落 slot.
            const auto check = [&](std::string_view code, std::string_view page,
                                   std::string_view displaced) {
                const auto list = type(code);
                FCITX_ASSERT(list->size() == size) << code;
                std::string actual;
                for (int i = 0; i < size; ++i) {
                    actual += list->candidate(i).text().toString();
                }
                FCITX_ASSERT(actual == page) << code << size << actual;
                for (auto word : utf8::MakeUTF8StringViewRange(displaced)) {
                    const auto &item = list->toBulk()->candidateFromAll(
                        findCandidateOrDie(ic, word));
                    for (int i = 0; i < size; ++i) {
                        FCITX_ASSERT(&list->candidate(i) != &item) << code << word;
                    }
                }
            };
            check("kuo", size == 5 ? "阔扩括廓蛞" : "阔扩括廓蛞适落", "铦栝");
            check("hen", size == 5 ? "很恨狠痕佷" : "很恨狠痕佷哏跟", "噷");
            check("cun", size == 5 ? "村存寸蹲皴" : "村存寸蹲皴吋邨", "竴");
            check("zhun", size == 5 ? "准肫屯淳忳" : "准肫屯淳忳窀迍", "凖");
            check("cen", size == 5 ? "岑涔梣参叄" : "岑涔梣参叄叅㞤", "㞥");
        }
        // Isolate the complete reading. For instance, qi and qie can both
        // produce 砌 when the shorter inner segment is offered as a prefix.
        config.setValueByPath("Fuzzy/Inner", "False");
        config.setValueByPath("Fuzzy/InnerShort", "False");
        config.setValueByPath("Fuzzy/Correction", "None");
        config.setValueByPath("PinyinAnnotation", "Do not show");
        instance->inputMethodEngine(ic)->setConfigForInputMethod(
            *instance->inputMethodEntry(ic), config);
        for (const auto &[code, readings] : rarePinyinReadings) {
            const auto list = type(code);
            const auto *bulk = list->toBulk();
            const auto &raw = context.candidatesToCursor();
            const auto score = [&](std::string_view word) {
                const auto it = std::ranges::find_if(raw, [&](const auto &item) {
                    return item.sentence().size() == 1 &&
                           item.toString() == word &&
                           context.candidateFullPinyin(item) == code;
                });
                FCITX_ASSERT(it != raw.end()) << code << word;
                return it->sentence().front()->score();
            };
            std::unordered_set<std::string> replaced;
            for (auto word : utf8::MakeUTF8StringViewRange(readings)) {
                const int pos = findCandidateOrDie(ic, word);
                FCITX_ASSERT(pos > 0) << code << word;
                const auto &item = bulk->candidateFromAll(pos);
                const bool deferred = item.isDeferredFallback();
                if (code == "cen" && word == "参") {
                    FCITX_ASSERT(!deferred && pos == 3);
                } else if (code == "zhun" && (word == "屯" || word == "淳")) {
                    FCITX_ASSERT(!deferred && pos < findCandidateOrDie(ic, "迍"));
                } else if (code == "ang" && word == "仰") {
                    FCITX_ASSERT(deferred && score(word) < score("㦹"));
                } else if (code == "nun" && word == "媆") {
                    FCITX_ASSERT(deferred && score(word) == score("黁"));
                }
                if (deferred) {
                    continue;
                }
                // Each newly eligible reading needs a distinct lower-scoring,
                // nonstandard alternative for this exact syllable behind it.
                const auto value = score(word);
                const bool displaced = std::ranges::any_of(raw, [&](const auto &other) {
                    const auto &path = other.sentence();
                    if (path.size() != 1 || path.front()->score() >= value ||
                        context.candidateFullPinyin(other) != code) {
                        return false;
                    }
                    const auto &text = path.front()->word();
                    return utf8::length(text) == 1 &&
                           !isStandardHanzi(utf8::getChar(text)) &&
                           readings.find(text) == std::string_view::npos &&
                           findCandidate(ic, text) > pos &&
                           replaced.emplace(text).second;
                });
                FCITX_ASSERT(displaced) << code << word;
            }
        }
        ic->reset();
    });
}

void testPinyinAnnotation(Instance *instance) {
    static_assert(isStandardHanzi(U'你'));
    static_assert(isStandardHanzi(U'三'));
    static_assert(isStandardHanzi(U'龢'));
    static_assert(isStandardHanzi(U'䁖'));
    static_assert(isStandardHanzi(U'𠳐'));
    static_assert(isStandardHanzi(U'𫫇'));
    static_assert(isStandardHanzi(U'𬺓'));
    static_assert(!isStandardHanzi(U'䫠'));
    static_assert(!isStandardHanzi(U'彡'));
    static_assert(!isStandardHanzi(U'國'));
    static_assert(!isStandardHanzi(U'體'));
    instance->eventDispatcher().schedule([instance]() {
        auto *frontend = instance->addonManager().addon("testfrontend");
        const auto uuid = frontend->call<ITestFrontend::createInputContext>(
            "pinyin-annotation");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);
        auto *engine = instance->inputMethodEngine(ic);
        const auto *entry = instance->inputMethodEntry(ic);
        FCITX_ASSERT(engine && entry);

        RawConfig description;
        engine->getConfig()->dumpDescription(description);
        const auto root = description.get(engine->getConfig()->typeName());
        FCITX_ASSERT(root);
        const auto annotation = root->get("PinyinAnnotation");
        FCITX_ASSERT(annotation);
        FCITX_ASSERT(annotation->get("DefaultValue")->value() ==
                     "Only rare characters");
        FCITX_ASSERT(annotation->get("Enum")->get("2")->value() ==
                     "Automatic");
        FCITX_ASSERT(annotation->get("Enum")->get("3")->value() ==
                     "Always show");

        const auto setMode = [&](std::string_view mode) {
            RawConfig config;
            config.setValueByPath("PinyinAnnotation", std::string(mode));
            engine->setConfigForInputMethod(*entry, config);
            ic->reset();
        };
        const auto type = [&](std::string_view input) {
            for (const char chr : input) {
                frontend->call<ITestFrontend::keyEvent>(
                    uuid, Key(static_cast<KeySym>(chr)), false);
            }
        };
        const auto commentFor = [&](std::string_view word) {
            const auto index = findCandidateOrDie(ic, word);
            return ic->inputPanel()
                .candidateList()
                ->toBulk()
                ->candidateFromAll(index)
                .comment()
                .toString();
        };

        setMode("Always show");
        type("nihao");
        FCITX_ASSERT(commentFor("你好").empty());
        for (const auto &[input, word, pinyin] :
             std::vector<std::tuple<std::string, std::string, std::string>>{
                 {"ni", "你", "nǐ"}, {"lv", "吕", "lǚ"},
                 {"xing", "行", "xíng"}, {"hang", "行", "háng"},
                 {"zhong", "重", "zhòng"}, {"chong", "重", "chóng"},
                 {"hao", "好", "hǎo"}, {"de", "的", "de"},
                 {"de", "得", "de"}, {"bo", "薄", "bó"}}) {
            ic->reset();
            type(input);
            FCITX_ASSERT(commentFor(word) == "(" + pinyin + ")") << word;
        }

        setMode("Do not show");
        type("nihao");
        FCITX_ASSERT(commentFor("你好").empty());

        setMode("Automatic");
        type("nihao");
        FCITX_ASSERT(commentFor("你好").empty());
        ic->reset();
        type("ni");
        FCITX_ASSERT(commentFor("你").empty());
        for (const auto &[input, word, pinyin] :
             std::vector<std::tuple<std::string, std::string, std::string>>{
                 {"xing", "行", "háng"}, {"hang", "行", "xíng"},
                 {"zhong", "重", "chóng"}, {"chong", "重", "zhòng"},
                 {"le", "乐", "yuè"}, {"de", "得", "dé"},
                 {"de", "的", "dì"}, {"hao", "好", "hào"}}) {
            ic->reset();
            type(input);
            FCITX_ASSERT(commentFor(word) == "(" + pinyin + ")") << word;
        }

        setMode("Only rare characters");
        type("nihao");
        FCITX_ASSERT(commentFor("你好").empty());
        ic->reset();
        type("ni");
        FCITX_ASSERT(commentFor("你").empty());

        setMode("Always show");
        type("ppp");
        FCITX_ASSERT(commentFor("彡") == "(shān)" ||
                     commentFor("彡") == "(xiǎn)");

        setMode("Automatic");
        type("ppp");
        FCITX_ASSERT(!commentFor("彡").empty());

        setMode("Only rare characters");
        type("ppp");
        FCITX_ASSERT(!commentFor("彡").empty());
        ic->reset();
        type("hhh");
        FCITX_ASSERT(commentFor("三").empty());

        setMode("Do not show");
        type("ppp");
        FCITX_ASSERT(commentFor("彡").empty());

        setMode("Only rare characters");
        ic->reset();
        type("pi");
        FCITX_ASSERT(commentFor("䫠") == "(pī)");
    });
}

void testActionInStrokeFilter(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);
        RawConfig config;
        config.setValueByPath("PartialSpLength", "3");
        config.setValueByPath("Fuzzy/NG_GN", "True");
        config.setValueByPath("CompactTypoDefaultApplied", "True");
        instance->inputMethodEngine(ic)->setConfigForInputMethod(
            *instance->inputMethodEntry(ic), config);
        ic->reset();

        // Target ppp for 彡
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        auto *candidateList = ic->inputPanel().candidateList().get();
        findCandidateOrDie(ic, "彡");
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("`"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        candidateList = ic->inputPanel().candidateList().get();
        FCITX_ASSERT(findCandidate(ic, "彡") < 0);
        int index = findCandidateOrDie(ic, "䫠");
        const auto &cand = candidateList->candidate(index);
        auto *actionable = candidateList->toActionable();
        FCITX_ASSERT(actionable);
        FCITX_ASSERT(actionable->hasAction(cand));
        auto actions = actionable->candidateActions(cand);
        FCITX_ASSERT(!actions.empty());
        FCITX_ASSERT(actions[0].id() == 0);
        actionable->triggerAction(cand, 0);
        FCITX_ASSERT(ic->inputPanel().candidateList());
    });
}

void testPinyinTabFilter(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *pinyin = instance->addonManager().addon("pinyin");
        FCITX_ASSERT(pinyin);
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("x"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        findCandidateOrDie(ic, "西安");
        auto *tabbed = ic->inputPanel().candidateList()->toTabbed();
        FCITX_ASSERT(tabbed);
        auto actionSpan = tabbed->tabActions();
        std::vector<CandidateAction> actions{actionSpan.begin(),
                                             actionSpan.end()};
        std::vector<std::string> names;
        names.reserve(actions.size());
        for (const auto &action : actions) {
            names.push_back(action.text());
        }

        auto indexOf = [&names](std::string_view name) {
            auto it = std::ranges::find(names, name);
            FCITX_ASSERT(it != names.end());
            return std::distance(names.begin(), it);
        };

        const auto xiAction = actions[indexOf("xi")];
        const auto singleAction = actions[indexOf("单字")];
        const auto strokeAction = actions[indexOf("笔画")];

        auto checkedActionsAre = [tabbed](std::initializer_list<int> ids) {
            std::unordered_set<int> checkedIds;
            for (const auto &action : tabbed->tabActions()) {
                if (action.isChecked()) {
                    checkedIds.insert(action.id());
                }
            }
            return checkedIds == std::unordered_set<int>{ids};
        };

        FCITX_ASSERT(actions[0].text() == "xian");
        tabbed->triggerTabAction(actions[0].id());
        FCITX_ASSERT(findCandidate(ic, "西安") < 0);
        FCITX_ASSERT(checkedActionsAre({actions[0].id()}));

        // Trigger same action again should uncheck it.
        tabbed->triggerTabAction(actions[0].id());
        FCITX_ASSERT(findCandidate(ic, "西安") >= 0);
        FCITX_ASSERT(checkedActionsAre({}));

        FCITX_ASSERT(xiAction.text() == "xi");
        tabbed->triggerTabAction(xiAction.id());
        FCITX_ASSERT(findCandidate(ic, "西安") >= 0);
        FCITX_ASSERT(checkedActionsAre({xiAction.id()}));

        // Pinyin and single char can be checked at the same time.
        FCITX_ASSERT(singleAction.text() == "单字");
        tabbed->triggerTabAction(singleAction.id());
        FCITX_ASSERT(findCandidate(ic, "西安") < 0);
        FCITX_ASSERT(checkedActionsAre({xiAction.id(), singleAction.id()}));

        // Trigger single char action again should only uncheck itself.
        tabbed->triggerTabAction(singleAction.id());
        FCITX_ASSERT(findCandidate(ic, "西安") >= 0);
        FCITX_ASSERT(checkedActionsAre({xiAction.id()}));

        tabbed->triggerTabAction(singleAction.id());
        FCITX_ASSERT(findCandidate(ic, "西安") < 0);
        FCITX_ASSERT(checkedActionsAre({xiAction.id(), singleAction.id()}));

        // Trigger pinyin action again should only uncheck itself.
        tabbed->triggerTabAction(xiAction.id());
        FCITX_ASSERT(findCandidate(ic, "西安") < 0);
        FCITX_ASSERT(checkedActionsAre({singleAction.id()}));

        // Stroke action should not uncheck single char action.
        tabbed->triggerTabAction(strokeAction.id());
        FCITX_ASSERT(findCandidate(ic, "西安") < 0);
        FCITX_ASSERT(checkedActionsAre({}));

        actionSpan = tabbed->tabActions();
        actions = {actionSpan.begin(), actionSpan.end()};
        FCITX_ASSERT(actions.size() >= 2);
        FCITX_ASSERT(actions[actions.size() - 2].isSeparator());
        FCITX_ASSERT(actions.back().text() == "返回");
        tabbed->triggerTabAction(actions.back().id());
        FCITX_ASSERT(findCandidate(ic, "西安") < 0);
        FCITX_ASSERT(checkedActionsAre({singleAction.id()}));

        // Trigger single char action again should uncheck it.
        tabbed->triggerTabAction(singleAction.id());
        FCITX_ASSERT(findCandidate(ic, "西安") >= 0);
        FCITX_ASSERT(checkedActionsAre({}));
    });
}

void testPinyinTabFilterWithSeparator(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *pinyin = instance->addonManager().addon("pinyin");
        FCITX_ASSERT(pinyin);
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("x"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("'"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("'"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("a"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        findAndSelectCandidate(ic, "西");
        auto *tabbed = ic->inputPanel().candidateList()->toTabbed();
        FCITX_ASSERT(tabbed);
        auto actionSpan = tabbed->tabActions();
        FCITX_ASSERT(std::ranges::none_of(actionSpan, [](const auto &a) {
            return a.text().starts_with('\'');
        }));
    });
}

void testPin(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("t"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("o"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("g"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("y"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("i"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("n"), false);
        auto index1 = findCandidateOrDie(ic, "同音");
        auto index2 = findCandidateOrDie(ic, "痛饮");
        const auto oldIndex1 = index1;
        const auto oldIndex2 = index2;
        FCITX_INFO() << "同音:" << index1 << " "
                     << "痛饮:" << index2;
        {
            auto *candidateList = ic->inputPanel().candidateList().get();
            // Pin the one that is after.
            const auto &cand =
                candidateList->candidate(std::max(index1, index2));
            auto *actionable = candidateList->toActionable();
            FCITX_ASSERT(actionable);
            FCITX_ASSERT(actionable->hasAction(cand));
            auto actions = actionable->candidateActions(cand);
            FCITX_ASSERT(!actions.empty());
            FCITX_ASSERT(std::ranges::any_of(
                actions, [](const auto &a) { return a.id() == 1; }));
            FCITX_ASSERT(!std::ranges::any_of(
                actions, [](const auto &a) { return a.id() == 2; }));
            // This is pin action, 痛饮 should be pined to head.
            actionable->triggerAction(cand, 1);
        }
        index1 = findCandidateOrDie(ic, "同音");
        index2 = findCandidateOrDie(ic, "痛饮");
        FCITX_INFO() << "同音:" << index1 << " "
                     << "痛饮:" << index2;
        FCITX_ASSERT(index1 != oldIndex1);
        FCITX_ASSERT(index2 != oldIndex2);
        FCITX_ASSERT(std::min(index1, index2) == 0);

        {
            auto *candidateList = ic->inputPanel().candidateList().get();
            const auto &candNew = candidateList->candidate(index2);
            auto *actionable = candidateList->toActionable();
            FCITX_ASSERT(actionable);
            FCITX_ASSERT(actionable->hasAction(candNew));
            auto actions = actionable->candidateActions(candNew);
            FCITX_ASSERT(!actions.empty());
            // Check if deletable action is there.
            FCITX_ASSERT(std::ranges::any_of(
                actions, [](const auto &a) { return a.id() == 2; }));
            // This is the independent pin removal action.
            actionable->triggerAction(candNew, 2);
        }
        index1 = findCandidateOrDie(ic, "同音");
        index2 = findCandidateOrDie(ic, "痛饮");
        FCITX_INFO() << "同音:" << index1 << " "
                     << "痛饮:" << index2;
        FCITX_ASSERT(index1 == oldIndex1);
        FCITX_ASSERT(index2 == oldIndex2);
    });
}

void testQuickPhraseTrigger(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("w"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("w"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("w"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("."), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "www.");

        ic->reset();
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("b"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("b"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("s"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("."), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "bbs.");

        ic->reset();
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("u"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("s"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("e"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("r"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("@"), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "user@");

        ic->reset();
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("t"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("t"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("p"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key(":"), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "http:");

        ic->reset();
        // htt: shouldn't trigger.
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("h"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("t"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("t"), false);

        FCITX_ASSERT(ic->inputPanel().candidateList());
        FCITX_ASSERT(!ic->inputPanel().candidateList()->empty());
        const auto firstCandidate =
            ic->inputPanel().candidateList()->candidate(0).text().toString();
        testfrontend->call<ITestFrontend::pushCommitExpectation>(
            firstCandidate);
        testfrontend->call<ITestFrontend::pushCommitExpectation>("：");

        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key(":"), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "");
    });
}

void testVQuickPhraseTrigger(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");

        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        ic->focusIn();
        auto *engine = instance->inputMethodEngine(ic);
        const auto *entry = instance->inputMethodEntry(ic);
        RawConfig saved, config;
        engine->getConfigForInputMethod(*entry)->save(saved);
        config.setValueByPath("VAsQuickphrase", "True");
        engine->setConfigForInputMethod(*entry, config);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("v"), false);
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("."), false);
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "v.");

        engine->setConfigForInputMethod(*entry, saved);
        instance->setCurrentInputMethod(ic, "shuangpin", true);
        ic->reset();
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("V"), false);
        // In shuangpin, period confirms and commits the current top candidate.
        testfrontend->call<ITestFrontend::pushCommitExpectation>("V");
        testfrontend->call<ITestFrontend::keyEvent>(uuid, Key("."), false);
        FCITX_ASSERT(ic->inputPanel().preedit().empty());
    });
}

void testPunctuationWithCursorAtBeginning(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        ic->setCapabilityFlags(CapabilityFlag::SurroundingText);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        ic->reset();
        ic->surroundingText().setText("text", 0, 0);
        FCITX_ASSERT(ic->surroundingText().isValid());
        // Cursor zero has no preceding character.
        ic->updateSurroundingText();
        testfrontend->call<ITestFrontend::pushCommitExpectation>("。");
        FCITX_ASSERT(testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("."), false));
    });
}

void testPunctuation(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        testfrontend->call<ITestFrontend::pushCommitExpectation>("。");
        FCITX_ASSERT(testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("."), false));
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("1"), false));
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("."), false));
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("1"), false));
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("."), false));
        // This is cancel last eng.
        testfrontend->call<ITestFrontend::pushCommitExpectation>("。");
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("BackSpace"), false));

        auto event = instance->eventLoop().addTimeEvent(
            CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 2000000, 0,
            [instance](EventSourceTime *event, uint64_t) {
                testPunctuationPart2(instance);
                delete event;
                return true;
            });
        (void)event.release();
    });
}

void testPunctuationPart2(Instance *instance) {
    instance->eventDispatcher().schedule([instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto uuid =
            testfrontend->call<ITestFrontend::createInputContext>("testapp");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        instance->setCurrentInputMethod(ic, "pinyin", true);

        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("1"), false));
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("."), false));
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("space"), false));
        // This should not cancel last eng.
        FCITX_ASSERT(!testfrontend->call<ITestFrontend::sendKeyEvent>(
            uuid, Key("BackSpace"), false));

        endTestEvent = instance->eventLoop().addTimeEvent(
            CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 2000000, 0,
            [instance](EventSourceTime *, uint64_t) {
                instance->exit();
                return true;
            });
    });
}

} // namespace

int main(int argc, char **testArgs) {
    const bool groupedOnly =
        argc > 1 && std::string_view(testArgs[1]) == "--grouped-shuangpin";
    const bool pinyinAnnotationOnly =
        argc > 1 && std::string_view(testArgs[1]) == "--pinyin-annotation";
    const bool withoutHelper =
        argc > 1 && std::string_view(testArgs[1]) == "--without-pinyinhelper";
    const bool statusOptionsOnly =
        argc > 1 && std::string_view(testArgs[1]) == "--status-options";
    std::vector<std::string> dataDirs{
        TESTING_BINARY_DIR "/test", TESTING_BINARY_DIR "/im",
        TESTING_BINARY_DIR "/modules", TESTING_SOURCE_DIR "/modules",
        // For pinyin/symbols.
        TESTING_SOURCE_DIR "/im", StandardPaths::fcitxPath("pkgdatadir")};
    // fcitx::Log::setLogRule("default=5,table=5,libime-table=5");
    char arg0[] = "testpinyin";
    char arg1[] = "--disable=all";
    char arg2[] = "--enable=testim,testfrontend,pinyin,punctuation,"
                  "pinyinhelper,spell,quickphrase";
    char withoutHelperArg[] =
        "--enable=testim,testfrontend,pinyin,punctuation,spell,quickphrase";
    char *argv[] = {arg0, arg1, withoutHelper ? withoutHelperArg : arg2};
#if defined(__ANDROID__) && defined(FCITX_HAS_LUA)
    const bool codeOnly =
        argc > 1 && std::string_view(testArgs[1]) == "--lua-code-trigger";
    char withLua[] = "--enable=testim,testfrontend,pinyin,punctuation,"
                     "pinyinhelper,spell,quickphrase,imeapi";
    if (codeOnly) {
        dataDirs.insert(dataDirs.begin(), TESTING_SOURCE_DIR "/test/luacode");
        argv[2] = withLua;
    }
    LuaFactory factory;
    StaticAddonRegistry registry{{"imeapi", &factory}};
#endif
    setupTestingEnvironment(TESTING_BINARY_DIR, {"bin"}, dataDirs);
    fcitx::Log::setLogRule("default=5,pinyin=5,*=5");
    Instance instance(FCITX_ARRAY_SIZE(argv), argv);
#if defined(__ANDROID__) && defined(FCITX_HAS_LUA)
    if (codeOnly) {
        instance.addonManager().registerDefaultLoader(&registry);
        setup(&instance);
        testLuaCodeTrigger(&instance);
        instance.eventDispatcher().schedule([&instance]() { instance.exit(); });
        instance.exec();
        return 0;
    }
#endif
    instance.addonManager().registerDefaultLoader(nullptr);
    setup(&instance);
    if (withoutHelper) {
        instance.eventDispatcher().schedule([&instance]() {
            FCITX_ASSERT(!instance.addonManager().addon("pinyinhelper", true));
        });
        testPolyphonicPhraseReadings(&instance);
        instance.eventDispatcher().schedule([&instance]() { instance.exit(); });
        instance.exec();
        return 0;
    }
    if (statusOptionsOnly) {
        testPinyinCandidateOptionActions(&instance);
        instance.eventDispatcher().schedule([&instance]() { instance.exit(); });
        instance.exec();
        return 0;
    }
    if (pinyinAnnotationOnly) {
        testRareReadingRanking(&instance);
        testPinyinAnnotation(&instance);
        instance.eventDispatcher().schedule([&instance]() { instance.exit(); });
        instance.exec();
        return 0;
    }
    if (groupedOnly) {
        testGroupedShuangpinSingleKeys(&instance);
        testGroupedShuangpinSelectionLengths(&instance);
        testGroupedShuangpinSchemes(&instance);
        testGroupedShuangpinEditing(&instance);
        testGroupedShuangpinRawCommit(&instance);
        testShuangpinEncodingCommit(&instance);
        testPinyinHighlightedEncodingCommit(&instance);
        testGroupedShuangpinPrivateKeyGuard(&instance);
        testGroupedShuangpinSyllableActions(&instance);
        testGroupedShuangpinPreeditModes(&instance);
        testGroupedShuangpinQuickPhraseBoundary(&instance);
        testGroupedShuangpinQuickPhraseTempMode(&instance);
        testGroupedShuangpinExactQuickPhrase(&instance);
        testGroupedShuangpinStrokeCandidates(&instance);
        testGroupedShuangpinCustomPhraseBoundary(&instance);
        testGroupedShuangpinModeControl(&instance);
        testGroupedShuangpinHardwareSwitch(&instance);
        testGroupedShuangpinContextIsolation(&instance);
        testGroupedShuangpinCorrectionScope(&instance);
        testCustomGroupedShuangpinLayouts(&instance);
        testCustomGroupedShuangpinAtomicConfig(&instance);
        testCustomGroupedShuangpinSyllableActions(&instance);
        testCustomShuangpinRawCodeIsNotFullPinyin(&instance);
        testUnmappedShuangpinConfirmation(&instance);
        testShuangpinAbbreviatedPreeditIsNotACompleteCode(&instance);
        testCustomGroupedShuangpinSemicolonAndIsolation(&instance);
        instance.eventDispatcher().schedule([&instance]() { instance.exit(); });
        instance.exec();
        return 0;
    }
    testBasic(&instance);
    testPinyinCandidateOptionActions(&instance);
    testSelectByChar(&instance);
    testUppercase(&instance);
    testGroupedShuangpinSchemes(&instance);
    testGroupedShuangpinEditing(&instance);
    testGroupedShuangpinRawCommit(&instance);
    testShuangpinEncodingCommit(&instance);
    testPinyinHighlightedEncodingCommit(&instance);
    testGroupedShuangpinPrivateKeyGuard(&instance);
    testGroupedShuangpinSyllableActions(&instance);
    testGroupedShuangpinPreeditModes(&instance);
    testGroupedShuangpinQuickPhraseBoundary(&instance);
    testGroupedShuangpinQuickPhraseTempMode(&instance);
    testGroupedShuangpinExactQuickPhrase(&instance);
    testGroupedShuangpinStrokeCandidates(&instance);
    testGroupedShuangpinCustomPhraseBoundary(&instance);
    testGroupedShuangpinModeControl(&instance);
    testGroupedShuangpinHardwareSwitch(&instance);
    testGroupedShuangpinContextIsolation(&instance);
    testGroupedShuangpinCorrectionScope(&instance);
    testCustomGroupedShuangpinLayouts(&instance);
    testCustomGroupedShuangpinAtomicConfig(&instance);
    testCustomGroupedShuangpinSyllableActions(&instance);
    testCustomShuangpinRawCodeIsNotFullPinyin(&instance);
    testUnmappedShuangpinConfirmation(&instance);
    testShuangpinAbbreviatedPreeditIsNotACompleteCode(&instance);
    testCustomGroupedShuangpinSemicolonAndIsolation(&instance);
    testTwoKeyShuangpinBalance(&instance);
    testPolyphonicPhraseReadings(&instance);
    testForget(&instance);
    testActionInStrokeFilter(&instance);
    testPinyinTabFilter(&instance);
    testPinyinTabFilterWithSeparator(&instance);
    testPin(&instance);
    testQuickPhraseTrigger(&instance);
    testVQuickPhraseTrigger(&instance);
    testPunctuationWithCursorAtBeginning(&instance);
    testPunctuation(&instance);
    instance.exec();
    endTestEvent.reset();
    return 0;
}
