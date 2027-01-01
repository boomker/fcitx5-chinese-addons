/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "candidatepresentation.h"
#include "candidatebalance.h"
#include "pinyincandidate.h"
#include <algorithm>
#include <fcitx-utils/utf8.h>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace fcitx {

PinyinCandidatePresentation::PinyinCandidatePresentation(
    std::shared_ptr<CommonCandidateList> original, const KeyList &selectionKeys,
    int configuredPageSize, int firstPageSize, bool foldSymbols,
    FirstPageCandidateQuotas quotas, bool twoKeyInput, bool shuangpinInput,
    FollowKeys followKeys, size_t fixedLiteralCount)
    : original_(std::move(original)),
      configuredPageSize_(configuredPageSize),
      requestedPageSize_(firstPageSize), pageSize_(configuredPageSize),
      foldSymbols_(foldSymbols), quotas_(std::move(quotas)),
      twoKeyInput_(twoKeyInput), shuangpinInput_(shuangpinInput),
      followKeys_(std::move(followKeys)), fixedLiteralCount_(fixedLiteralCount) {
    for (const auto &key : selectionKeys) {
        labels_.emplace_back(key.toString());
    }
    setBulk(this);
    setModifiable(this);
    setPageable(this);
    setBulkCursor(this);
    setCursorModifiable(this);
    setCursorMovable(this);
    setActionable(original_->toActionable());
    setTabbed(original_->toTabbed());
    refresh();
}

PinyinCandidatePresentation::~PinyinCandidatePresentation() = default;

PinyinCandidatePresentation::RawWordState
PinyinCandidatePresentation::rawState(const CandidateWord *word) const {
    const auto *symbol = dynamic_cast<const SymbolCandidateWord *>(word);
    const auto *source = word->sourceCandidate();
    return {word, word->text().toString(), word->comment().toString(),
            source, source ? source->text().toString() : std::string{},
            word->isPlaceHolder(), word->isDeferredFallback(),
            symbol ? symbol->foldedSymbols() : std::vector<std::string>{},
            symbol && symbol->isDeferredFromFirstPage()};
}

namespace {
bool sameText(const Text &text, std::string_view expected) {
    const auto size = text.size();
    for (size_t i = 0; i < size; ++i) {
        const auto &piece = text.stringAt(i);
        if (!expected.starts_with(piece)) return false;
        expected.remove_prefix(piece.size());
    }
    return expected.empty();
}
} // namespace

bool PinyinCandidatePresentation::RawWordState::matches(
    const CandidateWord &candidate) const {
    if (word != &candidate || placeholder != candidate.isPlaceHolder() ||
        !sameText(candidate.text(), text) || !sameText(candidate.comment(), comment))
        return false;
    if (deferred != candidate.isDeferredFallback() || source != candidate.sourceCandidate() ||
        (source && !sameText(source->text(), sourceText)))
        return false;
    const auto *symbol = dynamic_cast<const SymbolCandidateWord *>(&candidate);
    return symbol ? symbol->foldedSymbols() == foldedSymbols &&
                        symbol->isDeferredFromFirstPage() == deferredFromFirstPage
                  : foldedSymbols.empty() && !deferredFromFirstPage;
}

bool PinyinCandidatePresentation::dirty() const {
    const int size = original_->totalSize();
    if (dirty_ || rawState_.size() != static_cast<size_t>(size)) return true;
    for (int index = 0; index < size; ++index) {
        if (!rawState_[index].matches(original_->candidateFromAll(index)))
            return true;
    }
    return false;
}

uint64_t PinyinCandidatePresentation::generation(bool &current) const {
    current = !dirty();
    if (!current && !dirtyGenerationSeen_) {
        ++generation_;
        dirtyGenerationSeen_ = true;
    }
    return generation_;
}

void PinyinCandidatePresentation::filterOriginal(
    const std::function<bool(const CandidateWord &)> &filter) {
    if (removedWords_.empty() && !filter) {
        original_->clearFilter();
    } else {
        original_->setFilter([this, filter](const CandidateWord &word) {
            return !removedWords_.contains(&word) && (!filter || filter(word));
        });
    }
}

PinyinCandidatePresentation::WordIdentity
PinyinCandidatePresentation::identity(const CandidateWord *word) const {
    if (const auto *symbol = dynamic_cast<const SymbolCandidateWord *>(word)) {
        return {symbol->sourceCandidate(), symbol->text().toString()};
    }
    return {word, {}};
}

bool PinyinCandidatePresentation::setViewport(
    int firstPageSize, const std::vector<const CandidateWord *> &firstPage,
    const CandidateWord *firstSymbolSource, bool automaticSymbols) {
    std::vector<WordIdentity> stable;
    for (const auto *word : firstPage) stable.push_back(identity(word));
    if (!dirty() && requestedPageSize_ == firstPageSize &&
        firstPage_ == stable && firstSymbolSource_ == firstSymbolSource &&
        automaticSymbols_ == automaticSymbols) {
        return false;
    }
    requestedPageSize_ = firstPageSize;
    firstPage_ = std::move(stable);
    firstSymbolSource_ = firstSymbolSource;
    automaticSymbols_ = automaticSymbols;
    refresh(false);
    return true;
}

void PinyinCandidatePresentation::refresh(bool resetPage) {
    const int oldPage = page_;
    const bool oldCursorExplicit = cursorExplicit_;
    const auto oldAnchor = !resetPage && size() > 0
                               ? identity(&candidate(0)) : WordIdentity{};
    const auto oldCursor = !resetPage && (oldCursorExplicit || oldPage > 0) &&
                                   cursor_ >= 0 && cursor_ < totalSize()
                               ? identity(words_[cursor_])
                               : WordIdentity{};
    struct Symbol {
        const SymbolCandidateWord *original;
        std::string text;
    };
    struct Group {
        const CandidateWord *source;
        std::vector<Symbol> symbols;
        bool deferredFromFirstPage = false;
    };
    std::vector<const CandidateWord *> ordinary;
    std::vector<Group> groups;
    std::unordered_map<const CandidateWord *, size_t> groupIndices;
    rawState_.clear();
    for (int index = 0; index < original_->totalSize(); ++index) {
        const auto *word = &original_->candidateFromAll(index);
        rawState_.push_back(rawState(word));
        const auto *symbol = dynamic_cast<const SymbolCandidateWord *>(word);
        if (!symbol || !symbol->sourceCandidate()) {
            ordinary.push_back(word);
            continue;
        }
        const auto *source = symbol->sourceCandidate();
        auto [position, added] = groupIndices.emplace(source, groups.size());
        if (added) groups.push_back({source, {}, false});
        auto &group = groups[position->second];
        group.symbols.push_back({symbol, symbol->text().toString()});
        group.deferredFromFirstPage |= symbol->isDeferredFromFirstPage();
        for (const auto &text : symbol->foldedSymbols()) {
            group.symbols.push_back({symbol, text});
        }
    }

    pageSize_ = std::max(1, requestedPageSize_ > 0 ? requestedPageSize_
                                                : configuredPageSize_);
    // Plan the entire eligible prefix once. The horizontal row can be wider
    // than the configured floating page, so it measures this same sequence.
    struct Entry {
        WordIdentity id;
        const Group *group = nullptr;
        size_t offset = 0;
    };
    std::vector<Entry> entries;
    std::vector<FirstPageCandidateInfo> infos;
    entries.reserve(rawState_.size());
    infos.reserve(rawState_.size());
    std::unordered_set<const CandidateWord *> emitted;
    struct Follower {
        const CandidateWord *word;
        std::string_view text;
        std::string_view key;
    };
    std::vector<Follower> following;
    for (const auto *word : ordinary) {
        const auto *pinyin = dynamic_cast<const PinyinAbstractCandidateWord *>(word);
        const auto *lua = dynamic_cast<const LuaCandidateWord *>(word);
        if (!followKeys_.empty() && !lua && (!pinyin || pinyin->isCustomPhrase())) {
            const auto it = followKeys_.find(word->text().toString());
            if (it != followKeys_.end()) {
                following.push_back({word, it->first, it->second});
                continue;
            }
        }
        const auto source = entries.size();
        entries.push_back({identity(word)});
        FirstPageCandidateInfo info;
        info.fixed = source < fixedLiteralCount_ || (lua && lua->isCodeTrigger()) ||
                     (pinyin && pinyin->isCustomPhrase());
        info.deferredFallback = word->isDeferredFallback();
        const auto *spell = dynamic_cast<const SpellCandidateWord *>(word);
        info.mixedPinyinEnglish = spell != nullptr;
        info.pureAbbreviation = shuangpinInput_ && word->isAbbreviation();
        info.correction = shuangpinInput_ && pinyin && pinyin->isShuangpinCorrection();
        info.twoKeyChineseWord = twoKeyInput_ && pinyin &&
            pinyin->isPinyinCandidate() && utf8::length(word->text().toString()) > 1;
        infos.push_back(info);
        auto group = groupIndices.find(word);
        if (group == groupIndices.end()) continue;
        emitted.insert(word);
        const auto &symbols = groups[group->second];
        const size_t count = foldSymbols_ ? 1 : symbols.symbols.size();
        for (size_t j = 0; j < count; ++j) {
            entries.push_back({{word, symbols.symbols[j].text}, &symbols, j});
            FirstPageCandidateInfo child;
            child.symbol = true;
            child.preferredSymbol = j == 0 && spell && spell->preferSymbol();
            child.source = source;
            child.deferredFallback = symbols.deferredFromFirstPage;
            infos.push_back(child);
        }
    }
    auto plan = abbreviationFirstPageOrder(infos, infos.size(), quotas_);
    std::vector<size_t> bulkOrder;
    std::vector<bool> anchored;
    if (!following.empty()) {
        // Rank without followers first so they do not consume quotas.
        const auto baseSize = entries.size();
        const auto missing = baseSize + following.size();
        std::unordered_map<std::string_view, size_t> anchors;
        for (const auto &item : following) {
            anchors.emplace(item.key, missing);
            entries.push_back({identity(item.word)});
            infos.emplace_back();
        }
        // Resolve once against the full list. A spelling replaced by a custom
        // phrase can still be the anchor for another matched compact code.
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto &entry = entries[i];
            if (entry.group || entry.id.word->isPlaceHolder()) continue;
            auto it = i < baseSize ? anchors.find(entry.id.word->text().toString())
                                   : anchors.find(following[i - baseSize].text);
            if (it != anchors.end() && it->second == missing) it->second = i;
        }
        anchored.resize(entries.size());
        std::unordered_map<size_t, std::vector<size_t>> runs, children;
        for (size_t i = 0; i < following.size(); ++i) {
            const auto parent = anchors.at(following[i].key);
            anchored[baseSize + i] = parent != missing;
            auto &groups = parent < baseSize || parent == missing ? runs : children;
            groups[parent].push_back(baseSize + i);
        }
        if (!children.empty()) {
            // Each follower has one parent. Expand rooted chains in file order
            // without recursion, even for a long imported chain.
            std::vector<bool> placed(following.size());
            std::vector<size_t> pending;
            for (auto &[root, run] : runs) {
                pending.assign(run.rbegin(), run.rend());
                run.clear();
                while (!pending.empty()) {
                    const auto index = pending.back();
                    pending.pop_back();
                    placed[index - baseSize] = true;
                    run.push_back(index);
                    if (auto it = children.find(index); it != children.end()) {
                        pending.insert(pending.end(), it->second.rbegin(), it->second.rend());
                    }
                }
            }
            // Cycles have no root. Keep each remaining candidate once, in the
            // same stable fallback order as entries without a matching code.
            for (size_t i = 0; i < following.size(); ++i) {
                if (placed[i]) continue;
                anchored[baseSize + i] = false;
                runs[missing].push_back(baseSize + i);
            }
        }
        const auto insertFollowers = [&](std::vector<size_t> &order) {
            size_t fallback = 0;
            while (fallback < order.size() && infos[order[fallback]].fixed) ++fallback;
            std::vector<size_t> result;
            result.reserve(order.size() + following.size());
            const auto appendRun = [&](size_t index) {
                if (auto it = runs.find(index); it != runs.end()) {
                    result.insert(result.end(), it->second.begin(), it->second.end());
                }
            };
            for (size_t i = 0; i <= order.size(); ++i) {
                if (i == fallback) appendRun(missing);
                if (i == order.size()) break;
                result.push_back(order[i]);
                appendRun(order[i]);
            }
            order.swap(result);
        };
        bulkOrder.resize(baseSize);
        std::iota(bulkOrder.begin(), bulkOrder.end(), 0);
        insertFollowers(bulkOrder);
        plan.indices.resize(plan.firstPageSize);
        insertFollowers(plan.indices);
        plan.firstPageSize = plan.indices.size();
    }
    std::vector<size_t> front;
    if (!automaticSymbols_) {
        for (const auto &id : firstPage_) {
            const auto pos = std::find_if(plan.indices.begin(),
                plan.indices.begin() + plan.firstPageSize, [&](size_t j) {
                    return entries[j].id == id;
                });
            if (pos == plan.indices.begin() + plan.firstPageSize) continue;
            const auto source = infos[*pos].source;
            if (source && std::ranges::find(front, *source) == front.end()) continue;
            front.push_back(*pos);
        }
        if (front.empty()) {
            firstPage_.clear();
            firstSymbolSource_ = nullptr;
            automaticSymbols_ = true;
        }
    }
    if (automaticSymbols_) {
        const auto count = std::min<size_t>(pageSize_, plan.firstPageSize);
        front.assign(plan.indices.begin(), plan.indices.begin() + count);
    }
    std::vector<bool> visible(entries.size(), false);
    for (auto j : front) visible[j] = true;
    words_.clear();
    symbols_.clear();
    symbolOrigins_.clear();
    const auto appendSymbol = [&](const Group &group, size_t index, bool fold,
                                  bool sourceComment) {
        const auto &symbol = group.symbols[index];
        auto copy = symbol.original->cloneSymbol(symbol.text);
        std::vector<std::string> rest;
        if (fold) {
            for (size_t next = index + 1; next < group.symbols.size(); ++next)
                rest.push_back(group.symbols[next].text);
        }
        copy->setFoldedSymbols(std::move(rest));
        if (sourceComment) copy->setSourceComment(group.source->text().toString());
        symbolOrigins_.emplace_back(copy.get(), symbol.original);
        words_.push_back(copy.get());
        symbols_.push_back(std::move(copy));
    };
    // Only visible heads fold. Every other symbol stays selectable by bulk
    // index immediately after its source, including a partially deferred run.
    std::vector<int> bulkIndices(entries.size());
    followingIndices_.clear();
    for (size_t pos = 0; pos < entries.size(); ++pos) {
        const auto j = bulkOrder.empty() ? pos : bulkOrder[pos];
        const auto &entry = entries[j];
        bulkIndices[j] = static_cast<int>(words_.size());
        if (!entry.group) {
            if (!anchored.empty() && anchored[j]) followingIndices_.push_back(bulkIndices[j]);
            words_.push_back(entry.id.word);
        } else if (foldSymbols_ && !visible[j]) {
            for (size_t k = 0; k < entry.group->symbols.size(); ++k)
                appendSymbol(*entry.group, k, false, false);
        } else {
            appendSymbol(*entry.group, entry.offset, foldSymbols_, false);
        }
    }
    for (const auto &group : groups) {
        if (emitted.contains(group.source)) continue;
        for (size_t k = 0; k < group.symbols.size(); ++k)
            appendSymbol(group, k, false, true);
    }
    viewportOrder_.clear();
    for (size_t j = 0; j < plan.firstPageSize; ++j)
        viewportOrder_.push_back(bulkIndices[plan.indices[j]]);
    pageIndices_.clear();
    std::vector<bool> used(words_.size(), false);
    for (auto j : front) {
        const int index = bulkIndices[j];
        if (!used[index]) pageIndices_.push_back(index);
        used[index] = true;
    }
    firstPageLength_ = static_cast<int>(pageIndices_.size());
    // Complete a run split at the page boundary before earlier deferred slots.
    if (!pageIndices_.empty()) {
        for (int index : followingIndices_) {
            if (index == pageIndices_.back() + 1 && !used[index]) {
                pageIndices_.push_back(index);
                used[index] = true;
            }
        }
    }
    for (size_t index = 0; index < words_.size(); ++index)
        if (!used[index]) pageIndices_.push_back(static_cast<int>(index));
    dirty_ = false;
    ++generation_;
    dirtyGenerationSeen_ = false;
    page_ = 0;
    cursor_ = firstPageLength_ == 0 ? -1 : pageIndices_.front();
    // An untouched default follows the measured first row; only an explicit
    // selection or a later page keeps its previous candidate identity.
    cursorExplicit_ = false;
    if (!resetPage && oldCursor.word) {
        for (size_t index = 0; index < words_.size(); ++index) {
            const auto current = identity(words_[index]);
            if (current.word == oldCursor.word &&
                current.symbol == oldCursor.symbol) {
                cursor_ = static_cast<int>(index);
                cursorExplicit_ = oldCursorExplicit;
                break;
            }
        }
    }
    if (!resetPage && oldPage > 0 && oldAnchor.word) {
        for (size_t index = 0; index < words_.size(); ++index) {
            const auto current = identity(words_[index]);
            if (current.word == oldAnchor.word && current.symbol == oldAnchor.symbol) {
                page_ = pageForIndex(static_cast<int>(index));
                break;
            }
        }
    }
}

int PinyinCandidatePresentation::pageStart(int page) const {
    return page == 0 ? 0 : firstPageLength_ + (page - 1) * pageSize_;
}
int PinyinCandidatePresentation::pageForIndex(int index) const {
    const auto position = std::find(pageIndices_.begin(), pageIndices_.end(), index);
    const int ordinal = static_cast<int>(position - pageIndices_.begin());
    return ordinal < firstPageLength_ ? 0 : 1 + (ordinal - firstPageLength_) / pageSize_;
}
const Text &PinyinCandidatePresentation::label(int index) const {
    const auto &word = candidate(index);
    return word.hasCustomLabel() ? word.customLabel()
                                : index < static_cast<int>(labels_.size())
                                      ? labels_[index] : emptyLabel_;
}
const CandidateWord &PinyinCandidatePresentation::candidate(int index) const {
    if (index < 0 || index >= size())
        throw std::invalid_argument("Pinyin candidate page index");
    return candidateFromAll(pageIndices_[pageStart(page_) + index]);
}
int PinyinCandidatePresentation::size() const {
    return std::max(0, std::min(page_ == 0 ? firstPageLength_ : pageSize_,
                                totalSize() - pageStart(page_)));
}
int PinyinCandidatePresentation::cursorIndex() const {
    const int begin = pageStart(page_);
    for (int index = 0; index < size(); ++index) {
        if (pageIndices_[begin + index] == cursor_) return index;
    }
    return -1;
}
CandidateLayoutHint PinyinCandidatePresentation::layoutHint() const {
    return original_->layoutHint();
}
const CandidateWord &PinyinCandidatePresentation::candidateFromAll(int index) const {
    if (index < 0 || index >= totalSize())
        throw std::invalid_argument("Pinyin candidate global index");
    return *words_[index];
}
int PinyinCandidatePresentation::totalSize() const { return words_.size(); }
bool PinyinCandidatePresentation::hasPrev() const { return page_ > 0; }
bool PinyinCandidatePresentation::hasNext() const { return page_ + 1 < totalPages(); }
void PinyinCandidatePresentation::prev() { if (hasPrev()) setPage(page_ - 1); }
void PinyinCandidatePresentation::next() {
    if (hasNext()) { usedNext_ = true; setPage(page_ + 1); }
}
bool PinyinCandidatePresentation::usedNextBefore() const { return usedNext_; }
int PinyinCandidatePresentation::totalPages() const {
    const int remaining = totalSize() - firstPageLength_;
    return totalSize() == 0 ? 0 : 1 + std::max(0, (remaining + pageSize_ - 1) / pageSize_);
}
int PinyinCandidatePresentation::currentPage() const { return page_; }
void PinyinCandidatePresentation::setPage(int page) {
    if (page < 0 || page >= totalPages()) return;
    page_ = page;
    cursor_ = size() > 0 ? pageIndices_[pageStart(page_)] : -1;
    cursorExplicit_ = false;
}
int PinyinCandidatePresentation::globalCursorIndex() const { return cursor_; }
void PinyinCandidatePresentation::setGlobalCursorIndex(int index) {
    if (index < 0) { cursor_ = -1; cursorExplicit_ = false; return; }
    candidateFromAll(index);
    cursor_ = index;
    cursorExplicit_ = true;
}
void PinyinCandidatePresentation::setCursorIndex(int index) {
    candidate(index);
    cursor_ = pageIndices_[pageStart(page_) + index];
    cursorExplicit_ = true;
}
void PinyinCandidatePresentation::moveCursor(bool previous) {
    if (empty()) {
        if (hasNext()) next();
        return;
    }
    const auto current = std::find(pageIndices_.begin(), pageIndices_.end(), cursor_);
    int ordinal = cursorIndex() < 0
                      ? pageStart(page_) + (previous ? size() - 1 : 0)
                      : (static_cast<int>(current - pageIndices_.begin()) +
                         (previous ? -1 : 1) + totalSize()) % totalSize();
    const int first = ordinal;
    while (words_[pageIndices_[ordinal]]->isPlaceHolder()) {
        ordinal = (ordinal + (previous ? -1 : 1) + totalSize()) % totalSize();
        if (ordinal == first) return;
    }
    cursor_ = pageIndices_[ordinal];
    cursorExplicit_ = true;
    page_ = pageForIndex(cursor_);
}
void PinyinCandidatePresentation::prevCandidate() { moveCursor(true); }
void PinyinCandidatePresentation::nextCandidate() { moveCursor(false); }

size_t PinyinCandidatePresentation::originalIndex(const CandidateWord *word) const {
    for (const auto &[copy, original] : symbolOrigins_) {
        if (copy == word) { word = original; break; }
    }
    for (size_t index = 0; index < original_->originSize(); ++index) {
        if (&original_->originCandidate(index) == word) return index;
    }
    throw std::invalid_argument("Pinyin original candidate index");
}
void PinyinCandidatePresentation::invalidateViewport() {
    firstPage_.clear();
    firstSymbolSource_ = nullptr;
    automaticSymbols_ = true;
    dirty_ = true;
}
void PinyinCandidatePresentation::insert(int index, std::unique_ptr<CandidateWord> word) {
    if (index < 0 || index > totalSize()) throw std::invalid_argument("Pinyin insertion index");
    const auto origin = index == totalSize() ? original_->originSize() : originalIndex(words_[index]);
    const auto *pointer = word.get();
    original_->insert(origin, std::move(word));
    words_.insert(words_.begin() + index, pointer);
    invalidateViewport();
}
void PinyinCandidatePresentation::remove(int index) {
    const auto *word = &candidateFromAll(index);
    bool hasChildren = false;
    for (size_t origin = 0; origin < original_->originSize(); ++origin)
        hasChildren |= original_->originCandidate(origin).sourceCandidate() == word;
    words_.erase(words_.begin() + index);
    if (hasChildren) {
        // Keep the source object alive for its generated candidates. The visible
        // removal is still exactly one slot, as chained cloud updates require.
        removedWords_.insert(word);
    } else {
        original_->remove(static_cast<int>(originalIndex(word)));
    }
    invalidateViewport();
}
void PinyinCandidatePresentation::replace(int index, std::unique_ptr<CandidateWord> word) {
    remove(index);
    insert(index, std::move(word));
}
void PinyinCandidatePresentation::move(int from, int to) {
    const auto *word = &candidateFromAll(from);
    const auto originFrom = originalIndex(word);
    const auto originTo = originalIndex(&candidateFromAll(to));
    original_->move(originFrom, originTo);
    words_.erase(words_.begin() + from);
    words_.insert(words_.begin() + to, word);
    invalidateViewport();
}

} // namespace fcitx
