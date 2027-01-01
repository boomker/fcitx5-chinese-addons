/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "../im/pinyin/candidatebalance.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fcitx-utils/log.h>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using namespace fcitx;

namespace {

using Kind = CandidateKind;

void testEveryCandidateIsPlacedOnce() {
    constexpr Kind kinds[] = {
        Kind::Single,      Kind::LooseSingle,  Kind::Phrase,
        Kind::Sentence,    Kind::LoosePhrase,  Kind::CommonEnglish,
        Kind::RareEnglish, Kind::PinnedSingle, Kind::PinnedPhrase};
    uint32_t seed = 20261117;
    const auto next = [&seed]() {
        seed = seed * 1664525 + 1013904223;
        return seed >> 16;
    };
    for (size_t size = 0; size < 40; size++) {
        std::vector<CandidateInfo> infos;
        for (size_t i = 0; i < size; i++) {
            infos.push_back({kinds[next() % std::size(kinds)],
                             next() % 3 == 0});
        }
        const auto placements = placeCandidatesInOrder(infos);
        FCITX_ASSERT(placements.size() == size);
        for (size_t j = 0; j < size; ++j) {
            FCITX_ASSERT(placements[j].index == j);
            FCITX_ASSERT(placements[j].foldSymbols == infos[j].hasSymbol);
        }
    }
}

void testNativeOrderAndDeferral() {
    std::vector<FirstPageCandidateInfo> items(9);
    items[0].correction = true;
    items[1].pureAbbreviation = true;
    items[2].symbol = true;
    items[2].source = 1;
    items[3].symbol = true;
    items[3].source = 1;
    items[4].fixed = true;
    items[7].pureAbbreviation = true;
    items[8].correction = true;
    for (size_t size = 0; size <= items.size(); ++size) {
        const auto plan = abbreviationFirstPageOrder(items, size);
        FCITX_ASSERT(plan.firstPageSize == size);
        FCITX_ASSERT(std::ranges::is_sorted(plan.indices));
    }
    FirstPageCandidateQuotas quotas;
    quotas.pureAbbreviations = 0;
    quotas.corrections = 0;
    const auto plan = abbreviationFirstPageOrder(items, 5, quotas);
    FCITX_ASSERT(plan.firstPageSize == 3);
    FCITX_ASSERT((plan.indices == std::vector<size_t>{5, 6, 4, 0, 1, 2, 3, 7, 8}));
    // A symbol cannot move into a gap ahead of its pinned source.
    std::vector<FirstPageCandidateInfo> pinned(4);
    pinned[0].deferredFallback = true;
    pinned[1].fixed = true;
    pinned[2].source = 1;
    pinned[2].symbol = true;
    const auto pinnedPage = abbreviationFirstPageOrder(pinned, 3);
    FCITX_ASSERT((pinnedPage.indices == std::vector<size_t>{3, 1, 2, 0}));

    // Moving a later root across a fixed slot must preserve both symbols.
    pinned.resize(5);
    pinned[0].deferredFallback = false;
    pinned[0].mixedPinyinEnglish = true;
    pinned[3] = pinned[2];
    quotas.mixedPinyinEnglish = 0;
    const auto pair = abbreviationFirstPageOrder(pinned, 5, quotas);
    FCITX_ASSERT(pair.firstPageSize == 4);
    FCITX_ASSERT((pair.indices == std::vector<size_t>{4, 1, 2, 3, 0}));

    // An unaccompanied root can fill the gap without splitting either group.
    pinned.resize(7);
    pinned[5].source = 4;
    pinned[5].symbol = true;
    const auto groups = abbreviationFirstPageOrder(pinned, 6, quotas);
    FCITX_ASSERT((groups.indices == std::vector<size_t>{6, 1, 2, 3, 4, 5, 0}));
    // A pin past the compacted end must not interrupt the two siblings.
    pinned[4].mixedPinyinEnglish = true;
    pinned[6].fixed = true;
    const auto overflow = abbreviationFirstPageOrder(pinned, 4, quotas);
    FCITX_ASSERT((overflow.indices == std::vector<size_t>{6, 1, 2, 3, 0, 4, 5}));

    // No movable word can fill the gap. Compact both pins in native order
    // instead of moving the second pin and its symbol ahead of the first.
    std::vector<FirstPageCandidateInfo> consecutive(4);
    consecutive[0].mixedPinyinEnglish = true;
    consecutive[1].fixed = consecutive[2].fixed = true;
    consecutive[3].source = 2;
    consecutive[3].symbol = true;
    for (size_t capacity : {2, 3, 4}) {
        const auto compact = abbreviationFirstPageOrder(consecutive, capacity, quotas);
        FCITX_ASSERT(compact.firstPageSize == std::min<size_t>(capacity, 3));
        if (capacity == 2) {
            FCITX_ASSERT((compact.indices == std::vector<size_t>{1, 2, 0, 3}));
        } else {
            FCITX_ASSERT((compact.indices == std::vector<size_t>{1, 2, 3, 0}));
        }
    }

    for (auto &item : items) item.deferredFallback = true;
    items[4].fixed = false;
    const auto empty = abbreviationFirstPageOrder(items, 4);
    FCITX_ASSERT(!empty.firstPageSize && empty.indices.size() == items.size());
    FCITX_ASSERT(std::ranges::is_sorted(empty.indices));
}

void testAbbreviationOrderIsCompleteAndStable() {
    uint32_t seed = 9173;
    const auto next = [&] { seed = seed * 1664525 + 1013904223; return seed; };
    for (size_t iteration = 0; iteration < 500; ++iteration) {
        std::vector<FirstPageCandidateInfo> candidates(next() % 40 + 1);
        for (auto &candidate : candidates) {
            candidate.fixed = next() % 5 == 0;
            candidate.pureAbbreviation = next() % 4 == 0;
            candidate.deferredFallback = !candidate.fixed && next() % 11 == 0;
            candidate.correction = next() % 7 == 0;
            candidate.twoKeyChineseWord = next() % 3 == 0;
        }
        FirstPageCandidateQuotas quotas;
        quotas.pureAbbreviations = next() % 4;
        quotas.corrections = next() % 3;
        quotas.twoKeyChineseWords = next() % 5;
        const auto capacity = next() % 12;
        const auto plan = abbreviationFirstPageOrder(candidates, capacity, quotas);
        const auto &order = plan.indices;
        FCITX_ASSERT(order.size() == candidates.size());
        auto sorted = order;
        std::ranges::sort(sorted);
        for (size_t i = 0; i < sorted.size(); ++i) {
            FCITX_ASSERT(sorted[i] == i);
            if (candidates[i].fixed && i < plan.firstPageSize) FCITX_ASSERT(order[i] == i);
        }
        FCITX_ASSERT(plan.firstPageSize <= capacity);
        for (size_t j = 0; j < plan.firstPageSize; ++j)
            FCITX_ASSERT(!candidates[order[j]].deferredFallback);
        FCITX_ASSERT(std::is_sorted(order.begin() + plan.firstPageSize, order.end()));
    }
}

void testCommonShortEnglishWord() {
    for (std::string_view word :
         {"ok", "hi", "is", "the", "you", "app", "that", "okay", "OK", "Yes"}) {
        FCITX_ASSERT(isCommonShortEnglishWord(word)) << word;
    }
    for (std::string_view word :
         {"", "a", "kshatriya", "hello", "tha", "apt", "wo", "de", "ca", "al",
          "o k", "ok!", "你好", "空"}) {
        FCITX_ASSERT(!isCommonShortEnglishWord(word)) << word;
    }
}

} // namespace

void testPreferredCorrectionPreservesIntermediatePinnedSlots() {
    std::vector<CandidateInfo> infos(6);
    infos[1].kind = CandidateKind::PinnedPhrase;
    infos[4].kind = CandidateKind::PinnedSingle;
    std::vector<CandidatePlacement> order{
        {0, false}, {1, true}, {2, false},
        {3, true}, {4, false}, {5, false}};
    FCITX_ASSERT(promoteCandidatePreservingPins(order, infos, 5));
    const std::vector<CandidatePlacement> expected{
        {5, false}, {1, true}, {0, false},
        {2, false}, {4, false}, {3, true}};
    FCITX_ASSERT(order == expected);
    FCITX_ASSERT(promoteCandidatePreservingPins(order, infos, 5));
    FCITX_ASSERT(order == expected);
    FCITX_ASSERT(!promoteCandidatePreservingPins(order, infos, 1));
    FCITX_ASSERT(!promoteCandidatePreservingPins(order, infos, 100));
    FCITX_ASSERT(order == expected);
    infos[5].kind = CandidateKind::PinnedPhrase;
    FCITX_ASSERT(!promoteCandidatePreservingPins(order, infos, 3));
    FCITX_ASSERT(order == expected);
    std::vector<CandidatePlacement> empty;
    FCITX_ASSERT(!promoteCandidatePreservingPins(empty, infos, 0));
}

void testFirstPageQuotasKeepOrderAndEveryCandidate() {
    std::vector<FirstPageCandidateInfo> candidates(8);
    candidates[1].symbol = true;
    candidates[2].symbol = true;
    candidates[3].mixedPinyinEnglish = true;
    candidates[4].mixedPinyinEnglish = true;
    candidates[5].pureAbbreviation = true;
    candidates[6].correction = true;
    candidates[7].twoKeyChineseWord = true;
    candidates[7].pureAbbreviation = true;

    auto plan = abbreviationFirstPageOrder(candidates, 4);
    FCITX_ASSERT((plan.indices == std::vector<size_t>{0, 1, 2, 3, 4, 5, 6, 7}));
    FCITX_ASSERT(plan.firstPageSize == 4);

    FirstPageCandidateQuotas zero;
    zero.symbols = 0;
    zero.mixedPinyinEnglish = 0;
    zero.pureAbbreviations = 0;
    zero.corrections = 0;
    zero.twoKeyChineseWords = 0;
    plan = abbreviationFirstPageOrder(candidates, 4, zero);
    FCITX_ASSERT((plan.indices == std::vector<size_t>{0, 1, 2, 3, 4, 5, 6, 7}));
    FCITX_ASSERT(plan.firstPageSize == 1);

    FirstPageCandidateQuotas one;
    one.symbols = 1;
    one.mixedPinyinEnglish = 1;
    one.pureAbbreviations = 1;
    one.corrections = 1;
    one.twoKeyChineseWords = 1;
    plan = abbreviationFirstPageOrder(candidates, 8, one);
    FCITX_ASSERT((std::vector<size_t>(plan.indices.begin(),
                                      plan.indices.begin() + plan.firstPageSize) ==
                  std::vector<size_t>{0, 1, 3, 5, 6}));

    // An over-limit overlap does not spend another category's allowance.
    std::vector<FirstPageCandidateInfo> overlap(4);
    overlap[0].symbol = overlap[0].mixedPinyinEnglish = true;
    overlap[1].mixedPinyinEnglish = true;
    overlap[2].symbol = true;
    FirstPageCandidateQuotas independent;
    independent.symbols = 0;
    independent.mixedPinyinEnglish = 1;
    plan = abbreviationFirstPageOrder(overlap, 3, independent);
    FCITX_ASSERT((std::vector<size_t>(plan.indices.begin(),
                                      plan.indices.begin() + plan.firstPageSize) ==
                  std::vector<size_t>{1, 3}));

    // An exact English spelling gets one competing slot only while both
    // it and its first symbol are eligible. Preserve the complete bulk tail.
    std::vector<FirstPageCandidateInfo> learned(6);
    learned[1].symbol = true;
    learned[1].source = 0;
    learned[2].mixedPinyinEnglish = true;
    learned[3].symbol = learned[3].preferredSymbol = true;
    learned[3].source = 2;
    learned[4].symbol = true;
    learned[4].source = 2;
    const auto check = [&](size_t size, const std::vector<size_t> &indices) {
        const auto result =
            abbreviationFirstPageOrder(learned, learned.size(), one);
        FCITX_ASSERT(result.firstPageSize == size && result.indices == indices)
            << result.firstPageSize << result.indices;
    };
    check(4, {0, 2, 3, 5, 1, 4});
    learned[0].fixed = true;
    check(4, {0, 2, 3, 5, 1, 4});
    learned[0].fixed = false;
    const auto narrow = abbreviationFirstPageOrder(learned, 2, one);
    FCITX_ASSERT(narrow.firstPageSize == 2 &&
                 std::ranges::is_sorted(narrow.indices));
    one.symbols = 0;
    check(3, {0, 2, 5, 1, 3, 4});
    one.symbols.reset();
    check(6, {0, 1, 2, 3, 4, 5});
    one.symbols = 2;
    check(5, {0, 1, 2, 3, 5, 4});
    one.symbols = 1;
    one.mixedPinyinEnglish = 0;
    check(3, {0, 1, 5, 2, 3, 4});
    one.mixedPinyinEnglish = 1;
    learned[2].deferredFallback = true;
    check(3, {0, 1, 5, 2, 3, 4});
    learned[2].deferredFallback = false;
    learned[3].deferredFallback = true;
    check(4, {0, 1, 2, 5, 3, 4});
    learned[3].deferredFallback = false;
    learned[3].preferredSymbol = false;
    check(4, {0, 1, 2, 5, 3, 4});
    learned[2].mixedPinyinEnglish = false;
    check(4, {0, 1, 2, 5, 3, 4});

    FirstPageCandidateQuotas multiple;
    multiple.symbols = 2;
    multiple.mixedPinyinEnglish = 2;
    multiple.pureAbbreviations = 2;
    multiple.twoKeyChineseWords = 0;
    plan = abbreviationFirstPageOrder(candidates, 8, multiple);
    FCITX_ASSERT(plan.firstPageSize == 7);
    FCITX_ASSERT(std::ranges::is_sorted(plan.indices));

    // Explicit user placements remain visible even after a category is full.
    overlap[2].fixed = true;
    plan = abbreviationFirstPageOrder(overlap, 3, independent);
    FCITX_ASSERT((std::vector<size_t>(plan.indices.begin(),
                                      plan.indices.begin() + plan.firstPageSize) ==
                  std::vector<size_t>{1, 3, 2}));
    auto complete = plan.indices;
    std::ranges::sort(complete);
    for (size_t i = 0; i < complete.size(); ++i) FCITX_ASSERT(complete[i] == i);
}

int main() {
    testEveryCandidateIsPlacedOnce();
    testAbbreviationOrderIsCompleteAndStable();
    testNativeOrderAndDeferral();
    testFirstPageQuotasKeepOrderAndEveryCandidate();
    testPreferredCorrectionPreservesIntermediatePinnedSlots();
    testCommonShortEnglishWord();
    return 0;
}
