/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "testdir.h"
#include "testfrontend_public.h"
#include "../im/pinyin/pinyinviewport_public.h"
#include "../modules/pinyinhelper/pinyinhelper_public.h"
#include <fcitx-config/rawconfig.h>
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/standardpaths.h>
#include <fcitx-utils/testing.h>
#include <fcitx-utils/utf8.h>
#include <fcitx/candidateaction.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace fcitx;

namespace {
class MutableWord : public DisplayOnlyCandidateWord {
public:
    using DisplayOnlyCandidateWord::DisplayOnlyCandidateWord;
    using CandidateWord::setComment;
    using CandidateWord::setText;
};

const CandidateWord *find(InputContext *ic, const std::string &text) {
    const auto list = ic->inputPanel().candidateList();
    for (int index = 0; index < list->toBulk()->totalSize(); ++index) {
        const auto &word = list->toBulk()->candidateFromAll(index);
        if (word.text().toString() == text) return &word;
    }
    FCITX_ASSERT(false) << "Missing viewport candidate " << text;
    return nullptr;
}

std::vector<const CandidateWord *> roots(InputContext *ic) {
    std::vector<const CandidateWord *> result;
    const auto list = ic->inputPanel().candidateList();
    for (int index = 0; index < list->toBulk()->totalSize(); ++index) {
        const auto *word = &list->toBulk()->candidateFromAll(index);
        if (!word->sourceCandidate()) result.push_back(word);
    }
    return result;
}

void verifyPolicy(InputContext *ic, int capacity) {
    auto list = ic->inputPanel().candidateList();
    auto *bulk = list->toBulk();
    auto *paged = list->toPageable();
    const int originalPage = paged->currentPage();
    std::unordered_set<const CandidateWord *> first;
    paged->setPage(0);
    for (int index = 0; index < list->size(); ++index) {
        const auto *word = &list->candidate(index);
        first.insert(word);
    }

    FCITX_ASSERT(list->size() <= capacity);
    std::unordered_set<const CandidateWord *> seen;
    for (int page = 0; page < paged->totalPages(); ++page) {
        paged->setPage(page);
        FCITX_ASSERT(list->size() <= capacity);
        for (int index = 0; index < list->size(); ++index) {
            const auto *word = &list->candidate(index);
            FCITX_ASSERT(seen.insert(word).second);
        }
    }
    FCITX_ASSERT(seen.size() == static_cast<size_t>(bulk->totalSize()));
    std::unordered_map<const CandidateWord *, int> last;
    for (int index = 0; index < bulk->totalSize(); ++index) {
        const auto &word = bulk->candidateFromAll(index);
        const auto *source = word.sourceCandidate();
        if (!source) continue;
        if (auto previous = last.find(source); previous != last.end())
            FCITX_ASSERT(previous->second + 1 == index);
        last[source] = index;
        if (!first.contains(&word)) {
            FCITX_ASSERT(word.comment().toString() != "…");
            for (const auto &action : list->toActionable()->candidateActions(word))
                FCITX_ASSERT(action.icon() != "folded-symbol");
        }
    }
    paged->setPage(originalPage);
}
} // namespace

int main() {
    setupTestingEnvironment(
        TESTING_BINARY_DIR, {"bin"},
        {TESTING_BINARY_DIR "/test", TESTING_BINARY_DIR "/im",
         TESTING_BINARY_DIR "/modules", TESTING_SOURCE_DIR "/modules",
         TESTING_SOURCE_DIR "/im", StandardPaths::fcitxPath("pkgdatadir")});
    char arg0[] = "testpinyinviewport";
    char arg1[] = "--disable=all";
    char arg2[] = "--enable=testim,testfrontend,pinyin,punctuation,pinyinhelper,spell,quickphrase";
    char *argv[] = {arg0, arg1, arg2};
    Instance instance(FCITX_ARRAY_SIZE(argv), argv);
    instance.addonManager().registerDefaultLoader(nullptr);
    instance.eventDispatcher().schedule([&instance] {
        auto *pinyin = instance.addonManager().addon("pinyin", true);
        auto group = instance.inputMethodManager().currentGroup();
        group.inputMethodList().clear();
        group.inputMethodList().push_back(InputMethodGroupItem("keyboard-us"));
        group.inputMethodList().push_back(InputMethodGroupItem("pinyin"));
        group.inputMethodList().push_back(InputMethodGroupItem("shuangpin"));
        group.setDefaultInputMethod("");
        instance.inputMethodManager().setGroup(std::move(group));
        auto *frontend = instance.addonManager().addon("testfrontend", true);
        const auto uuid = frontend->call<ITestFrontend::createInputContext>("candidate-viewport");
        auto *ic = instance.inputContextManager().findByUUID(uuid);
        FCITX_ASSERT(ic);
        ic->setCapabilityFlags(CapabilityFlags(CapabilityFlag::Sensitive));
        instance.setCurrentInputMethod(ic, "pinyin", true);
        const auto configure = [&instance, ic](bool symbols = true) {
            RawConfig config;
            config.setValueByPath("PageSize", "3");
            config.setValueByPath("SymbolsEnabled", symbols ? "True" : "False");
            config.setValueByPath("FoldSymbolCandidates", "True");
            config.setValueByPath("Prediction", "False");
            config.setValueByPath("ShuangpinProfile", "Xiaohe");
            config.setValueByPath("PartialSpLength", "2");
            config.setValueByPath("CompactTypoDefaultApplied", "True");
            instance.inputMethodEngine(ic)->setConfigForInputMethod(
                *instance.inputMethodEntry(ic), config);
            ic->reset();
        };
        const auto type = [frontend, uuid](const std::string &text) {
            for (const char key : text)
                frontend->call<ITestFrontend::keyEvent>(uuid, Key(static_cast<KeySym>(key)), false);
        };
        configure();
        type("nihao");
        {
            auto list = ic->inputPanel().candidateList();
            auto *items = list->toModifiable();
            auto candidate = std::make_unique<MutableWord>(Text("测试"));
            auto *word = candidate.get();
            items->insert(0, std::move(candidate));
            InputContextFlushUIEvent flush(UserInterfaceComponent::InputPanel, ic);
            instance.postEvent(flush);
            uint64_t generation = 0;
            bool fold = false;
            const auto state = [&] {
                return pinyin->call<IPinyinEngine::candidateViewportState>(ic, generation, fold);
            };
            auto order = state();
            FCITX_ASSERT(order && !order->empty() && fold);
            const auto initial = generation;
            FCITX_ASSERT(state()->data() == order->data() && initial == generation);
            Text split("测");
            split.append("试");
            word->setText(std::move(split));
            FCITX_ASSERT(state() && generation == initial);
            word->setComment(Text("变化"));
            FCITX_ASSERT(!state() && generation > initial);
            const auto changed = generation;
            FCITX_ASSERT(!state() && changed == generation);
            instance.postEvent(flush);
            FCITX_ASSERT(state() && generation > changed);
            word->setText(Text("替换"));
            FCITX_ASSERT(!state());
            instance.postEvent(flush);
            FCITX_ASSERT(state());
            items->replace(0, std::make_unique<MutableWord>(Text("替换"), Text("变化")));
            FCITX_ASSERT(!state());
        }

        // Measuring the first row can replace its provisional default candidate.
        configure();
        type("kaishi");
        {
            auto list = ic->inputPanel().candidateList();
            const auto words = roots(ic);
            FCITX_ASSERT(words.size() >= 3);
            FCITX_ASSERT(&list->candidate(0) == words[0]);
            FCITX_ASSERT(list->cursorIndex() == 0);
            std::vector<const CandidateWord *> prefix = {words[1], words[0]};
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, 2, prefix, nullptr, false));
            FCITX_ASSERT(list->cursorIndex() == 0);
            FCITX_ASSERT(&list->candidate(list->cursorIndex()) == words[1]);

            // Explicit navigation retains the chosen word across row changes.
            list->toCursorMovable()->nextCandidate();
            prefix = {words[2], words[1], words[0]};
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, 3, prefix, nullptr, false));
            FCITX_ASSERT(list->cursorIndex() == 2);
            FCITX_ASSERT(&list->candidate(list->cursorIndex()) == words[0]);

            list->toCursorModifiable()->setCursorIndex(0);
            prefix = {words[0], words[2], words[1]};
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, 3, prefix, nullptr, false));
            FCITX_ASSERT(list->cursorIndex() == 1);
            FCITX_ASSERT(&list->candidate(list->cursorIndex()) == words[2]);

            list->toBulkCursor()->setGlobalCursorIndex(0);
            prefix = {words[1], words[0], words[2]};
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, 3, prefix, nullptr, false));
            FCITX_ASSERT(list->cursorIndex() == 1);
            FCITX_ASSERT(&list->candidate(list->cursorIndex()) == words[0]);
        }

        configure();
        type("kaishi");
        FCITX_ASSERT(pinyin->call<IPinyinEngine::candidateViewportPolicyEnabled>(ic));
        verifyPolicy(ic, 3);
        const auto *begin = find(ic, "开始");
        const auto beforeRoots = roots(ic);
        std::vector<const CandidateWord *> prefix = {begin};
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 1, prefix, nullptr, false));
        FCITX_ASSERT(roots(ic) == beforeRoots);
        auto list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list->size() == 1 && &list->candidate(0) == begin);
        const auto *play = find(ic, "▶️");
        const auto *on = find(ic, "🔛");
        FCITX_ASSERT(play != on && play->sourceCandidate() == begin && on->sourceCandidate() == begin);
        FCITX_ASSERT(play->comment().toString() != "…");
        verifyPolicy(ic, 1);
        prefix = {begin, play};
        const auto beforeGeneration = pinyin->call<IPinyinEngine::candidateViewportGeneration>(ic);
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 2, prefix, begin, false));
        const auto changedGeneration = pinyin->call<IPinyinEngine::candidateViewportGeneration>(ic);
        FCITX_ASSERT(changedGeneration > beforeGeneration);
        list = ic->inputPanel().candidateList();
        const auto *folded = &list->candidate(1);
        FCITX_ASSERT(folded->comment().toString() == "…");
        prefix = {&list->candidate(0), folded};
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 2, prefix, begin, false));
        FCITX_ASSERT(&list->candidate(1) == folded); // No rebuild on duplicate request.
        FCITX_ASSERT(pinyin->call<IPinyinEngine::candidateViewportGeneration>(ic) == changedGeneration);
        verifyPolicy(ic, 2);
        RawConfig saved;
        instance.inputMethodEngine(ic)->getConfigForInputMethod(*instance.inputMethodEntry(ic))->save(saved);
        FCITX_ASSERT(saved.valueByPath("PageSize") && *saved.valueByPath("PageSize") == "3");
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 0, std::vector<const CandidateWord *>{}, nullptr, true));

        // Late ordinary insertion must not push a folded head onto floating page two.
        list->toModifiable()->insert(0, std::make_unique<DisplayOnlyCandidateWord>(Text("甲")));
        list->toModifiable()->insert(1, std::make_unique<DisplayOnlyCandidateWord>(Text("乙")));
        FCITX_ASSERT(!pinyin->call<IPinyinEngine::candidateViewportPolicyEnabled>(ic));
        const auto dirtyGeneration = pinyin->call<IPinyinEngine::candidateViewportGeneration>(ic);
        FCITX_ASSERT(pinyin->call<IPinyinEngine::candidateViewportGeneration>(ic) == dirtyGeneration);
        InputContextFlushUIEvent flush(UserInterfaceComponent::InputPanel, ic);
        instance.postEvent(flush);
        FCITX_ASSERT(pinyin->call<IPinyinEngine::candidateViewportPolicyEnabled>(ic));
        FCITX_ASSERT(pinyin->call<IPinyinEngine::candidateViewportGeneration>(ic) > dirtyGeneration);
        list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list->size() == 3);
        FCITX_ASSERT(list->candidate(0).text().toString() == "甲");
        FCITX_ASSERT(list->candidate(1).text().toString() == "乙");
        FCITX_ASSERT(list->candidate(2).text().toString() == "开始");
        verifyPolicy(ic, 3);

        // Sparse actual first page: the folded head's bulk index is outside H.
        const auto *first = find(ic, "甲");
        play = find(ic, "▶️");
        prefix = {first, begin, play};
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 3, prefix, begin, false));
        list = ic->inputPanel().candidateList();
        FCITX_ASSERT(&list->candidate(0) == first && &list->candidate(1) == begin);
        FCITX_ASSERT(list->candidate(2).comment().toString() == "…");
        int headIndex = -1;
        for (int index = 0; index < list->toBulk()->totalSize(); ++index)
            if (&list->toBulk()->candidateFromAll(index) == &list->candidate(2)) headIndex = index;
        FCITX_ASSERT(headIndex >= 3);
        verifyPolicy(ic, 3);
        list->toBulkCursor()->setGlobalCursorIndex(0);
        list->toCursorMovable()->nextCandidate();
        FCITX_ASSERT(&list->candidate(list->cursorIndex()) == begin);
        list->toCursorMovable()->nextCandidate();
        FCITX_ASSERT(list->cursorIndex() == 2);
        const auto actions = list->toActionable()->candidateActions(list->candidate(2));
        FCITX_ASSERT(actions.size() == 1 && actions[0].text() == "🔛");
        frontend->call<ITestFrontend::pushCommitExpectation>("🔛");
        list->toActionable()->triggerAction(list->candidate(2), actions[0].id());
        FCITX_ASSERT(!ic->inputPanel().candidateList());

        // Filtering keeps symbol groups and tab selection intact.
        instance.setCurrentInputMethod(ic, "shuangpin", true);
        configure();
        type("ks");
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 0, std::vector<const CandidateWord *>{}, nullptr, true));
        list = ic->inputPanel().candidateList();
        const auto *tabbed = list->toTabbed();
        int single = 0;
        for (const auto &action : list->toTabbed()->tabActions())
            if (action.text() == "单字") single = action.id();
        list->toTabbed()->triggerTabAction(single);
        verifyPolicy(ic, 3);
        list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list->toTabbed() == tabbed);
        bool checked = false;
        for (const auto &action : list->toTabbed()->tabActions())
            if (action.text() == "单字") checked = action.isChecked();
        FCITX_ASSERT(checked);
        prefix = {&list->candidate(0)};
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 1, prefix, nullptr, false));
        FCITX_ASSERT(ic->inputPanel().candidateList()->toTabbed() == tabbed);
        for (const auto &action : list->toTabbed()->tabActions())
            if (action.text() == "单字") FCITX_ASSERT(action.isChecked());
        verifyPolicy(ic, 1);
        auto foreign = std::make_unique<DisplayOnlyCandidateWord>(Text("foreign"));
        prefix = {foreign.get()};
        FCITX_ASSERT(!pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 1, prefix, nullptr, false));

        // The cloud consumer chains remove(0) + move(duplicate - 1, 0).
        // Generated children must not change that one-slot removal or lose
        // the source object's lifetime while the pending update is normalized.
        ic->reset();
        instance.setCurrentInputMethod(ic, "pinyin", true);
        configure();
        type("kaishi");
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
            ic, 0, std::vector<const CandidateWord *>{}, nullptr, true));
        list = ic->inputPanel().candidateList();
        begin = find(ic, "开始");
        int beginIndex = -1;
        for (int index = 0; index < list->toBulk()->totalSize(); ++index)
            if (&list->toBulk()->candidateFromAll(index) == begin) beginIndex = index;
        if (beginIndex != 0) {
            list->toModifiable()->move(beginIndex, 0);
            instance.postEvent(flush);
        }
        const CandidateWord *duplicate = nullptr;
        int duplicateIndex = -1;
        for (int index = 1; index < list->toBulk()->totalSize(); ++index) {
            const auto *word = &list->toBulk()->candidateFromAll(index);
            if (!word->sourceCandidate()) { duplicate = word; duplicateIndex = index; break; }
        }
        FCITX_ASSERT(duplicate && duplicateIndex > 0);
        const int oldTotal = list->toBulk()->totalSize();
        list->toModifiable()->remove(0);
        FCITX_ASSERT(list->toBulk()->totalSize() == oldTotal - 1);
        FCITX_ASSERT(begin->text().toString() == "开始");
        list->toModifiable()->move(duplicateIndex - 1, 0);
        instance.postEvent(flush);
        FCITX_ASSERT(&list->candidate(0) == duplicate);
        verifyPolicy(ic, 3);

        // Deferred abbreviation roots keep their symbol children off the
        // automatic first page, rather than leaving orphaned symbols there.
        ic->reset();
        instance.setCurrentInputMethod(ic, "shuangpin", true);
        configure();
        type("bq");
        list = ic->inputPanel().candidateList();
        for (int index = 0; index < list->size(); ++index) {
            const auto *source = list->candidate(index).sourceCandidate();

            if (source) {
                bool sourceVisible = false;
                for (int ordinal = 0; ordinal < list->size(); ++ordinal)
                    sourceVisible |= &list->candidate(ordinal) == source;
                FCITX_ASSERT(sourceVisible);
            }
        }
        verifyPolicy(ic, 3);

        // Quotas are independent of page size. A wider measured viewport
        // can show more ordinary candidates without changing bulk identities.
        configure();
        RawConfig twoKeyConfig;
        instance.inputMethodEngine(ic)->getConfigForInputMethod(
            *instance.inputMethodEntry(ic))->save(twoKeyConfig);
        for (const auto *key : {"FirstPageSymbolQuota", "FirstPageMixedEnglishQuota",
                               "FirstPageAbbreviationQuota", "FirstPageCorrectionQuota",
                               "FirstPageTwoKeyWordQuota"}) {
            FCITX_ASSERT(twoKeyConfig.valueByPath(key) &&
                         *twoKeyConfig.valueByPath(key) == "-1");
        }
        twoKeyConfig.setValueByPath("PageSize", "7");
        twoKeyConfig.setValueByPath("FoldSymbolCandidates", "False");
        twoKeyConfig.setValueByPath("SpellEnabled", "False");
        twoKeyConfig.setValueByPath("FirstPageSymbolQuota", "0");
        twoKeyConfig.setValueByPath("FirstPageTwoKeyWordQuota", "0");
        instance.inputMethodEngine(ic)->setConfigForInputMethod(
            *instance.inputMethodEntry(ic), twoKeyConfig);
        type("bh");
        list = ic->inputPanel().candidateList();
        const auto initialRoots = roots(ic);
        std::vector<const CandidateWord *> eligible;
        bool sawSymbol = false;
        bool sawWord = false;
        for (int index = 0; index < list->toBulk()->totalSize(); ++index) {
            const auto &word = list->toBulk()->candidateFromAll(index);
            if (word.sourceCandidate()) sawSymbol = true;
            else if (utf8::length(word.text().toString()) > 1) sawWord = true;
            else if (!word.isDeferredFallback()) eligible.push_back(&word);
        }
        FCITX_ASSERT(sawSymbol && sawWord && eligible.size() >= 7);
        const auto *excluded = *std::ranges::find_if(initialRoots, [](const auto *word) {
            return utf8::length(word->text().toString()) > 1;
        });
        prefix = {excluded};
        FCITX_ASSERT(!pinyin->call<IPinyinEngine::setCandidateViewport>(
            ic, 1, prefix, nullptr, false));
        for (const int capacity : {7, 5, 6, 5, 7, 5}) {
            prefix.assign(eligible.begin(), eligible.begin() + capacity);
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, capacity, prefix, nullptr, false));
            FCITX_ASSERT(roots(ic) == initialRoots && list->size() == capacity);
            for (int index = 0; index < capacity; ++index)
                FCITX_ASSERT(&list->candidate(index) == prefix[index]);
            verifyPolicy(ic, capacity);
        }
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
            ic, 0, std::vector<const CandidateWord *>{}, nullptr, true));
        verifyPolicy(ic, 7);
        for (int index = 0; index < list->size(); ++index)
            FCITX_ASSERT(&list->candidate(index) == eligible[index]);
        twoKeyConfig.setValueByPath("FirstPageSymbolQuota", "-1");
        twoKeyConfig.setValueByPath("FirstPageTwoKeyWordQuota", "-1");
        instance.inputMethodEngine(ic)->setConfigForInputMethod(
            *instance.inputMethodEntry(ic), twoKeyConfig);

        // With symbols disabled, abbreviation paging still maps sparse native
        // indices; promoting a page hint must never mutate the bulk order.
        ic->reset();
        instance.setCurrentInputMethod(ic, "shuangpin", true);
        configure(false);
        type("wum");
        FCITX_ASSERT(pinyin->call<IPinyinEngine::candidateViewportPolicyEnabled>(ic));
        list = ic->inputPanel().candidateList();
        const CandidateWord *bestAbbreviation = nullptr;
        for (int index = 0; index < list->toBulk()->totalSize(); ++index) {
            const auto *word = &list->toBulk()->candidateFromAll(index);
            if (word->isBestAbbreviation()) bestAbbreviation = word;
        }
        FCITX_ASSERT(bestAbbreviation);
        const auto abbreviationText = bestAbbreviation->text().toString();
        for (int index = 0; index < 6; ++index)
            list->toModifiable()->insert(index,
                std::make_unique<DisplayOnlyCandidateWord>(Text("prefix" + std::to_string(index))));
        instance.postEvent(flush);
        list = ic->inputPanel().candidateList();
        const auto bulkBefore = roots(ic);
        FCITX_ASSERT(std::find(bulkBefore.begin(), bulkBefore.begin() + 3,
                              bestAbbreviation) == bulkBefore.begin() + 3);
        for (int index = 0; index < list->size(); ++index)
            FCITX_ASSERT(&list->candidate(index) == bulkBefore[index]);
        verifyPolicy(ic, 3);
        prefix = {bulkBefore.front(), bestAbbreviation};
        FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(ic, 2, prefix, nullptr, false));
        FCITX_ASSERT(roots(ic) == bulkBefore);
        FCITX_ASSERT(&list->candidate(1) == bestAbbreviation);
        verifyPolicy(ic, 2);
        const auto bestIndex = std::find(bulkBefore.begin(), bulkBefore.end(), bestAbbreviation) - bulkBefore.begin();
        FCITX_ASSERT(bestIndex >= 6);
        FCITX_ASSERT(&list->toBulk()->candidateFromAll(bestIndex) == bestAbbreviation);
        frontend->call<ITestFrontend::pushCommitExpectation>(abbreviationText);
        list->toBulk()->candidateFromAll(bestIndex).select(ic);
        FCITX_ASSERT(!ic->inputPanel().candidateList());

        // An invalid pair keeps vowel-initial abbreviations and all of its
        // correction readings, without exposing single-key prefix candidates.
        configure(false);
        RawConfig invalidPairConfig;
        instance.inputMethodEngine(ic)->getConfigForInputMethod(
            *instance.inputMethodEntry(ic))->save(invalidPairConfig);
        invalidPairConfig.setValueByPath("Fuzzy/Correction", "QWERTY");
        invalidPairConfig.setValueByPath("PinyinAnnotation", "Always show");
        instance.inputMethodEngine(ic)->setConfigForInputMethod(
            *instance.inputMethodEntry(ic), invalidPairConfig);
        ic->reset();
        type("qo");
        list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list && list->toBulk() && list->toTabbed());
        std::unordered_set<std::string> correctionReadings;
        for (const auto &action : list->toTabbed()->tabActions()) {
            if (action.text() == "qi" || action.text() == "qie" ||
                action.text() == "wo") {
                correctionReadings.insert(action.text());
            }
        }
        FCITX_ASSERT(correctionReadings.size() == 3);
        std::unordered_set<std::string> candidateReadings;
        bestAbbreviation = nullptr;
        int invalidPairAbbreviationIndex = -1;
        size_t singleCandidates = 0;
        for (int index = 0; index < list->toBulk()->totalSize(); ++index) {
            const auto &word = list->toBulk()->candidateFromAll(index);
            if (word.isBestAbbreviation()) {
                FCITX_ASSERT(!bestAbbreviation);
                bestAbbreviation = &word;
                invalidPairAbbreviationIndex = index;
            }
            if (utf8::length(word.text().toString()) != 1) continue;
            const auto reading = word.comment().toString();
            auto plain = reading;
            const auto readings = instance.addonManager().addon("pinyinhelper")
                ->call<IPinyinHelper::fullLookup>(utf8::getChar(word.text().toString()));
            for (const auto &[toned, untoned, tone] : readings) {
                if (reading == "(" + toned + ")") plain = "(" + untoned + ")";
            }
            FCITX_ASSERT(plain == "(qi)" || plain == "(qie)" ||
                         plain == "(wo)") << word.text() << " " << reading;
            candidateReadings.insert(plain);
            ++singleCandidates;
        }
        FCITX_ASSERT(candidateReadings.size() == correctionReadings.size());
        FCITX_ASSERT(singleCandidates > 3);
        FCITX_ASSERT(bestAbbreviation);
        int ordinal = 0;
        for (const auto *word : roots(ic)) {
            if (ordinal == list->size()) break;
            if (!word->isDeferredFallback())
                FCITX_ASSERT(&list->candidate(ordinal++) == word);
        }
        verifyPolicy(ic, 3);
        frontend->call<ITestFrontend::pushCommitExpectation>(
            bestAbbreviation->text().toString());
        list->toBulk()->candidateFromAll(invalidPairAbbreviationIndex).select(ic);
        FCITX_ASSERT(!ic->inputPanel().candidateList());
        // Automatic floating pages must not promote rare spell completions
        // into the slots vacated by deferred abbreviations.
        for (const bool symbols : {false, true}) {
            ic->reset();
            instance.setCurrentInputMethod(ic, "shuangpin", true);
            configure(symbols);
            RawConfig spellConfig;
            instance.inputMethodEngine(ic)->getConfigForInputMethod(
                *instance.inputMethodEntry(ic))->save(spellConfig);
            spellConfig.setValueByPath("PageSize", "6");
            spellConfig.setValueByPath("SpellEnabled", "True");
            instance.inputMethodEngine(ic)->setConfigForInputMethod(
                *instance.inputMethodEntry(ic), spellConfig);
            type("yw");
            list = ic->inputPanel().candidateList();
            const auto *rareEnglish = find(ic, "ywca");
            const auto bulkBefore = roots(ic);
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, 0, std::vector<const CandidateWord *>{}, nullptr, true));
            for (int index = 0; index < list->size(); ++index)
                FCITX_ASSERT(&list->candidate(index) != rareEnglish);
            FCITX_ASSERT(roots(ic) == bulkBefore);
            verifyPolicy(ic, 6);
        }
        // A two-key pure abbreviation belongs to both categories. Either
        // zero suppresses it, and even an entirely deferred list is pageable.
        for (const auto *key : {"FirstPageTwoKeyWordQuota", "FirstPageAbbreviationQuota",
                                "FirstPageCorrectionQuota"}) {
            configure(false);
            RawConfig limits;
            auto *engine = instance.inputMethodEngine(ic);
            const auto &entry = *instance.inputMethodEntry(ic);
            engine->getConfigForInputMethod(entry)->save(limits);
            limits.setValueByPath("SpellEnabled", "False");
            limits.setValueByPath("FirstPageAbbreviationQuota", "-1");
            limits.setValueByPath("FirstPageTwoKeyWordQuota", "-1");
            limits.setValueByPath("FirstPageCorrectionQuota", "-1");
            limits.setValueByPath(key, "0");
            engine->setConfigForInputMethod(entry, limits);
            const bool correction = std::string_view(key) == "FirstPageCorrectionQuota";
            type(correction ? "fqyi" : "ks");
            list = ic->inputPanel().candidateList();
            const auto target = [&](const CandidateWord &word) {
                return correction ? pinyin->call<IPinyinEngine::candidateIsShuangpinCorrection>(&word)
                                  : word.isAbbreviation() && utf8::length(word.text().toString()) > 1;
            };
            for (int j = 0; j < list->size(); ++j) FCITX_ASSERT(!target(list->candidate(j)));
            FCITX_ASSERT(pinyin->call<IPinyinEngine::filterAndroidCandidates>(ic, target));
            FCITX_ASSERT(list->toBulk()->totalSize() > 0) << key;
            FCITX_ASSERT(list->size() == 0 && list->cursorIndex() == -1);
            FCITX_ASSERT(list->toPageable()->hasNext());
            verifyPolicy(ic, 3);
            list->toPageable()->next();
            FCITX_ASSERT(list->size() > 0 && list->cursorIndex() == 0);
            FCITX_ASSERT(target(list->candidate(0)));
            const auto text = list->candidate(0).text().toString();
            frontend->call<ITestFrontend::pushCommitExpectation>(text);
            type("1");
            FCITX_ASSERT(!ic->inputPanel().candidateList());
            limits.setValueByPath(key, "-1");
            engine->setConfigForInputMethod(entry, limits);
        }

        // A rare long-word completion must not fill the floating homepage
        // when an exact initial abbreviation is available.
        for (const bool symbols : {false, true}) {
            configure(symbols);
            RawConfig completionConfig;
            instance.inputMethodEngine(ic)->getConfigForInputMethod(
                *instance.inputMethodEntry(ic))->save(completionConfig);
            completionConfig.setValueByPath("PageSize", "6");
            completionConfig.setValueByPath("LongWordLengthLimit", "3");
            completionConfig.setValueByPath("ShuangpinInitialFuzzy", "True");
            completionConfig.setValueByPath("PartialSpLength", "2");
            completionConfig.setValueByPath("WordCandidateLimit", "22");
            instance.inputMethodEngine(ic)->setConfigForInputMethod(
                *instance.inputMethodEntry(ic), completionConfig);
            type("wsm");
            list = ic->inputPanel().candidateList();
            const auto *completion = find(ic, "威斯敏斯特");
            const auto *why = find(ic, "为什么");
            FCITX_ASSERT(why->isBestAbbreviation());
            const auto bulkBefore = roots(ic);
            FCITX_ASSERT(pinyin->call<IPinyinEngine::setCandidateViewport>(
                ic, 0, std::vector<const CandidateWord *>{}, nullptr, true));
            bool bestVisible = false;
            for (int index = 0; index < list->size(); ++index) {
                FCITX_ASSERT(&list->candidate(index) != completion);
                bestVisible |= &list->candidate(index) == why;
            }
            FCITX_ASSERT(bestVisible);
            FCITX_ASSERT(roots(ic) == bulkBefore);
            verifyPolicy(ic, 6);
        }
        instance.exit();
    });
    instance.exec();
}
