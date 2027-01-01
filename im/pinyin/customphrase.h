/*
 * SPDX-FileCopyrightText: 2023-2023 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _PINYIN_CUSTOMPHRASE_H_
#define _PINYIN_CUSTOMPHRASE_H_

#include <cstddef>
#include <cstdint>
#include <fcitx-utils/macros.h>
#include <functional>
#include <istream>
#include <libime/core/datrie.h>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fcitx {

class CustomPhrase {
public:
    explicit CustomPhrase(int order, std::string value,
                          std::string_view followKey = {})
        : order_(order), value_(std::move(value)), followKey_(followKey) {}
    FCITX_INLINE_DEFINE_DEFAULT_DTOR_COPY_AND_MOVE_WITH_SPEC(CustomPhrase,
                                                             noexcept)

    bool autoFollow() const { return !followKey_.empty(); }
    const std::string &followKey() const { return followKey_; }
    int order() const { return order_; }
    const std::string &value() const { return value_; }
    void setOrder(int order) { order_ = order; }
    std::string &mutableValue() { return value_; }

    bool isDynamic() const;

    std::string evaluate(const std::function<std::string(std::string_view key)>
                             &evaluator) const;

    static std::string builtinEvaluator(std::string_view key);

private:
    int order_ = -1;
    std::string value_;
    // Grouped taps may match several codes. Keep the actual dictionary key.
    std::string followKey_;
};

class CustomPhraseDict {
public:
    using TrieType = libime::DATrie<uint32_t>;
    CustomPhraseDict();

    void load(std::istream &in, bool loadDisabled = false);
    void save(std::ostream &out) const;
    void clear();

    const std::vector<CustomPhrase> *lookup(std::string_view key) const;

    void addPhrase(std::string_view key, std::string_view value, int order,
                   bool autoFollow = false);
    void pinPhrase(std::string_view key, std::string_view value);
    void removePhrase(std::string_view key, std::string_view value);

    template <typename T>
    void foreach(const T &callback) {
        std::string buf;
        index_.foreach([this, &buf, &callback](uint32_t index, size_t len,
                                               TrieType::position_type pos) {
            index_.suffix(buf, len, pos);
            callback(buf, data_[index]);
            return true;
        });
    }

    // Each tap consumes one trie edge. Follow only live paths and report
    // terminals at exactly the input depth, without enumerating completions.
    template <typename GroupAt, typename Callback>
    void foreachMatchingGroups(size_t size, GroupAt groupAt,
                               const Callback &callback) const {
        if (data_.empty()) {
            return;
        }
        std::vector<TrieType::position_type> positions{0}, next;
        for (size_t i = 0; i < size; ++i) {
            const auto group = groupAt(i);
            next.clear();
            for (const auto position : positions) {
                for (const char letter : group) {
                    auto child = position;
                    const auto index = index_.traverse(&letter, 1, child);
                    if (i + 1 == size) {
                        if (TrieType::isValid(index) && !callback(data_[index])) {
                            return;
                        }
                    } else if (!TrieType::isNoPath(index)) {
                        next.push_back(child);
                    }
                }
            }
            if (next.empty()) {
                return;
            }
            positions.swap(next);
        }
    }

private:
    std::vector<CustomPhrase> *getOrCreateEntry(std::string_view key);
    TrieType index_;
    std::vector<std::vector<CustomPhrase>> data_;
};

} // namespace fcitx

#endif // _PINYIN_SYMBOLDICTIONARY_H_
