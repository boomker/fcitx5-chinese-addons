/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "candidatebalance.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <fcitx-utils/charutils.h>
#include <iterator>
#include <span>
#include <string_view>
#include <utility>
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

} // namespace

std::vector<CandidatePlacement>
placeCandidatesInOrder(std::span<const CandidateInfo> candidates) {
    std::vector<CandidatePlacement> result;
    result.reserve(candidates.size());
    for (size_t i = 0; i < candidates.size(); ++i)
        result.push_back({i, candidates[i].hasSymbol});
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
                           size_t capacity,
                           const FirstPageCandidateQuotas &quotas) {
    capacity = std::min(capacity, candidates.size());
    std::vector<size_t> front;
    front.reserve(candidates.size());
    std::vector<bool> selected(candidates.size(), false);
    std::vector<size_t> fixed;
    size_t symbols = 0;
    size_t english = 0;
    size_t abbreviations = 0;
    size_t corrections = 0;
    size_t chineseWords = 0;
    const auto within = [](const std::optional<size_t> &limit, size_t used) {
        return !limit || used < *limit;
    };
    for (size_t index = 0; index < candidates.size(); ++index) {
        const auto &candidate = candidates[index];
        if (candidate.fixed) {
            fixed.push_back(index);
            selected[index] = true;
            continue;
        }
        if (candidate.deferredFallback ||
            (candidate.source &&
             (*candidate.source >= index || !selected[*candidate.source])))
            continue;
        // Reserve just one slot for a visible exact spelling. Keep earlier
        // symbols in place unless this one actually exhausts the quota.
        if (candidate.preferredSymbol && symbols &&
            !within(quotas.symbols, symbols) &&
            front.size() + fixed.size() <= capacity) {
            auto last =
                std::find_if(front.rbegin(), front.rend(),
                             [&](size_t i) { return candidates[i].symbol; });
            selected[*last] = false;
            front.erase(std::prev(last.base()));
            --symbols;
        }
        const bool allowed =
            (!candidate.symbol || within(quotas.symbols, symbols)) &&
            (!candidate.mixedPinyinEnglish ||
             within(quotas.mixedPinyinEnglish, english)) &&
            (!candidate.pureAbbreviation ||
             within(quotas.pureAbbreviations, abbreviations)) &&
            (!candidate.correction ||
             within(quotas.corrections, corrections)) &&
            (!candidate.twoKeyChineseWord ||
             within(quotas.twoKeyChineseWords, chineseWords));
        if (allowed) {
            selected[index] = true;
            front.push_back(index);
            symbols += candidate.symbol;
            english += candidate.mixedPinyinEnglish;
            abbreviations += candidate.pureAbbreviation;
            corrections += candidate.correction;
            chineseWords += candidate.twoKeyChineseWord;
        }
    }
    // Fill gaps before a pin from the next movable items. If there are not
    // enough eligible items, compact the remaining pins without empty slots.
    std::vector<size_t> order;
    order.reserve(candidates.size());
    const auto count = fixed.size() + front.size();
    size_t next = 0;
    size_t pin = 0;
    size_t overflow = std::lower_bound(fixed.begin(), fixed.end(), count) - fixed.begin();
    for (size_t j = 0; j < count; ++j) {
        if (pin < fixed.size() && fixed[pin] == j) {
            order.push_back(fixed[pin++]);
        } else if (next < front.size()) {
            order.push_back(front[next++]);
        } else {
            order.push_back(fixed[overflow++]);
        }
    }
    // Filling a skipped slot must not put a generated symbol before its
    // pinned source. Prefer a later independent root for that slot.
    if (!fixed.empty()) {
        std::fill(selected.begin(), selected.end(), false);
        for (auto it = order.begin(); it != order.end(); ++it) {
            const auto source = candidates[*it].source;
            if (source && !selected[*source]) {
                // Prefer a standalone root so its own symbols do not get
                // stranded behind the pin. Out-of-range pins can fill gaps.
                auto root = order.end();
                for (auto pos = it + 1; pos != order.end(); ++pos) {
                    const auto index = *pos;
                    if ((candidates[index].fixed && index < count) ||
                        candidates[index].source) continue;
                    if (root == order.end()) root = pos;
                    if (index + 1 == candidates.size() ||
                        candidates[index + 1].source != index) {
                        root = pos;
                        break;
                    }
                }
                if (root != order.end()) {
                    // Rotate only the movable entries. A swap would reverse
                    // siblings when two symbols precede the next free root.
                    auto displaced = *root;
                    for (auto slot = it; slot != root + 1; ++slot) {
                        if (!candidates[*slot].fixed || *slot >= count)
                            std::swap(displaced, *slot);
                    }
                } else {
                    const auto parent = std::find(it + 1, order.end(), *source);
                    // No root can fill the gap. Compact the conflicting
                    // range in native order, preserving earlier pins too.
                    std::sort(it, parent + 1);
                }
            }
            selected[*it] = true;
        }
    }
    const auto length = std::min(capacity, order.size());
    order.resize(length);
    std::fill(selected.begin(), selected.end(), false);
    for (const auto index : order) selected[index] = true;
    for (size_t index = 0; index < candidates.size(); ++index)
        if (!selected[index]) order.push_back(index);
    return {std::move(order), length};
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

} // namespace fcitx
