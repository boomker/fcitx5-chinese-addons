/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "candidatebalance.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fcitx-utils/charutils.h>
#include <initializer_list>
#include <iterator>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fcitx {

namespace {

// Everyday English words of two to four letters, sorted for binary search.
// They are the most frequent short entries of the spell dictionary, without
// names, abbreviations and tokenizer fragments such as "ca" or "wo".
constexpr std::string_view commonShortEnglishWords[] = {
    "able", "act",  "acts", "add",  "adds", "age",  "ages", "ago",  "aid",
    "air",  "all",  "also", "am",   "an",   "and",  "any",  "app",  "are",
    "area", "arm",  "army", "art",  "as",   "ask",  "asks", "at",   "aunt",
    "away", "baby", "back", "bad",  "bag",  "bags", "ball", "band", "bank",
    "bar",  "bars", "base", "be",   "bear", "beat", "bed",  "been", "beer",
    "bell", "belt", "bent", "best", "bet",  "big",  "bike", "bird", "bit",
    "blow", "blue", "boat", "body", "bone", "book", "born", "boss", "both",
    "bowl", "box",  "boy",  "boys", "bug",  "burn", "bus",  "busy", "but",
    "buy",  "by",   "bye",  "cake", "call", "calm", "came", "camp", "can",
    "car",  "card", "care", "cars", "case", "cash", "cast", "cat",  "cell",
    "city", "clay", "clip", "club", "coat", "code", "cold", "come", "cook",
    "cool", "copy", "core", "corn", "cost", "crew", "cry",  "cup",  "cups",
    "cut",  "cuts", "dad",  "dark", "data", "date", "dawn", "day",  "days",
    "dead", "deal", "dear", "debt", "deck", "deep", "deer", "desk", "did",
    "die",  "died", "diet", "dirt", "dish", "do",   "does", "dog",  "dogs",
    "done", "door", "down", "draw", "drew", "drop", "dry",  "due",  "dust",
    "duty", "each", "ear",  "earn", "ears", "ease", "east", "easy", "eat",
    "edge", "egg",  "eggs", "else", "end",  "ends", "era",  "even", "ever",
    "evil", "eye",  "eyes", "face", "fact", "fail", "fair", "fall", "fame",
    "fan",  "fans", "far",  "farm", "fast", "fat",  "fate", "fear", "feed",
    "feel", "fees", "feet", "fell", "felt", "few",  "file", "fill", "film",
    "find", "fine", "fire", "firm", "fish", "fit",  "five", "fix",  "flag",
    "flat", "flow", "fly",  "food", "foot", "for",  "form", "four", "fox",
    "free", "from", "fuel", "full", "fun",  "fund", "gain", "game", "gang",
    "gap",  "gas",  "gate", "gave", "gaze", "gear", "get",  "gets", "gift",
    "girl", "give", "glad", "go",   "goal", "goes", "gold", "golf", "gone",
    "good", "got",  "gray", "grew", "grow", "gun",  "guy",  "guys", "had",
    "hair", "half", "hall", "hand", "hang", "hard", "harm", "has",  "hat",
    "hate", "have", "he",   "head", "hear", "heat", "held", "help", "her",
    "here", "hero", "hey",  "hi",   "hide", "high", "hill", "him",  "his",
    "hit",  "hits", "hold", "hole", "holy", "home", "hope", "host", "hot",
    "hour", "how",  "huge", "hung", "hunt", "hurt", "ice",  "idea", "if",
    "ill",  "in",   "into", "iron", "is",   "it",   "item", "its",  "jazz",
    "job",  "jobs", "join", "joke", "joy",  "jump", "just", "keep", "kept",
    "key",  "kick", "kid",  "kids", "kind", "king", "kiss", "knee", "knew",
    "know", "lab",  "lack", "lady", "lake", "land", "last", "late", "law",
    "laws", "lay",  "lead", "left", "leg",  "legs", "less", "let",  "lie",
    "lies", "life", "lift", "like", "line", "link", "lips", "list", "live",
    "load", "loan", "long", "look", "lose", "loss", "lost", "lot",  "lots",
    "loud", "love", "low",  "luck", "mad",  "made", "mail", "main", "make",
    "male", "man",  "many", "map",  "mark", "mass", "math", "may",  "me",
    "meal", "mean", "meat", "meet", "men",  "mere", "mess", "mile", "milk",
    "mind", "mine", "miss", "mix",  "mom",  "mood", "moon", "more", "most",
    "move", "much", "must", "my",   "name", "navy", "near", "neck", "need",
    "net",  "new",  "news", "next", "nice", "nine", "no",   "none", "nose",
    "not",  "note", "now",  "odd",  "of",   "off",  "oh",   "oil",  "ok",
    "okay", "old",  "on",   "once", "one",  "ones", "only", "onto", "open",
    "or",   "our",  "out",  "oven", "over", "own",  "pace", "pack", "page",
    "paid", "pain", "pair", "pale", "palm", "pan",  "park", "part", "pass",
    "past", "path", "pay",  "peak", "pick", "pink", "plan", "play", "plus",
    "poll", "pool", "poor", "pop",  "port", "post", "pull", "pure", "push",
    "put",  "puts", "quit", "race", "rain", "rare", "rate", "raw",  "read",
    "real", "rear", "red",  "rely", "rest", "rice", "rich", "ride", "ring",
    "rise", "risk", "road", "rock", "role", "roll", "roof", "room", "root",
    "rose", "row",  "rule", "run",  "runs", "rush", "sad",  "safe", "said",
    "sale", "salt", "same", "sand", "save", "saw",  "say",  "says", "sea",
    "seat", "see",  "seek", "seem", "seen", "sees", "self", "sell", "send",
    "sent", "set",  "sets", "she",  "ship", "shop", "shot", "show", "shut",
    "sick", "side", "sign", "sing", "sir",  "sit",  "site", "sits", "six",
    "size", "skin", "sky",  "slow", "snow", "so",   "soft", "soil", "sold",
    "some", "son",  "song", "sons", "soon", "sort", "soul", "soup", "spot",
    "star", "stay", "step", "stir", "stop", "such", "suit", "sun",  "sure",
    "take", "talk", "tall", "tank", "tape", "task", "tax",  "tea",  "team",
    "tech", "tell", "ten",  "tend", "term", "test", "text", "than", "that",
    "the",  "them", "then", "they", "thin", "this", "thus", "tie",  "tied",
    "ties", "till", "time", "tiny", "tip",  "tips", "to",   "told", "tone",
    "too",  "took", "tool", "top",  "tour", "town", "tree", "trip", "true",
    "try",  "turn", "two",  "type", "unit", "up",   "upon", "us",   "use",
    "used", "uses", "van",  "vast", "very", "view", "vote", "wait", "wake",
    "walk", "wall", "want", "war",  "warm", "wars", "was",  "wash", "wave",
    "way",  "ways", "we",   "weak", "wear", "web",  "week", "well", "went",
    "were", "west", "wet",  "what", "when", "who",  "whom", "why",  "wide",
    "wife", "wild", "will", "win",  "wind", "wine", "wing", "wire", "wish",
    "with", "wolf", "wood", "word", "wore", "work", "wow",  "yard", "yeah",
    "year", "yes",  "yet",  "you",  "your", "zero", "zone"};

static_assert(std::ranges::is_sorted(commonShortEnglishWords));

bool isLoose(CandidateKind kind) {
    return kind == CandidateKind::LooseSingle ||
           kind == CandidateKind::LoosePhrase;
}

// Whether the candidate spells exactly the input, or was put in its place
// regardless of the input.
bool spellsInput(CandidateKind kind) {
    return !isLoose(kind) && kind != CandidateKind::RareEnglish;
}

// Whether the kind uses up the front page allowance for words.
bool isWord(CandidateKind kind) {
    switch (kind) {
    case CandidateKind::Phrase:
    case CandidateKind::Sentence:
    case CandidateKind::LoosePhrase:
    case CandidateKind::CommonEnglish:
    case CandidateKind::PinnedPhrase:
        return true;
    case CandidateKind::Single:
    case CandidateKind::LooseSingle:
    case CandidateKind::RareEnglish:
    case CandidateKind::PinnedSingle:
        break;
    }
    return false;
}

// The candidates in engine order, except that a guessed single character
// gives the lead to the first character or dictionary word the input spells.
std::vector<size_t> leadingOrder(std::span<const CandidateInfo> candidates) {
    std::vector<size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), size_t{0});
    if (candidates.empty() ||
        candidates.front().kind != CandidateKind::LooseSingle) {
        return order;
    }
    const auto lead =
        std::ranges::find_if(candidates, [](const CandidateInfo &candidate) {
            return candidate.kind == CandidateKind::Single ||
                   candidate.kind == CandidateKind::Phrase;
        });
    if (lead != candidates.end()) {
        const auto index = std::distance(candidates.begin(), lead);
        std::rotate(order.begin(), order.begin() + index,
                    order.begin() + index + 1);
    }
    return order;
}

// Counts the slots of the front page while candidates are placed.
class FrontPage {
public:
    explicit FrontPage(size_t size) : size_(size) {}

    bool full() const { return used_ >= size_; }

    // Only the first run of symbols may use a front-page slot. Other runs
    // wait until after the front page, without being folded into that run.
    CandidatePlacement place(size_t index, const CandidateInfo &candidate,
                             bool deferSymbols = false) {
        const auto deferredSymbolCount =
            deferSymbols && !candidate.hasSymbol
                ? std::min(candidate.symbolCount, candidate.attachedCount)
                : 0;
        used_ += 1 + candidate.attachedCount - deferredSymbolCount;
        const bool symbolOnFront =
            candidate.hasSymbol && !deferSymbols && !full();
        const bool foldSymbols = symbolOnFront && !hasSymbol_;
        const bool deferOtherSymbols = symbolOnFront && hasSymbol_;
        if (foldSymbols) {
            used_++;
            hasSymbol_ = true;
        }
        return {index, foldSymbols, deferSymbols || deferOtherSymbols};
    }

private:
    size_t size_;
    size_t used_ = 0;
    bool hasSymbol_ = false;
};

// Groups of the candidates behind the front page of a two key input, in
// their order.
enum RestGroup : size_t {
    RestPinned,
    RestSingle,
    RestPhrase,
    RestRareEnglish,
    RestLoose,
    RestGroupCount,
};

RestGroup restGroup(CandidateKind kind) {
    switch (kind) {
    case CandidateKind::PinnedSingle:
    case CandidateKind::PinnedPhrase:
        return RestPinned;
    case CandidateKind::Single:
        return RestSingle;
    case CandidateKind::Phrase:
    case CandidateKind::Sentence:
    case CandidateKind::CommonEnglish:
        return RestPhrase;
    case CandidateKind::RareEnglish:
        return RestRareEnglish;
    case CandidateKind::LooseSingle:
    case CandidateKind::LoosePhrase:
        break;
    }
    return RestLoose;
}

} // namespace

std::vector<CandidatePlacement>
balanceTwoKeyCandidates(std::span<const CandidateInfo> candidates,
                        const TwoKeyBalanceLimits &limits) {
    std::vector<CandidatePlacement> result;
    result.reserve(candidates.size());
    std::array<std::vector<size_t>, RestGroupCount> rest;

    FrontPage front(limits.frontSize);
    const auto exactSingles = static_cast<size_t>(std::ranges::count(
        candidates, CandidateKind::Single, &CandidateInfo::kind));
    const bool hasEnglishCandidate = std::ranges::any_of(
        candidates, [](const CandidateInfo &candidate) {
            return candidate.kind == CandidateKind::CommonEnglish &&
                   candidate.englishFirstPageEligible;
        });
    const auto pinnedPhrases = static_cast<size_t>(std::ranges::count(
        candidates, CandidateKind::PinnedPhrase, &CandidateInfo::kind));
    const bool hasChineseWord = std::ranges::any_of(
        candidates, [](const CandidateInfo &candidate) {
            return candidate.kind != CandidateKind::CommonEnglish &&
                   (isWord(candidate.kind) || candidate.bestAbbreviation);
        });
    const size_t primaryChineseWords =
        std::max(pinnedPhrases, hasChineseWord ? size_t{1} : size_t{0});
    const size_t primaryWords =
        primaryChineseWords + (hasEnglishCandidate ? 1 : 0);
    size_t primaryAttachedCount = 0;
    bool hasPrimaryChinese = false;
    bool hasPrimaryEnglish = false;
    for (const auto &candidate : candidates) {
        const bool primaryChinese =
            candidate.kind == CandidateKind::PinnedPhrase ||
            (!pinnedPhrases && !hasPrimaryChinese &&
             candidate.kind != CandidateKind::CommonEnglish &&
             (isWord(candidate.kind) || candidate.bestAbbreviation));
        const bool primaryEnglish =
            hasEnglishCandidate && !hasPrimaryEnglish &&
            candidate.kind == CandidateKind::CommonEnglish &&
            candidate.englishFirstPageEligible;
        if (!primaryChinese && !primaryEnglish)
            continue;
        const auto symbolsAttached =
            candidate.hasSymbol ? size_t{0} : candidate.symbolCount;
        primaryAttachedCount +=
            candidate.attachedCount -
            std::min(candidate.attachedCount, symbolsAttached);
        hasPrimaryChinese |= primaryChinese;
        hasPrimaryEnglish |= primaryEnglish;
    }
    const auto exactSinglesNeeded =
        limits.frontSize > primaryWords + primaryAttachedCount
            ? limits.frontSize - primaryWords - primaryAttachedCount
            : 0;
    const bool exactSinglesFillPage =
        limits.frontPhrases > 0 && primaryChineseWords > 0 &&
        exactSinglesNeeded > 0 &&
        exactSingles >= exactSinglesNeeded;
    const auto chineseWordLimit =
        exactSinglesFillPage
            ? std::min(limits.frontPhrases, primaryChineseWords)
            : limits.frontPhrases;
    size_t chineseWords = static_cast<size_t>(std::ranges::any_of(
        candidates, &CandidateInfo::bestAbbreviation));
    // Presentation can bring the best abbreviation onto the first page
    // from deeper in the list. It uses one of the word slots.
    size_t phrases =
        std::ranges::any_of(candidates, &CandidateInfo::bestAbbreviation);
    bool english = false;
    const auto placeOnFront = [&](size_t index) {
        const auto &candidate = candidates[index];
        if (isWord(candidate.kind) && !candidate.bestAbbreviation) {
            phrases++;
        }
        english |= candidate.kind == CandidateKind::CommonEnglish;
        const bool deferSymbols =
            exactSinglesFillPage && candidate.symbolCount > 0;
        result.push_back(front.place(index, candidate, deferSymbols));
        if (isWord(candidate.kind) &&
            candidate.kind != CandidateKind::CommonEnglish &&
            !candidate.bestAbbreviation) {
            ++chineseWords;
        }
    };

    // Whether a word was held back. Only the characters of the syllable may
    // overtake it, so the candidates the engine ranks below it wait as well.
    bool held = false;
    for (const auto index : leadingOrder(candidates)) {
        const auto &candidate = candidates[index];
        const auto kind = candidate.kind;
        const bool chineseWord =
            (isWord(kind) && kind != CandidateKind::CommonEnglish) ||
            candidate.bestAbbreviation;
        const bool deferredEnglish =
            kind == CandidateKind::CommonEnglish &&
            !candidate.englishFirstPageEligible;
        bool onFront = !front.full() && kind != CandidateKind::RareEnglish &&
                       !deferredEnglish &&
                       !(english && kind == CandidateKind::CommonEnglish);
        // A pinned word stays even when the allowance is used up.
        if (onFront && chineseWord && kind != CandidateKind::PinnedPhrase &&
            !candidate.bestAbbreviation &&
            ((exactSinglesFillPage && chineseWords >= chineseWordLimit) ||
             phrases >= limits.frontPhrases)) {
            onFront = false;
            held = true;
        }
        if (held && isLoose(kind)) {
            onFront = false;
        }
        if (onFront) {
            placeOnFront(index);
        } else {
            rest[restGroup(kind)].push_back(index);
        }
    }

    // Too few characters to fill the front page: the keys abbreviate a word
    // then, so the words that were held back take the room that is left.
    for (const auto group : {RestSingle, RestPhrase, RestLoose}) {
        std::erase_if(rest[group], [&](size_t index) {
            const auto &candidate = candidates[index];
            if (front.full() ||
                (candidate.kind == CandidateKind::CommonEnglish &&
                 (!candidate.englishFirstPageEligible || english))) {
                return false;
            }
            placeOnFront(index);
            return true;
        });
    }

    for (const auto &group : rest) {
        for (const auto index : group) {
            result.push_back(
                {index, false,
                 exactSinglesFillPage && candidates[index].symbolCount > 0});
        }
    }
    return result;
}

std::vector<CandidatePlacement>
placeCandidatesInOrder(std::span<const CandidateInfo> candidates,
                       size_t frontSize) {
    FrontPage front(frontSize);
    std::vector<CandidatePlacement> result;
    result.reserve(candidates.size());
    for (size_t i = 0; i < candidates.size(); ++i) {
        result.push_back(front.place(i, candidates[i]));
    }
    return result;
}

std::vector<CandidatePlacement>
arrangeCandidates(std::span<const CandidateInfo> candidates, size_t frontSize) {
    std::vector<CandidatePlacement> result;
    result.reserve(candidates.size());

    FrontPage front(frontSize);
    // Rare English words that are still waiting for their place.
    std::vector<size_t> waiting;
    const auto release = [&]() {
        for (const auto index : waiting) {
            result.push_back(front.place(index, candidates[index]));
        }
        waiting.clear();
    };
    auto pending =
        std::ranges::count_if(candidates, spellsInput, &CandidateInfo::kind);
    for (const auto index : leadingOrder(candidates)) {
        const auto &candidate = candidates[index];
        if (candidate.kind == CandidateKind::RareEnglish) {
            waiting.push_back(index);
            continue;
        }
        result.push_back(front.place(index, candidate));
        if (spellsInput(candidate.kind)) {
            pending--;
        }
        if (pending == 0 && front.full()) {
            release();
        }
    }
    release();
    return result;
}

bool promoteCandidatePreservingPins(
    std::span<CandidatePlacement> placements,
    std::span<const CandidateInfo> candidates, size_t preferredIndex) {
    if (placements.empty()) return false;
    const auto preferred = std::ranges::find(
        placements, preferredIndex, &CandidatePlacement::index);
    if (preferred == placements.end()) return false;
    const auto pinned = [&](const CandidatePlacement &placement) {
        const auto kind = candidates[placement.index].kind;
        return kind == CandidateKind::PinnedSingle ||
               kind == CandidateKind::PinnedPhrase;
    };
    if (pinned(placements.front()) || pinned(*preferred)) return false;
    auto displaced = *preferred;
    for (auto current = placements.begin(); current != preferred + 1; ++current) {
        if (!pinned(*current)) std::swap(displaced, *current);
    }
    return true;
}

FirstPageCandidateOrder
abbreviationFirstPageOrder(std::span<const FirstPageCandidateInfo> candidates,
                           size_t capacity) {
    const auto count = candidates.size();
    std::vector<size_t> order(count);
    std::iota(order.begin(), order.end(), size_t{0});
    const auto best = std::ranges::find_if(candidates, &FirstPageCandidateInfo::bestAbbreviation);
    const bool hasBest = best != candidates.end();
    const bool hasLua =
        std::ranges::any_of(candidates, &FirstPageCandidateInfo::luaCandidate);
    capacity = std::min(capacity, count);
    // A one-slot Lua page keeps the engine's leading source (or a learned
    // abbreviation already ranked first), instead of replacing it with a hint.
    if (!capacity || (capacity == 1 && (candidates.front().fallback || hasLua)) ||
        (!hasBest &&
         std::ranges::none_of(candidates,
                              &FirstPageCandidateInfo::deferredFallback)))
        return {std::move(order), capacity};
    const auto requestedCapacity = capacity;
    const auto bestIndex = static_cast<size_t>(best - candidates.begin());
    std::vector<bool> used(count, false);
    std::vector<bool> reserved(count, false);
    for (size_t index = 0; index < count; ++index) {
        if (candidates[index].fixed) used[index] = reserved[index] = true;
    }
    const auto fallback =
        hasBest && capacity >= 4
            ? std::ranges::find_if(candidates,
                                   &FirstPageCandidateInfo::fallback)
            : candidates.end();
    constexpr size_t fallbackSlot = 1;
    if (fallback != candidates.end() && !reserved[fallbackSlot]) {
        const auto index = static_cast<size_t>(fallback - candidates.begin());
        if (!candidates[index].fixed && index != bestIndex) {
            order[fallbackSlot] = index;
            used[index] = reserved[fallbackSlot] = true;
        }
    }
    std::vector<size_t> frontSlots;
    for (size_t index = 0; index < capacity; ++index)
        if (!reserved[index]) frontSlots.push_back(index);
    const auto delayed = [&](size_t index) {
        const auto &candidate = candidates[index];
        return candidate.deferredFallback ||
               (hasBest &&
                (candidate.rareEnglish ||
                 ((candidate.abbreviation || candidate.rareCompletion) &&
                  index != bestIndex)));
    };
    std::vector<size_t> front;
    for (size_t index = 0; index < count && front.size() < frontSlots.size(); ++index)
        if (!used[index] && !delayed(index)) front.push_back(index);
    // The only visible slot belongs to the leading eligible match.
    if (capacity > 1 && hasBest && !used[bestIndex] && !frontSlots.empty() &&
        std::ranges::find(front, bestIndex) == front.end()) {
        if (front.size() < frontSlots.size()) front.push_back(bestIndex);
        else front.back() = bestIndex;
    }
    for (size_t index = 0; index < front.size(); ++index) {
        order[frontSlots[index]] = front[index];
        used[front[index]] = reserved[frontSlots[index]] = true;
    }
    std::vector<size_t> rest;
    for (size_t index = 0; index < count; ++index)
        if (!used[index])
            rest.push_back(index);
    if (hasBest) {
        std::ranges::stable_partition(
            rest, [&](size_t index) { return !delayed(index); });
    }
    size_t next = 0;
    for (size_t index = 0; index < count; ++index)
        if (!reserved[index]) order[index] = rest[next++];
    size_t fixedBoundary = 0;
    for (size_t ordinal = 0; ordinal < capacity; ++ordinal)
        if (candidates[order[ordinal]].fixed) fixedBoundary = ordinal + 1;
    for (size_t ordinal = 0; ordinal < capacity; ++ordinal) {
        const auto index = order[ordinal];
        if (!candidates[index].fixed && !candidates[index].bestAbbreviation && delayed(index)) {
            // A fixed user slot outranks hiding an extra abbreviation needed
            // to occupy the preceding page position. No placeholders are added.
            capacity = std::max(ordinal, fixedBoundary);
            break;
        }
    }
    if (capacity < 4 && fallback != candidates.end()) {
        // Deferring extra abbreviations can leave fewer visible candidates
        // than the configured capacity. Recompute without a reserved recovery.
        std::vector<FirstPageCandidateInfo> unpinned(candidates.begin(), candidates.end());
        for (auto &candidate : unpinned) candidate.fallback = false;
        return abbreviationFirstPageOrder(unpinned, requestedCapacity);
    }
    // Reservations may split a Lua run, including at the page boundary. Move
    // those intruders before the visible run without changing page membership.
    // Identify runs in engine order; unrelated Lua runs must stay independent.
    if (!hasLua)
        return {std::move(order), capacity};
    std::vector<size_t> luaRuns(count, count);
    size_t run = count;
    for (size_t index = 0; index < count; ++index) {
        if (!candidates[index].luaCandidate) {
            run = count;
        } else {
            if (run == count) run = index;
            luaRuns[index] = run;
        }
    }
    std::vector<size_t> lastLuaPosition(count, 0);
    for (size_t position = 0; position < count; ++position) {
        const auto id = luaRuns[order[position]];
        if (id != count) lastLuaPosition[id] = position;
    }
    size_t activeRun = count;
    size_t runStart = 0;
    for (size_t position = 0; position < capacity; ++position) {
        const auto index = order[position];
        if (candidates[index].fixed) {
            // Explicit user slots still win over presentation hints.
            activeRun = count;
        } else if (const auto id = luaRuns[index]; id != count) {
            if (id != activeRun) {
                activeRun = id;
                runStart = position;
            }
        } else if (activeRun != count && position < lastLuaPosition[activeRun]) {
            std::rotate(order.begin() + runStart, order.begin() + position,
                        order.begin() + position + 1);
            ++runStart;
        } else {
            activeRun = count;
        }
    }
    return {std::move(order), capacity};
}

bool isCommonShortEnglishWord(std::string_view word) {
    constexpr size_t minLength = 2;
    constexpr size_t maxLength = 4;
    if (word.size() < minLength || word.size() > maxLength) {
        return false;
    }
    std::array<char, maxLength> buffer;
    std::ranges::transform(word, buffer.begin(), charutils::tolower);
    return std::ranges::binary_search(
        commonShortEnglishWords, std::string_view(buffer.data(), word.size()));
}

void FrequentEnglishWords::load(std::string_view data) {
    // About the 12000 most frequent words of the dictionary reach this
    // weight. Rarer ones are mostly names, abbreviations and obscure words.
    constexpr unsigned minWeight = 50000;
    constexpr size_t minLength = 5;
    constexpr std::string_view magic = "FSCD0000";

    words_.clear();
    // The magic is followed by the number of words, which is not needed.
    if (!data.starts_with(magic) ||
        data.size() < magic.size() + sizeof(uint32_t)) {
        return;
    }
    data.remove_prefix(magic.size() + sizeof(uint32_t));
    // Each entry is a little endian 16 bit weight and a NUL terminated word.
    while (data.size() > sizeof(uint16_t)) {
        const unsigned weight =
            static_cast<uint8_t>(data[0]) | static_cast<uint8_t>(data[1]) << 8;
        data.remove_prefix(sizeof(uint16_t));
        const auto length = data.find('\0');
        if (length == std::string_view::npos) {
            break;
        }
        if (weight >= minWeight && length >= minLength) {
            auto &word =
                words_.emplace_back(data.substr(0, length), weight).first;
            std::ranges::transform(word, word.begin(), charutils::tolower);
        }
        data.remove_prefix(length + 1);
    }
    std::ranges::sort(words_);
}

bool FrequentEnglishWords::contains(std::string_view word,
                                    bool automaticCompletion) const {
    // A short prefix can match many words. Limit homepage completions to
    // roughly the 4,000 most frequent longer words in the bundled dictionary.
    constexpr unsigned minCompletionWeight = 62000;
    auto key = std::pair{std::string(word),
                         automaticCompletion ? minCompletionWeight : 0u};
    std::ranges::transform(key.first, key.first.begin(), charutils::tolower);
    const auto match = std::ranges::lower_bound(words_, key);
    return match != words_.end() && match->first == key.first;
}

} // namespace fcitx
