/*
 * SPDX-FileCopyrightText: 2017-2017 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */

#include "pinyin.h"
#include "candidatebalance.h"
#include "cloudpinyinmatch.h"

// Use relative path so we don't need import export target.
// We want to keep cloudpinyin logic but don't call it.
#include "../../modules/cloudpinyin/cloudpinyin_public.h"
#include "candidatepresentation.h"
#include "config.h"
#include "customphrase.h"
#include "notifications_public.h"
#include "pinyincandidate.h"
#include "pinyinconfigmigration.h"
#include "pinyinhelper_public.h"
#include "pinyinlookup.h"
#include "pinyinreadingdata.h"
#include "punctuation_public.h"
#include "rarepinyinreadings.h"
#include "shuangpincandidate.h"
#include "spell_public.h"
#include "standardhanzi.h"
#include "workerthread.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <exception>
#include <fcitx-config/iniparser.h>
#include <fcitx-config/rawconfig.h>
#include <fcitx-utils/capabilityflags.h>
#include <fcitx-utils/charutils.h>
#include <fcitx-utils/event.h>
#include <fcitx-utils/eventloopinterface.h>
#include <fcitx-utils/fdstreambuf.h>
#include <fcitx-utils/i18n.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/keysym.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/macros.h>
#include <fcitx-utils/misc.h>
#include <fcitx-utils/standardpaths.h>
#include <fcitx-utils/stringutils.h>
#include <fcitx-utils/textformatflags.h>
#include <fcitx-utils/unixfd.h>
#include <fcitx-utils/utf8.h>
#include <fcitx/action.h>
#include <fcitx/addoninstance.h>
#include <fcitx/candidatelist.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodentry.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/statusarea.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>
#include <fcitx/userinterfacemanager.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <ios>
#include <istream>
#include <iterator>
#include <libime/core/historybigram.h>
#include <libime/core/languagemodel.h>
#include <libime/core/lattice.h>
#include <libime/core/triedictionary.h>
#include <libime/core/userlanguagemodel.h>
#include <libime/pinyin/pinyincontext.h>
#include <libime/pinyin/pinyincorrectionprofile.h>
#include <libime/pinyin/pinyindata.h>
#include <libime/pinyin/pinyindecoder.h>
#include <libime/pinyin/pinyindictionary.h>
#include <libime/pinyin/pinyinencoder.h>
#include <libime/pinyin/pinyinime.h>
#include <libime/pinyin/pinyinprediction.h>
#include <libime/pinyin/shuangpinprofile.h>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <quickphrase_public.h>
#include <ranges>
#include <regex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef FCITX_HAS_LUA
#include <luaaddon_public.h>
#endif

FCITX_ADDON_DECLARE_FUNCTION(AndroidFrontend, pinyinBlockFilter,
                             std::function<bool(const std::string &)>(fcitx::InputContext *, uint64_t &));
FCITX_ADDON_DECLARE_FUNCTION(AndroidFrontend, pinyinCandidateText,
                             std::optional<std::string>(
                                 fcitx::InputContext *, const std::string &, bool,
                                 const std::string &, const std::vector<std::pair<size_t, bool>> &,
                                 bool, bool));
FCITX_ADDON_DECLARE_FUNCTION(Chttrans, outputConversionVersion,
                             uint64_t(fcitx::InputContext *));

namespace fcitx {

namespace {

FCITX_DEFINE_LOG_CATEGORY(pinyin, "pinyin");

#define PINYIN_DEBUG() FCITX_LOGC(pinyin, Debug)
#define PINYIN_ERROR() FCITX_LOGC(pinyin, Error)

constexpr std::string_view ShuangpinUniqueName = "shuangpin";

// Non-text keysyms shared with Android's ShuangpinKeyboardLayout. Temporary
// modes cannot turn these keys into Unicode characters if they intercept them.
constexpr uint32_t GroupedKeyBase = 0x0200e000;
constexpr uint32_t GroupedModeBase = 0x0200e100;
constexpr uint32_t GroupedConfigBegin = 0x0200e200;
constexpr uint32_t GroupedConfigEndGroup = 0x0200e201;
constexpr uint32_t GroupedConfigCommit = 0x0200e202;
constexpr uint32_t GroupedConfigCharacterBase = 0x0200e210;
constexpr uint32_t GroupedRepresentativeBase = 0x0200e300;
constexpr uint32_t GroupedLiteralBase = 0x0200e400;
constexpr uint32_t GroupedExactBase = 0x0200e500;
// Non-letter, non-separator ASCII aliases keep exact keys distinct from group
// representatives without invoking uppercase English or letter matching.
constexpr std::string_view GroupedExactCharacters = "!\"#$%&()*+,-./0123456789:<";
static_assert(GroupedExactCharacters.size() == 26);
constexpr size_t GroupedAlphabetSize = 27;
constexpr std::array<std::string_view, 18> GroupedKeys = {
    "q",  "we", "rt", "y",  "u", "io", "p", "a",  "sd",
    "fg", "h",  "jk", "l;", "z", "xc", "v", "bn", "m"};

const std::vector<std::string> &defaultGroupedKeys() {
    static const auto groups = [] {
        std::vector<std::string> result(GroupedKeys.begin(), GroupedKeys.end());
        std::ranges::sort(result);
        return result;
    }();
    return groups;
}

std::unordered_map<char, char>
groupedKeyMapping(const std::vector<std::string> &groups) {
    std::unordered_map<char, char> result;
    for (const auto &group : groups) {
        for (auto key : group) {
            result.emplace(key, group.front());
        }
    }
    return result;
}

bool validGroupedKeys(const std::vector<std::string> &groups, bool semicolon) {
    if (groups.empty() || groups.size() > GroupedAlphabetSize) {
        return false;
    }
    std::unordered_set<char> letters;
    for (const auto &group : groups) {
        if (group.empty()) {
            return false;
        }
        for (const auto letter : group) {
            if ((letter != ';' && (letter < 'a' || letter > 'z')) ||
                !letters.insert(letter).second) {
                return false;
            }
        }
    }
    for (char letter = 'a'; letter <= 'z'; ++letter) {
        if (!letters.contains(letter)) {
            return false;
        }
    }
    return !semicolon || letters.contains(';');
}

char groupedExactLetter(char key) {
    const auto index = GroupedExactCharacters.find(key);
    return index == std::string_view::npos ? '\0' : char('a' + index);
}

std::string groupedExactText(std::string_view input) {
    std::string result(input);
    for (auto &key : result) {
        if (const auto letter = groupedExactLetter(key)) {
            key = letter;
        }
    }
    return result;
}

// CustomPhraseDict accepts only letters in keys. Keep separators, exact
// swipe aliases, and group representatives distinct even after a reload.
std::string pinKey(std::string_view data, std::string_view prefix = {}) {
    std::string key;
    key.reserve(prefix.size() + 2 * data.size());
    key.append(prefix);
    for (const unsigned char byte : data) {
        key.push_back('a' + (byte >> 4));
        key.push_back('a' + (byte & 15));
    }
    return key;
}

std::string candidatePinKey(PinyinState &state, std::string_view code) {
    if (state.groupedInput_) {
        return pinKey(code, state.groupedPinPrefix_);
    }
    const auto profile = state.context_.useShuangpin()
                             ? state.context_.shuangpinProfile()
                             : nullptr;
    if (state.pinPrefix_.empty() || state.pinProfile_ != profile) {
        // Built-in profiles can have empty names. Cache the mapping fingerprint
        // across keystrokes, and keep independently named schemes distinct.
        const auto scope = profile ? shuangpinSelectionScope(*profile, state.scheme_)
                                   : state.scheme_;
        state.pinPrefix_ = pinKey(scope + ':');
        state.pinProfile_ = profile;
    }
    return pinKey(code, state.pinPrefix_);
}

bool hiddenCustomPhrase(const std::vector<CustomPhrase> *pins,
                        std::string_view value) {
    return pins && std::ranges::any_of(*pins, [value](const auto &pin) {
        const std::string_view record = pin.value();
        return pin.order() < 0 && record.starts_with('@') &&
               record.substr(1) == value;
    });
}

constexpr auto GroupedPinFile = "pinyin/compact-pins";
constexpr auto CandidatePinFile = "pinyin/candidate-pins";
constexpr auto CustomPhraseFile = "pinyin/customphrase";

std::optional<std::string>
exactGroupedCode(std::string_view input,
                 const std::vector<std::string> &groups) {
    std::string result;
    result.reserve(input.size());
    for (const char key : input) {
        if (const auto exact = groupedExactLetter(key)) {
            result.push_back(exact);
            continue;
        }
        const auto group = std::ranges::find_if(
            groups, [key](const auto &group) { return group.front() == key; });
        if (group == groups.end() || group->size() != 1) {
            return std::nullopt;
        }
        if (group->front() < 'a' || group->front() > 'z') {
            return std::nullopt;
        }
        result.push_back(group->front());
    }
    return result;
}

std::vector<std::string>
groupedEnglishLetters(std::string_view input,
                      const std::vector<std::string> &groups) {
    std::vector<std::string> letters;
    letters.reserve(input.size());
    for (const char key : input) {
        if (const auto exact = groupedExactLetter(key)) {
            letters.emplace_back(1, exact);
            continue;
        }
        const auto group = std::ranges::find_if(
            groups, [key](const auto &group) { return group.front() == key; });
        if (group != groups.end()) {
            letters.push_back(*group);
        } else if (charutils::islower(key)) {
            letters.emplace_back(1, key);
        } else {
            return {};
        }
    }
    return letters;
}

std::string groupedInputText(std::string_view input,
                             const std::vector<std::string> &groups,
                             bool semicolon, bool uppercase = true) {
    std::string result;
    for (auto chr : input) {
        if (!result.empty()) {
            result += ' ';
        }
        if (const auto letter = groupedExactLetter(chr)) {
            result += letter;
            continue;
        }
        auto iter = std::ranges::find_if(
            groups, [chr](const auto &group) { return group.front() == chr; });
        if (iter == groups.end()) {
            result += chr;
        } else {
            // A pending source key is shown by its representative character;
            // the full group label belongs to the physical keyboard button.
            const auto key = iter->front();
            if (key != ';' || semicolon) {
                result += uppercase ? charutils::toupper(key) : key;
            }
        }
    }
    return result;
}

std::string groupedPreeditCodeKey(std::string_view input,
                                  libime::PinyinInitial initial,
                                  libime::PinyinFinal final) {
    return std::string{static_cast<char>(initial), static_cast<char>(final)} +
           std::string(input);
}

libime::ShuangpinBuiltinProfile
builtinShuangpinProfile(ShuangpinProfileEnum profile) {
    switch (profile) {
    case ShuangpinProfileEnum::Xiaohe:
        return libime::ShuangpinBuiltinProfile::Xiaohe;
    case ShuangpinProfileEnum::MS:
        return libime::ShuangpinBuiltinProfile::MS;
    case ShuangpinProfileEnum::Ziguang:
        return libime::ShuangpinBuiltinProfile::Ziguang;
    case ShuangpinProfileEnum::GB:
        return libime::ShuangpinBuiltinProfile::GB;
    case ShuangpinProfileEnum::Ziranma:
        return libime::ShuangpinBuiltinProfile::Ziranma;
    case ShuangpinProfileEnum::ABC:
        return libime::ShuangpinBuiltinProfile::ABC;
    case ShuangpinProfileEnum::Zhongwenzhixing:
        return libime::ShuangpinBuiltinProfile::Zhongwenzhixing;
    case ShuangpinProfileEnum::PinyinJiajia:
        return libime::ShuangpinBuiltinProfile::PinyinJiajia;
    case ShuangpinProfileEnum::Custom:
        break;
    }
    return libime::ShuangpinBuiltinProfile::Ziranma;
}

struct BuiltinShuangpinEntry {
    std::string_view uniqueName;
    libime::ShuangpinBuiltinProfile profile;
};

constexpr BuiltinShuangpinEntry BuiltinShuangpinEntries[] = {
    {"shuangpin-xiaohe", libime::ShuangpinBuiltinProfile::Xiaohe},
    {"shuangpin-ms", libime::ShuangpinBuiltinProfile::MS},
    {"shuangpin-ziguang", libime::ShuangpinBuiltinProfile::Ziguang},
    {"shuangpin-gb", libime::ShuangpinBuiltinProfile::GB},
    {"shuangpin-ziranma", libime::ShuangpinBuiltinProfile::Ziranma},
    {"shuangpin-abc", libime::ShuangpinBuiltinProfile::ABC},
    {"shuangpin-zhongwenzhixing",
     libime::ShuangpinBuiltinProfile::Zhongwenzhixing},
    {"shuangpin-pinyinjiajia", libime::ShuangpinBuiltinProfile::PinyinJiajia},
};

std::optional<libime::ShuangpinBuiltinProfile>
builtinShuangpinProfileForEntry(std::string_view uniqueName) {
    for (const auto &entry : BuiltinShuangpinEntries) {
        if (entry.uniqueName == uniqueName) {
            return entry.profile;
        }
    }
    return std::nullopt;
}

// 自定义双拼方案的 uniqueName 可由用户修改（`shuangpin-<id>`），因此不能只比对
// 固定的 `shuangpin-custom`：任何以 `shuangpin-` 开头且不属于内置方案的条目都按
// 自定义双拼处理（同一时间只存在一个自定义方案，它们共用 pinyin/sp.dat）。
constexpr std::string_view CustomShuangpinPrefix = "shuangpin-";

bool isCustomShuangpinEntry(std::string_view uniqueName) {
    return uniqueName.rfind(CustomShuangpinPrefix, 0) == 0 &&
           !builtinShuangpinProfileForEntry(uniqueName).has_value();
}

bool isShuangpinEntry(const InputMethodEntry &entry) {
    return entry.uniqueName() == ShuangpinUniqueName ||
           isCustomShuangpinEntry(entry.uniqueName()) ||
           builtinShuangpinProfileForEntry(entry.uniqueName()).has_value();
}

bool isPerImConfigEntry(const InputMethodEntry &entry) {
    return entry.uniqueName() == "pinyin" || isShuangpinEntry(entry);
}

template <typename T>
std::unique_ptr<CandidateList>
predictCandidateList(PinyinEngine *engine, const std::vector<T> &words) {
    if (words.empty()) {
        return nullptr;
    }
    auto candidateList = std::make_unique<CommonCandidateList>();
    for (const auto &word : words) {
        if constexpr (std::is_same_v<T, std::string>) {
            candidateList->append<PinyinPredictCandidateWord>(engine, word);
        } else if constexpr (std::is_same_v<
                                 T,
                                 std::pair<std::string,
                                           libime::PinyinPredictionSource>>) {

            if (word.second == libime::PinyinPredictionSource::Model) {
                candidateList->append<PinyinPredictCandidateWord>(engine,
                                                                  word.first);
            } else if (word.second ==
                       libime::PinyinPredictionSource::Dictionary) {
                candidateList->append<PinyinPredictDictCandidateWord>(
                    engine, word.first);
            }
        }
    }
    candidateList->setSelectionKey(engine->selectionKeys());
    candidateList->setPageSize(*engine->config().pageSize);
    if (!candidateList->empty()) {
        candidateList->setGlobalCursorIndex(0);
    }
    return candidateList;
}

std::tuple<bool, int> englishNess(const std::string &input, bool sp) {
    const auto pys = stringutils::split(input, " ");
    constexpr int fullWeight = -2;
    constexpr int shortWeight = 3;
    constexpr int invalidWeight = 6;
    constexpr int defaultWeight = shortWeight;
    int weight = 0;
    if (std::ranges::any_of(input, charutils::isupper)) {
        return {true,
                std::max<size_t>(1, ((invalidWeight * pys.size()) + 7) / 10)};
    }

    for (const auto &py : pys) {
        if (sp) {
            if (py.size() == 2) {
                weight += fullWeight / 2;
            } else {
                weight += invalidWeight;
            }
        } else {
            if (py == "ng") {
                weight += fullWeight;
            } else {
                auto firstChr = py[0];
                if (firstChr == '\'') {
                    return {false, 0};
                }
                if (firstChr == 'i' || firstChr == 'u' || firstChr == 'v') {
                    weight += invalidWeight;
                } else if (py.size() <= 2) {
                    weight += shortWeight;
                } else if (py.find_first_of("aeiou") != std::string::npos) {
                    weight += fullWeight;
                } else {
                    weight += defaultWeight;
                }
            }
        }
    }

    if (weight < 0) {
        return {false, 0};
    }
    return {false, (weight + 7) / 10};
}

bool isStroke(const std::string &input) {
    static const std::unordered_set<char> py{'h', 'p', 's', 'z', 'n'};
    return std::all_of(input.begin(), input.end(),
                       [](char c) { return py.count(c); });
}

PinyinTabbedCandidateList *currentPinyinTabbed(InputContext *inputContext) {
    auto candidateList = inputContext->inputPanel().candidateList();
    if (!candidateList) {
        return nullptr;
    }
    return dynamic_cast<PinyinTabbedCandidateList *>(candidateList->toTabbed());
}

bool isEnglishCandidate(std::string_view text) {
    return std::ranges::any_of(text, [](char c) {
               return charutils::islower(c) || charutils::isupper(c);
           }) &&
           std::ranges::all_of(text, [](unsigned char c) { return c < 0x80; });
}

bool isEnglishWord(std::string_view text) {
    const auto isLetter = [](char c) {
        return charutils::islower(c) || charutils::isupper(c);
    };
    return !text.empty() && isLetter(text.front()) && isLetter(text.back()) &&
           std::ranges::all_of(text, [&](char c) {
               return isLetter(c) || c == '\'' || c == '-';
           });
}

size_t maxEnglishLengthOnFirstPage(size_t inputLength) {
    return 2 * inputLength;
}

bool hasEnglishGroups(const PinyinState &state) {
    return state.englishInput_ &&
           std::ranges::any_of(state.englishGroups_, [](const auto &letters) {
               return letters.size() > 1;
           });
}

// Android marks popup and other non-typing actions on the virtual key.
// Compact horizontal swipes are exact input, with their own keysyms.
constexpr auto NonTapLetter = static_cast<KeyState>(1U << 23);

void editNonTapPositions(PinyinState &state, size_t from, size_t removed,
                         size_t inserted, bool nonTap = false) {
    auto &positions = state.nonTapPositions_;
    // Appending to a long literal sequence stays constant-time.
    if (positions.empty() || positions.back() < from) {
        if (nonTap && inserted) {
            positions.push_back(from);
        }
        return;
    }
    const auto first = std::ranges::lower_bound(positions, from);
    const auto last = std::lower_bound(first, positions.end(), from + removed);
    const auto next = positions.erase(first, last);
    for (auto it = next; it != positions.end(); ++it) {
        *it = *it - removed + inserted;
    }
    if (nonTap && inserted) {
        positions.insert(next, from);
    }
}

// Match the original key positions, never the decoded spelling, a cursor
// prefix or the lowercased English prediction input.
template <typename Callback>
void foreachCustomPhrase(const CustomPhraseDict &dict, const PinyinState &state,
                         const Callback &callback) {
    const auto &context = state.context_;
    const bool english = state.englishInput_;
    const InputBuffer &buffer = english ? state.literalInput_ : context;
    if (buffer.empty() || buffer.cursor() != buffer.size() ||
        !state.nonTapPositions_.empty() ||
        (!english && (context.selectedLength() ||
                      context.hasSelectedSyllable(0, context.size())))) {
        return;
    }
    const std::string_view input = buffer.userInput();
    // An uppercase popup preserves the compact prefix for display. Even
    // after deleting the popup, its displayed capitals are not typed keys.
    const auto prefix = state.englishInputPrefix_.size();
    if (prefix && (!state.englishGroupedCode_ ||
                   state.englishGroupedCode_->size() != input.size())) {
        return;
    }
    if (english ? !prefix && !hasEnglishGroups(state) : !state.groupedInput_) {
        if (const auto *results = dict.lookup(input)) {
            callback(*results);
        }
        return;
    }
    if (english && prefix + state.englishGroups_.size() != input.size()) {
        return;
    }
    dict.foreachMatchingGroups(input.size(), [&](size_t i) -> std::string_view {
        if (english && i >= prefix) {
            const auto &group = state.englishGroups_[i - prefix];
            return group.size() > 1 ? std::string_view(group) : input.substr(i, 1);
        }
        const auto key = english ? (*state.englishGroupedCode_)[i] : input[i];
        if (const auto exact = groupedExactLetter(key)) {
            constexpr std::string_view alphabet = "abcdefghijklmnopqrstuvwxyz";
            return alphabet.substr(exact - 'a', 1);
        }
        for (const auto &group : state.groupedKeys_) {
            if (group.front() == key) {
                return group;
            }
        }
        return {};
    }, callback);
}

// Synchronize suffix metadata after editing the literal buffer. All positions
// here are UTF-8 character indices; the preserved prefix is not an English group.
void updateEnglishInput(PinyinState &state, size_t from, size_t removed,
                        size_t inserted, std::string group = {},
                        char compactKey = 0) {
    const auto prefixChars = utf8::length(state.englishInputPrefix_);
    auto &groups = state.englishGroups_;
    const auto suffixIndex = [prefixChars, &groups](size_t index) {
        return std::min(index > prefixChars ? index - prefixChars : 0,
                        groups.size());
    };
    const auto first = suffixIndex(from);
    const auto last = suffixIndex(from + removed);
    groups.erase(groups.begin() + first, groups.begin() + last);
    if (auto &code = state.englishGroupedCode_) {
        code->erase(from, removed);
        for (size_t i = 0; i < inserted; ++i) {
            const auto key = compactKey ? compactKey : group.empty()
                ? state.literalInput_.viewAt(from + i).front() : group.front();
            code->insert(from + i, 1, key);
        }
    }

    auto newPrefixChars = prefixChars;
    if (from < prefixChars) {
        newPrefixChars -= std::min(removed, prefixChars - from);
        newPrefixChars += inserted;
    } else {
        for (size_t i = 0; i < inserted; ++i) {
            auto letters = group.empty()
                               ? std::string(state.literalInput_.viewAt(from + i))
                               : group;
            for (auto &letter : letters) {
                letter = charutils::tolower(letter);
            }
            groups.insert(groups.begin() + first + i, std::move(letters));
        }
    }
    const auto prefixBytes = newPrefixChars < state.literalInput_.size()
                                 ? state.literalInput_.rangeAt(newPrefixChars).first
                                 : state.literalInput_.userInput().size();
    state.englishInputPrefix_ =
        state.literalInput_.userInput().substr(0, prefixBytes);
}

std::string projectEnglishPrefix(std::string_view word, size_t count,
                                 bool omitApostrophe) {
    std::string result;
    result.reserve(count);
    size_t consumed = 0;
    for (const char c : word) {
        if (omitApostrophe && c == '\'') {
            continue;
        }
        if (consumed++ == count) {
            break;
        }
        result += c;
    }
    return result;
}

std::string projectEnglishSuffix(std::string_view word, size_t count,
                                bool omitApostrophe) {
    std::string result;
    result.reserve(count);
    size_t consumed = 0;
    for (auto it = word.rbegin(); it != word.rend(); ++it) {
        if (omitApostrophe && *it == '\'') {
            continue;
        }
        if (consumed++ == count) {
            break;
        }
        result += *it;
    }
    std::ranges::reverse(result);
    return result;
}

std::pair<std::string, size_t> literalPreedit(
    const PinyinState &state, const CandidateWord *candidate) {
    const auto &prefix = state.englishInputPrefix_;
    const auto prefixLength = prefix.size();
    const auto prefixChars = utf8::length(prefix);
    if (!hasEnglishGroups(state) && prefix.empty()) {
        return {state.literalInput_.userInput(),
                state.literalInput_.cursorByChar()};
    }
    const auto suffixLength = state.literalInput_.size() -
                              std::min(prefixChars, state.literalInput_.size());
    if (candidate) {
        const auto word = candidate->text().toString();
        const auto &groups = state.englishGroups_;
        const auto star = EnglishPredictor::wildcardPosition(groups);
        const bool wildcard = star < groups.size();
        if (word.starts_with(prefix) &&
            (!wildcard || word.find('*', prefixLength) == std::string::npos) &&
            isEnglishCandidate(std::string_view(word).substr(prefixLength))) {
            const auto inputSuffix = state.literalInput_.userInput().substr(
                prefixLength);
            const bool omitApostrophe = inputSuffix.find('\'') == std::string::npos;
            const auto candidateSuffix = std::string_view(word).substr(prefixLength);
            auto text = prefix;
            if (wildcard) {
                text += projectEnglishPrefix(candidateSuffix, star,
                                             omitApostrophe);
                text += '*';
                text += projectEnglishSuffix(candidateSuffix,
                                             groups.size() - star - 1,
                                             omitApostrophe);
            } else {
                text += projectEnglishPrefix(candidateSuffix, suffixLength,
                                             omitApostrophe);
            }
            const auto cursor =
                std::min(state.literalInput_.cursorByChar(), text.size());
            return {std::move(text), cursor};
        }
    }
    // An unmatched group has no exact spelling. Show all its possibilities
    // rather than silently substituting the representative key.
    std::string text = prefix;
    size_t cursor = std::min(state.literalInput_.cursorByChar(), prefixLength);
    for (size_t i = 0; i < state.englishGroups_.size(); ++i) {
        const auto &letters = state.englishGroups_[i];
        const auto inputIndex = prefixChars + i;
        if (inputIndex >= state.literalInput_.size()) {
            break;
        }
        if (letters.size() == 1) {
            text += state.literalInput_.viewAt(inputIndex);
        } else {
            text += "[" + letters + "]";
        }
        if (inputIndex < state.literalInput_.cursor()) {
            cursor = text.size();
        }
    }
    return {std::move(text), cursor};
}

const CandidateWord *highlightedCandidate(InputContext *inputContext) {
    const auto list = inputContext->inputPanel().candidateList();
    if (!list || list->empty()) {
        return nullptr;
    }
    if (list->toBulk() && list->toBulkCursor()) {
        const auto index = list->toBulkCursor()->globalCursorIndex();
        if (index >= 0 && index < list->toBulk()->totalSize()) {
            return &list->toBulk()->candidateFromAll(index);
        }
    }
    return &list->candidate(std::max(0, list->cursorIndex()));
}

class LiteralCandidateWord : public CandidateWord {
public:
    enum class Kind { Literal, DeferredCompletion, CustomPhrase };

    LiteralCandidateWord(PinyinEngine *engine, InputContext *inputContext,
                         std::string input, std::string word,
                         Kind kind = Kind::Literal)
        : CandidateWord(Text(word)), engine_(engine),
          inputContext_(inputContext), input_(std::move(input)),
          word_(std::move(word)), kind_(kind),
          groups_(
              inputContext->propertyFor(&engine->factory())->englishGroups_) {
        setDeferredFallback(kind == Kind::DeferredCompletion);
    }

    void select(InputContext *inputContext) const override {
        if (inputContext != inputContext_) {
            return;
        }
        const auto *state = inputContext->propertyFor(&engine_->factory());
        if (!state->englishInput_ ||
            state->literalInput_.userInput() != input_ ||
            state->englishGroups_ != groups_) {
            return;
        }
        // Whole-code phrases replace even a compact prefix preserved for display.
        const std::string_view prefix = kind_ == Kind::CustomPhrase
                                            ? std::string_view{}
                                            : state->englishInputPrefix_;
        if (!word_.starts_with(prefix)) {
            return;
        }
        const auto word = std::string_view(word_).substr(prefix.size());
        if (isEnglishWord(word)) {
            engine_->selectEnglishCandidate(inputContext, word_,
                                            std::string(word));
            return;
        }
        engine_->commitCandidate(inputContext, word_);
        engine_->doReset(inputContext);
    }

private:
    PinyinEngine *engine_;
    InputContext *inputContext_;
    std::string input_;
    std::string word_;
    Kind kind_;
    std::vector<std::string> groups_;
};

// Selection history stores one event per choice, even when the language
// model joins consecutive commits. Keep reading keys separate from the
// profile-specific keys used to rank Shuangpin corrections.
std::string readingSelectionCode(const std::string &encoded) {
    return "reading:" + encoded;
}

std::string getEncodedPinyin(const libime::SentenceResult &result) {
    std::string encodedPinyin;
    bool validPinyin = std::all_of(
        result.sentence().begin(), result.sentence().end(),
        [](const libime::LatticeNode *node) {
            if (node->word().empty()) {
                return true;
            }
            const auto *pinyinNode =
                static_cast<const libime::PinyinLatticeNode *>(node);
            return !pinyinNode->encodedPinyin().empty() &&
                   pinyinNode->encodedPinyin().size() % 2 == 0;
        });
    if (validPinyin) {
        for (const auto *node : result.sentence()) {
            const auto *pinyinNode =
                static_cast<const libime::PinyinLatticeNode *>(node);
            encodedPinyin.insert(encodedPinyin.end(),
                                 pinyinNode->encodedPinyin().begin(),
                                 pinyinNode->encodedPinyin().end());
        }
    }
    return encodedPinyin;
}

// Two shuangpin keys are one syllable. Capitals and separators mean the user
// is typing something else.
bool isTwoKeyShuangpin(const libime::PinyinContext &context,
                       std::string_view pinyin) {
    return context.useShuangpin() && pinyin.size() == 2 &&
           context.size() - context.selectedLength() == 2 &&
           std::ranges::none_of(pinyin, [](char c) {
               return c == '\'' || charutils::isupper(c);
           });
}

class ShuangpinCorrectionCandidate : public PinyinAbstractCandidateWord {
public:
    ShuangpinCorrectionCandidate(PinyinEngine *engine,
                                 InputContext *inputContext,
                                 ShuangpinCorrection correction,
                                 std::string input,
                                 bool initialPlacement = true,
                                 bool deferredPlacement = false)
        : PinyinAbstractCandidateWord(correction.inputLength, {}),
          engine_(engine), inputContext_(inputContext),
          correction_(std::move(correction)), input_(std::move(input)),
          selectedLength_(inputContext->propertyFor(&engine->factory())
                              ->context_.selectedLength()) {
        setText(Text(correction_.word));
        const auto annotation = engine_->candidatePinyinAnnotation(
            correction_.word, libime::PinyinEncoder::decodeFullPinyin(
                                  correction_.encodedPinyin));
        if (!annotation.empty()) {
            setComment(Text("(" + annotation + ")"));
        }
        setFallback(initialPlacement);
        setDeferredFallback(deferredPlacement);
    }
    bool isShuangpinCorrection() const override { return true; }
    const ShuangpinCorrection &correction() const { return correction_; }

    void select(InputContext *inputContext) const override {
        if (inputContext != inputContext_) {
            return;
        }
        auto &context =
            inputContext->propertyFor(&engine_->factory())->context_;
        if (context.userInput() != input_ ||
            context.selectedLength() != selectedLength_ ||
            context.cursor() != context.size()) {
            return;
        }
        engine_->prepareShuangpinSelection(inputContext, selectLength_,
                                           correction_.word, true);
        context.selectCustom(selectLength_, correction_.word,
                             correction_.encodedPinyin);
        engine_->updateUI(inputContext);
    }

private:
    PinyinEngine *engine_;
    InputContext *inputContext_;
    ShuangpinCorrection correction_;
    std::string input_;
    size_t selectedLength_;
};

// A mixed path can consume the whole input while splitting a valid pair
// into two initials. Check the actual edges, including word boundaries.
bool matchesCompletePairs(const libime::SentenceResult &candidate,
                          std::string_view input) {
    const auto &sentence = candidate.sentence();
    if (sentence.empty() || sentence.front()->from()->index() != 0 ||
        sentence.back()->to()->index() != input.size()) {
        return false;
    }
    size_t pairs = 0;
    for (const auto *node : sentence) {
        const auto &py = node->as<libime::PinyinLatticeNode>();
        if (py.isCorrection() || py.isPartialLongWordCompletion()) {
            return false;
        }
        const auto &path = node->path();
        for (size_t i = 1; i < path.size(); ++i) {
            const auto from = path[i - 1]->index();
            if (input[from] == '\'') {
                continue;
            }
            if (path[i]->index() - from != 2) {
                return false;
            }
            ++pairs;
        }
    }
    return pairs >= 2;
}

// Count the keys of this syllable, not those of the entire candidate.
// The segment graph includes explicit separators in some node spans.
bool isBareInitial(const libime::PinyinContext &context,
                   const libime::PinyinLatticeNode &node,
                   libime::PinyinInitial initial) {
    if (initial == libime::PinyinInitial::Zero) {
        return false;
    }
    const auto from = node.from()->index();
    const auto span =
        std::string_view(context.userInput())
            .substr(context.selectedLength() + from, node.to()->index() - from);
    const auto keys = span.size() - std::ranges::count(span, '\'');
    return context.useShuangpin()
               ? keys == 1
               : keys <= libime::PinyinEncoder::initialToString(initial).size();
}

// Only ordinary Pinyin candidates are present here, before custom phrases
// and generated alternatives are merged. Keep the first choice and let a
// deferred reading compete only with a rarer character of the same syllable.
bool rankRareReadings(
    std::span<std::unique_ptr<PinyinAbstractCandidateWord>> words,
    const std::vector<libime::SentenceResult> &decoded, size_t inputLength,
    size_t frontSize) {
    const auto single =
        [&](const auto &word) -> const libime::PinyinLatticeNode * {
        const auto &item = static_cast<const PinyinCandidateWord &>(*word);
        if (item.selectLength() != inputLength || item.isRareCompletion()) {
            return nullptr;
        }
        const auto &path = decoded[item.candidateIndex()].sentence();
        if (path.size() != 1) {
            return nullptr;
        }
        const auto &node = path.front()->as<libime::PinyinLatticeNode>();
        return !node.isCorrection() && node.encodedPinyin().size() == 2
                   ? &node
                   : nullptr;
    };

    const auto rareCharacter = [&](const auto &word) {
        const auto *node = single(word);
        return node && utf8::length(node->word()) == 1 &&
                       !isStandardHanzi(utf8::getChar(node->word()))
                   ? node
                   : nullptr;
    };

    // Fix the original page boundary before promoting any deferred reading.
    auto end = words.begin();
    for (size_t visible = 0; end != words.end() && visible < frontSize; ++end) {
        if (!(*end)->isDeferredFallback()) {
            ++visible;
        }
    }
    bool reordered = false;
    bool haveDefault = false;
    for (auto it = words.begin(); it != end; ++it) {
        if ((*it)->isDeferredFallback() || !std::exchange(haveDefault, true)) {
            continue;
        }
        const auto *other = rareCharacter(*it);
        if (!other) {
            continue;
        }
        // N-best sentence scores can include EOS while appended dictionary
        // matches omit it. Compare the two single-node scores on equal terms.
        auto best = it;
        float score = other->score();
        for (auto prev = words.begin(); prev != it; ++prev) {
            if (!(*prev)->isDeferredFallback()) {
                continue;
            }
            const auto *node = single(*prev);
            if (node && node->encodedPinyin() == other->encodedPinyin() &&
                node->score() > score) {
                best = prev;
                score = node->score();
            }
        }
        if (best == it) {
            continue;
        }
        (*best)->deferFromFirstPage(false);
        // Carry the displaced character through matching rare slots only.
        // The last one moves to expansion, leaving ordinary positions intact.
        std::iter_swap(best, it);
        for (auto next = it + 1; next != end; ++next) {
            if ((*next)->isDeferredFallback()) {
                continue;
            }
            const auto *node = rareCharacter(*next);
            if (node && node->encodedPinyin() == other->encodedPinyin() &&
                node->score() <= single(*best)->score()) {
                std::iter_swap(best, next);
            }
        }
        std::rotate(best, best + 1, end);
        // Removing the deferred slot shifts both the winner and the boundary.
        --it;
        --end;
        reordered = true;
    }
    return reordered;
}

// Only share lookups within this candidate list. A later update may use
// another dictionary or another set of input constraints.
struct PhraseReadingCache {
    AddonInstance *helper;
    std::unique_ptr<PinyinLookup> &fallback;
    std::unordered_map<uint32_t, std::vector<std::string>> readings;
    std::unordered_map<std::string, bool> systemReadings;

    const std::vector<std::string> &readingsFor(uint32_t character) {
        auto [it, inserted] = readings.try_emplace(character);
        auto &result = it->second;
        if (!inserted) {
            return result;
        }
        if (!helper) {
            // The optional addon can be disabled. Read the same packaged
            // table directly, once per engine, only in that configuration.
            const bool firstUse = !fallback;
            if (firstUse) {
                fallback = std::make_unique<PinyinLookup>();
            }
            if (!fallback->load()) {
                if (firstUse) {
                    PINYIN_ERROR()
                        << "Cannot filter phrase readings: "
                           "pinyinhelper and py_table.mb unavailable";
                }
                return result;
            }
        }
        const auto entries =
            helper ? helper->call<IPinyinHelper::fullLookup>(character)
                   : fallback->fullLookup(character);
        for (const auto &entry : entries) {
            auto plain = stringutils::replaceAll(std::get<1>(entry), "ü", "v");
            if (std::ranges::find(result, plain) == result.end()) {
                result.push_back(std::move(plain));
            }
        }
        return result;
    }

    bool known(const libime::PinyinDictionary &dict, std::string_view word,
               std::string_view reading) {
        std::string key;
        key.reserve(word.size() + 1 + reading.size());
        key.append(word);
        key.push_back('\0');
        key.append(reading);
        auto [it, inserted] = systemReadings.try_emplace(std::move(key), false);
        if (inserted) {
            try {
                it->second =
                    dict.lookupWord(libime::PinyinDictionary::SystemDict,
                                    reading, word)
                        .has_value();
            } catch (const std::invalid_argument &) {
                // Some syllabic readings have no dictionary encoding.
            }
        }
        return it->second;
    }
};

// A decoder may assemble a phrase from a polyphonic character and a longer
// dictionary word, even when a shorter prefix records that character's
// contextual pronunciation. Check those prefixes when the language model does
// not already recognize the assembled words as a phrase.
bool conflictsWithDictionaryPrefixReading(
    const libime::PinyinContext &context,
    const libime::SentenceResult &candidate,
    const libime::PinyinLatticeNode &firstNode, std::string_view current,
    std::string_view alternative, PhraseReadingCache &cache) {
    const auto &dict = *context.ime()->dict();
    std::string prefixWord(firstNode.word());
    std::string currentPrefix(current);
    std::string alternativePrefix(alternative);
    std::vector<std::string> modelWords;
    for (const auto *node : candidate.sentence()) {
        if (node == &firstNode) {
            break;
        }
        if (!node->word().empty()) {
            modelWords.push_back(node->word());
        }
    }

    bool afterFirstNode = false;
    for (const auto *node : candidate.sentence()) {
        if (!afterFirstNode) {
            afterFirstNode = node == &firstNode;
            continue;
        }

        const auto &pinyinNode = node->as<libime::PinyinLatticeNode>();
        const auto &encoded = pinyinNode.encodedPinyin();
        if (encoded.empty() || pinyinNode.isCorrection() ||
            pinyinNode.isPartialLongWordCompletion()) {
            return false;
        }
        auto characters = utf8::MakeUTF8StringViewRange(node->word());
        if (utf8::length(node->word()) != encoded.size() / 2) {
            return false;
        }
        modelWords.push_back(node->word());
        size_t syllableIndex = 0;
        for (const auto character : characters) {
            const auto syllable = libime::PinyinEncoder::decodeFullPinyin(
                std::string_view(encoded).substr(syllableIndex * 2, 2));
            prefixWord.append(character);
            currentPrefix.push_back('\'');
            currentPrefix += syllable;
            alternativePrefix.push_back('\'');
            alternativePrefix += syllable;
            ++syllableIndex;

            if (cache.known(dict, prefixWord, alternativePrefix)) {
                if (cache.known(dict, prefixWord, currentPrefix)) {
                    continue;
                }
                return context.ime()->model()->maxNgramLength(modelWords) <= 1;
            }
        }
    }
    return false;
}

// A repeated polyphonic character can inherit a pronunciation from a known
// prefix. Keep an explicit full dictionary entry authoritative, then reject a
// different tail reading when that prefix already fixes the same character.
bool conflictsWithRepeatedCharacterReading(
    const libime::PinyinContext &context,
    const libime::SentenceResult &candidate,
    const libime::PinyinLatticeNode &target, std::string_view current,
    PhraseReadingCache &cache) {
    const auto &dict = *context.ime()->dict();
    const auto targetCharacter = utf8::getChar(target.word());
    std::string prefixWord;
    std::string prefixReading;
    std::vector<std::pair<uint32_t, std::string>> prefixCharacters;
    for (const auto *node : candidate.sentence()) {
        if (node == &target) {
            break;
        }
        const auto &pinyinNode = node->as<libime::PinyinLatticeNode>();
        const auto &encoded = pinyinNode.encodedPinyin();
        if (encoded.empty() || pinyinNode.isCorrection() ||
            pinyinNode.isPartialLongWordCompletion()) {
            return false;
        }
        const auto characters = utf8::MakeUTF8StringViewRange(node->word());
        if (utf8::length(node->word()) != encoded.size() / 2) {
            return false;
        }
        size_t syllableIndex = 0;
        for (const auto character : characters) {
            const auto syllable = libime::PinyinEncoder::decodeFullPinyin(
                std::string_view(encoded).substr(syllableIndex * 2, 2));
            prefixWord.append(character);
            if (!prefixReading.empty()) {
                prefixReading.push_back('\'');
            }
            prefixReading += syllable;
            prefixCharacters.emplace_back(utf8::getChar(character), syllable);
            if (prefixCharacters.size() > 1 &&
                cache.known(dict, prefixWord, prefixReading)) {
                for (const auto &[codepoint, reading] : prefixCharacters) {
                    if (codepoint == targetCharacter && reading != current) {
                        return true;
                    }
                }
            }
            ++syllableIndex;
        }
    }
    return false;
}

// A valid single-character reading can still contradict the dictionary
// reading of the assembled word. Check one alternate reading at a time.
bool conflictsWithPhraseReading(const libime::PinyinContext &context,
                                const libime::SentenceResult &candidate,
                                std::string_view word,
                                PhraseReadingCache &cache) {
    const auto &dict = *context.ime()->dict();
    const auto reading = context.candidateFullPinyin(candidate);
    // A real entry for the complete reading takes precedence over ambiguous
    // readings of any shorter prefix within that phrase.
    if (cache.known(dict, word, reading)) {
        return false;
    }
    size_t offset = 0;
    for (const auto *node : candidate.sentence()) {
        const auto &py = node->as<libime::PinyinLatticeNode>();
        const auto &encoded = py.encodedPinyin();
        if (encoded.empty()) {
            continue;
        }
        const auto current = libime::PinyinEncoder::decodeFullPinyin(encoded);
        if (encoded.size() == 2 && utf8::length(node->word()) == 1) {
            const auto initial = static_cast<libime::PinyinInitial>(encoded[0]);
            const bool abbreviated = isBareInitial(context, py, initial);
            if (!abbreviated && conflictsWithRepeatedCharacterReading(
                                    context, candidate, py, current, cache)) {
                return true;
            }
            for (const auto &other :
                 cache.readingsFor(utf8::getChar(node->word()))) {
                if (other == current) {
                    continue;
                }
                // A bare initial leaves the final unspecified. Compare the
                // mapped initials so grouped keys and zh/ch stay distinct.
                if (abbreviated) {
                    // Ignore fuzzy spellings, as the dictionary encoder does.
                    const auto [begin, end] =
                        libime::getPinyinMapV2().equal_range(other);
                    const auto it = std::find_if(begin, end, [](const auto &p) {
                        return p.flags() == libime::PinyinFuzzyFlag::None;
                    });
                    if (it == end || it->initial() == initial) {
                        continue;
                    }
                }
                auto alternative = reading;
                alternative.replace(offset, current.size(), other);
                if (cache.known(dict, word, alternative)) {
                    return true;
                }
                if (!abbreviated && conflictsWithDictionaryPrefixReading(
                                        context, candidate, py, current, other,
                                        cache)) {
                    return true;
                }
            }
        }
        offset += current.size() + 1;
    }
    return false;
}

CandidateKind
candidateKind(const PinyinAbstractCandidateWord &candidate,
              std::string_view text,
              const std::vector<libime::SentenceResult> &pinyinCandidates,
              size_t inputLength, const libime::LanguageModelBase &model,
              const std::function<bool(std::string_view)> &isCommonEnglish) {
    const bool single = utf8::length(text) == 1;
    if (!candidate.isPinyinCandidate() &&
        dynamic_cast<const SpellCandidateWord *>(&candidate)) {
        return isCommonEnglish(text) ? CandidateKind::CommonEnglish
                                     : CandidateKind::RareEnglish;
    }
    // Custom phrases, cloud results and stroke matches sit where the user or
    // the engine put them.
    if (!candidate.isPinyinCandidate() || candidate.isCustomPhrase()) {
        return single ? CandidateKind::PinnedSingle
                      : CandidateKind::PinnedPhrase;
    }
    const auto &sentence =
        pinyinCandidates[static_cast<const PinyinCandidateWord &>(candidate)
                             .candidateIndex()]
            .sentence();
    // Characters the language model has never seen are too rare to be listed
    // ahead of words.
    const bool exact =
        candidate.selectLength() == inputLength &&
        std::ranges::none_of(
            sentence, [single, &model](const libime::LatticeNode *node) {
                return node->as<libime::PinyinLatticeNode>().isCorrection() ||
                       (single && model.isNodeUnknown(*node));
            });
    if (single) {
        return exact ? CandidateKind::Single : CandidateKind::LooseSingle;
    }
    if (!exact) {
        return CandidateKind::LoosePhrase;
    }
    return sentence.size() == 1 ? CandidateKind::Phrase
                                : CandidateKind::Sentence;
}

std::optional<int> selectCharFromCandidateIndex(const Key &key,
                                                PinyinEngineConfig &config) {
    if (key.check(*config.selectLastCharFromPhrase)) {
        return -1;
    }
    if (int idx = key.keyListIndex(*config.selectCharFromPhrase); idx >= 0) {
        return idx;
    }
    return std::nullopt;
}

} // namespace

PinyinState::PinyinState(PinyinEngine *engine)
    : context_(engine->ime()), groupedKeys_(defaultGroupedKeys()),
      configuredGroupedKeys_(defaultGroupedKeys()) {
    context_.setMaxSentenceLength(35);
}

void PinyinEngine::initPredict(InputContext *inputContext) {
    auto *state = inputContext->propertyFor(&factory_);
    // clear state no matter what.
    state->predictWords_.reset();
    auto &context = state->context_;
    // PinyinContext::state() may reference internal WordNode objects. Compute
    // prediction results before appending the selected words to the context.
    auto lmState = context.state();
    auto selected = context.selectedWordsWithPinyin();
    std::optional<
        std::vector<std::pair<std::string, libime::PinyinPredictionSource>>>
        words;
    if (!selected.empty() && *config_.predictionEnabled) {
        words = prediction_.predict(lmState, selected, *config_.predictionSize);
    }
    if (*config_.keepCurrentContext) {
        context.appendContextWordsWithPinyin(selected);
    }
    if (selected.empty() || !*config_.predictionEnabled) {
        return;
    }

    if (auto candidateList = predictCandidateList(this, *words)) {
        auto &inputPanel = inputContext->inputPanel();
        state->predictWords_ = std::move(selected);
        inputPanel.setCandidateList(std::move(candidateList));
    } else {
        return;
    }
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

void PinyinEngine::updatePredict(InputContext *inputContext) {
    inputContext->inputPanel().reset();

    auto *state = inputContext->propertyFor(&factory_);
    assert(state->predictWords_.has_value());
    if (*config_.keepCurrentContext) {
        state->context_.setContextWordsWithPinyin(*state->predictWords_);
    }
    auto words =
        prediction_.predict(ime_->model()->nullState(), *state->predictWords_,
                            *config_.predictionSize);
    if (auto candidateList = predictCandidateList(this, words)) {
        auto &inputPanel = inputContext->inputPanel();
        inputPanel.setCandidateList(std::move(candidateList));
    } else {
        // Clear if we can't do predict.
        // This help other code to detect whether we are in predict.
        state->predictWords_.reset();
    }
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

#ifdef FCITX_HAS_LUA
std::vector<std::string>
PinyinEngine::luaCandidateTrigger(InputContext *ic,
                                  const std::string &candidateString,
                                  const char *function) {
    std::vector<std::string> result;
    RawConfig arg;
    arg.setValue(candidateString);
    auto ret = imeapi()->call<ILuaAddon::invokeLuaFunction>(
        ic, function, arg);
    const auto *length = ret.valueByPath("Length");
    try {
        if (length) {
            auto n = std::stoi(*length);
            for (int i = 0; i < n; i++) {
                const auto *candidate = ret.valueByPath(std::to_string(i));
                if (candidate && !candidate->empty()) {
                    result.push_back(*candidate);
                }
            }
        }
    } catch (...) {
    }
    return result;
}
#endif

std::optional<std::string> PinyinEngine::projectCandidate(
    InputContext *ic, const std::string &text, bool prediction,
    bool rawTail, bool commit) const {
    auto *frontend = instance_->addonManager().addon("androidfrontend");
    if (!frontend || text.empty()) return std::nullopt;
    const auto *state = ic->propertyFor(&factory_);
    std::vector<std::pair<size_t, bool>> selections;
    if (!prediction && !state->selections_.empty()) {
        selections.reserve(state->selections_.size());
        for (const auto &choice : state->selections_) {
            selections.emplace_back(choice.textEnd, choice.symbol);
        }
    }
    if (rawTail && selections.empty()) return std::nullopt;
    try {
        return frontend->call<IAndroidFrontend::pinyinCandidateText>(
            ic, state->scheme_, prediction, text, selections, rawTail, commit);
    } catch (const std::runtime_error &error) {
        if (std::string_view(error.what()) !=
            IAndroidFrontend::pinyinCandidateText::Name::data()) throw;
    }
    return std::nullopt;
}

void PinyinEngine::commitCandidate(InputContext *ic, const std::string &text,
                                   bool prediction, bool rawTail) const {
    if (!projectCandidate(ic, text, prediction, rawTail, true)) {
        ic->commitString(text);
    }
}

void PinyinEngine::commitDefault(InputContext *ic) const {
    bool raw = false;
    const auto text = decodedSentence(ic, raw);
    commitCandidate(ic, text, false, raw);
}

std::optional<std::string> PinyinEngine::replacementPreview(InputContext *ic) const {
    const auto *state = ic->propertyFor(&factory_);
    if (*config_.preeditMode != PreeditMode::CommitPreview ||
        !state->literalInput_.empty() || state->context_.empty() ||
        state->mode_ != PinyinMode::Normal) return std::nullopt;
    const auto &preedit = ic->inputPanel().clientPreedit();
    if (preedit.size() != 1) return std::nullopt;
    return projectCandidate(ic, preedit.stringAt(0), false, state->previewRawTail_, false);
}

std::string PinyinEngine::decodedSentence(InputContext *inputContext, bool &raw) const {
    const auto &context = inputContext->propertyFor(&factory_)->context_;
    const auto &decoded = context.candidates();
    const auto *tab = currentPinyinTabbed(inputContext);
    const bool blocked = tab && tab->defaultBlocked;
    const auto remaining = context.size() - context.selectedLength();
    if (!blocked) {
        if (decoded.empty() || decoded.front().sentence().size() != 1) {
            return context.sentence();
        }
        const auto *node = decoded.front().sentence().front();
        if (node->to()->index() != remaining ||
            !isRareReading(node->as<libime::PinyinLatticeNode>().encodedPinyin(),
                           node->word())) {
            return context.sentence();
        }
    }

    // Preview and automatic commits must follow the first eligible result.
    // A partial selection would discard the unconsumed tail of the input.
    const auto list = inputContext->inputPanel().candidateList();
    if (list && list->size() > 0) {
        const auto *page = list->toPageable();
        const auto *bulk = list->toBulk();
        const auto &first = page && page->hasPrev() && bulk
                                ? bulk->candidateFromAll(0)
                                : list->candidate(0);
        if (const auto *lua = dynamic_cast<const LuaCandidateWord *>(&first);
            lua && lua->isCodeTrigger() && context.selectedLength() == 0 &&
            context.cursor() == context.size() &&
            !context.hasSelectedSyllable(0, context.size())) {
            return first.text().toString();
        }
        const auto complete = [remaining](const CandidateWord &candidate) {
            const auto *word =
                dynamic_cast<const PinyinAbstractCandidateWord *>(&candidate);
            if (!word || word->isDeferredFallback() || candidate.isPlaceHolder() ||
                word->selectLength() != remaining) return false;
            const auto *cloud =
                dynamic_cast<const CustomCloudPinyinCandidateWord *>(word);
            return !cloud || (cloud->filled() && !cloud->word().empty());
        };
        if (complete(first)) {
            return context.selectedSentence() + first.text().toString();
        }
        if (blocked && bulk) {
            for (int i = 0; i < bulk->totalSize(); ++i) {
                const auto &candidate = bulk->candidateFromAll(i);
                if (complete(candidate)) {
                    return context.selectedSentence() + candidate.text().toString();
                }
            }
        }
    }
    // The full lattice still contains blocked results. Preserve all the
    // remaining input if filtering left only incomplete candidates.
    if (blocked) {
        raw = true;
        return preeditCommitString(inputContext);
    }

    // A cursor inside a syllable can restrict the list to a prefix. Look
    // for a complete result in the full lattice without moving the cursor.
    const bool sensitive = inputContext->capabilityFlags().testAny(
        CapabilityFlag::PasswordOrSensitive);
    for (const auto &candidate : decoded) {
        const auto &path = candidate.sentence();
        if (path.empty() || path.back()->to()->index() != remaining) {
            continue;
        }
        if (path.size() == 1) {
            const auto &code =
                path.front()->as<libime::PinyinLatticeNode>().encodedPinyin();
            const auto &text = path.front()->word();
            if (isRareReading(code, text) &&
                (sensitive || !ime_->model()->history().containsUnigramWithCode(
                                  {text, code}))) {
                continue;
            }
        }
        return context.selectedSentence() + candidate.toString();
    }
    raw = true;
    return preeditCommitString(inputContext);
}

std::pair<Text, Text> PinyinEngine::preedit(InputContext *inputContext) const {
    auto *state = inputContext->propertyFor(&factory_);
    PreeditMode mode =
        inputContext->capabilityFlags().test(CapabilityFlag::Preedit)
            ? *config_.preeditMode
            : PreeditMode::No;
    auto preeditWithCursor = this->preeditWithCursor(inputContext);
    // client preedit can be empty/pinyin/preview depends on config
    Text clientPreedit;
    Text preedit;
    switch (mode) {
    case PreeditMode::ComposingPinyin:
        if (*config_.preeditCursorPositionAtBeginning) {
            clientPreedit.append(
                preeditWithCursor.first.substr(0, preeditWithCursor.second),
                {TextFormatFlag::HighLight, TextFormatFlag::Underline});
            clientPreedit.append(
                preeditWithCursor.first.substr(preeditWithCursor.second),
                TextFormatFlag::Underline);
            clientPreedit.setCursor(0);
        } else {
            clientPreedit.append(preeditWithCursor.first,
                                 TextFormatFlag::Underline);
            clientPreedit.setCursor(preeditWithCursor.second);
        }
        break;
    case PreeditMode::CommitPreview:
        state->previewRawTail_ = false;
        clientPreedit.append(!state->literalInput_.empty()
                                 ? preeditWithCursor.first
                                 : decodedSentence(inputContext, state->previewRawTail_),
                             TextFormatFlag::Underline);
        if (*config_.preeditCursorPositionAtBeginning) {
            clientPreedit.setCursor(0);
        } else {
            clientPreedit.setCursor(!state->literalInput_.empty()
                                        ? preeditWithCursor.second
                                        : clientPreedit.textLength());
        }
        [[fallthrough]];
    case PreeditMode::No:
        preedit.append(preeditWithCursor.first);
        preedit.setCursor(preeditWithCursor.second);
        break;
    }
    return {std::move(clientPreedit), std::move(preedit)};
}

std::string
PinyinEngine::preeditCommitString(InputContext *inputContext) const {
    auto *state = inputContext->propertyFor(&factory_);
    if (!state->literalInput_.empty()) {
        return literalPreedit(*state, highlightedCandidate(inputContext)).first;
    }
    // Use const ref to avoid accidentally change anything.
    const auto &context = state->context_;

    const auto &userInput = context.userInput();
    const auto selectedLength = context.selectedLength();

    const auto remaining = std::string_view(userInput).substr(selectedLength);
    return context.selectedSentence() +
           (state->groupedInput_
                ? groupedInputText(
                      remaining, state->groupedKeys_,
                      state->groupedSourceProfile_->validInput().contains(';'))
                : std::string(remaining));
}

std::string PinyinEngine::preeditCommitString(InputContext *inputContext,
                                              bool withSeparator) const {
    const auto *state = inputContext->propertyFor(&factory_);
    if (!state->literalInput_.empty()) {
        return literalPreedit(*state, highlightedCandidate(inputContext)).first;
    }
    auto text = preeditWithCursor(inputContext, true).first;
    if (!withSeparator) {
        const auto *state = inputContext->propertyFor(&factory_);
        const auto prefixLength = state->context_.selectedSentence().size();
        text.erase(
            std::remove_if(text.begin() + prefixLength, text.end(),
                           [](char chr) { return chr == ' ' || chr == '\''; }),
            text.end());
    }
    return text;
}

std::pair<std::string, size_t> PinyinEngine::preeditWithCursor(
    InputContext *inputContext, bool forCommit,
    std::vector<libime::PinyinPreeditSyllable> *shownSyllables,
    std::optional<size_t> cursorOverride) const {
    if (shownSyllables) {
        shownSyllables->clear();
    }
    const auto *state = inputContext->propertyFor(&factory_);
    const auto &context = state->context_;
    const auto cursor = cursorOverride.value_or(context.cursor());
    const auto *word = highlightedCandidate(inputContext);
    if (!state->literalInput_.empty()) {
        return literalPreedit(*state, word);
    }
    if (!forCommit && word && isEnglishCandidate(word->text().toString())) {
        const auto prefix = context.selectedSentence();
        const auto suffix =
            context.userInput().substr(context.selectedLength());
        return {prefix +
                    (state->groupedInput_ ? groupedExactText(suffix) : suffix),
                prefix.size() + cursor - context.selectedLength()};
    }

    // Display positions can change with paging, filtering or ranking.
    // The candidate's decoder index always refers to the list at the cursor.
    const libime::SentenceResult *highlighted = nullptr;
    const auto *candidate =
        forCommit ? dynamic_cast<const PinyinCandidateIndexInterface *>(word)
                  : dynamic_cast<const PinyinCandidateWord *>(word);
    if (candidate && candidate->candidateIndex() >= 0) {
        const auto &toCursor = context.candidatesToCursor();
        const auto index = static_cast<size_t>(candidate->candidateIndex());
        if (index < toCursor.size() && !toCursor[index].sentence().empty()) {
            highlighted = &toCursor[index];
        }
    }
    if (!forCommit && !state->groupedInput_) {
        const bool inlinePreedit =
            *config_.preeditMode == PreeditMode::ComposingPinyin &&
            inputContext->capabilityFlags().test(CapabilityFlag::Preedit);
        return context.preeditWithCursor(
            *config_.showActualPinyinInPreedit
                ? libime::PinyinPreeditMode::Pinyin
            : inlinePreedit ? libime::PinyinPreeditMode::ConfirmedPinyin
                            : libime::PinyinPreeditMode::ConfirmedPinyinPanel,
            shownSyllables, highlighted, cursor);
    }
    const auto input = std::string_view(context.userInput());
    const auto selected = context.selectedLength();
    const bool semicolon =
        state->groupedInput_ &&
        state->groupedSourceProfile_->validInput().contains(';');

    struct Syllable {
        size_t end;
        libime::PinyinInitial initial;
        libime::PinyinFinal final;
        bool confirmed = false;
    };
    std::map<size_t, Syllable> syllables;
    const auto collect = [&input](const libime::SentenceResult &result,
                                  size_t offset) {
        std::map<size_t, Syllable> spans;
        for (const auto *node : result.sentence()) {
            const auto encoded = std::string_view(
                node->as<libime::PinyinLatticeNode>().encodedPinyin());
            size_t syllableIndex = 0;
            const auto &path = node->path();
            for (size_t i = 1; i < path.size(); ++i) {
                auto from = offset + path[i - 1]->index();
                auto to = offset + path[i]->index();
                if (to > input.size()) {
                    continue;
                }
                // Separators belong to the path, but carry no encoded syllable.
                while (from < to && input[from] == '\'') {
                    ++from;
                }
                while (to > from && input[to - 1] == '\'') {
                    --to;
                }
                if (from == to) {
                    continue;
                }
                if (syllableIndex * 2 + 2 <= encoded.size()) {
                    spans.emplace(
                        from, Syllable{to,
                                       static_cast<libime::PinyinInitial>(
                                           encoded[syllableIndex * 2]),
                                       static_cast<libime::PinyinFinal>(
                                           encoded[syllableIndex * 2 + 1])});
                }
                ++syllableIndex;
            }
        }
        return spans;
    };
    const auto &candidates = context.candidates();
    const auto *best = candidates.empty() ? nullptr : &candidates.front();
    const auto *visible = highlighted ? highlighted : best;
    if (visible) {
        syllables = collect(*visible, selected);
    }
    // A partial word only replaces the prefix. Keep the original decoding
    // beyond it unless its boundary splits a syllable (e.g. xian -> xi + an).
    if (visible && visible != best && best) {
        const auto end = selected + visible->sentence().back()->to()->index();
        if (end < input.size()) {
            auto tail = collect(*best, selected);
            const auto after = tail.lower_bound(end);
            if (after != tail.begin() && std::prev(after)->second.end > end) {
                libime::PinyinContext suffix(context.ime());
                suffix.setUseShuangpin(context.useShuangpin());
                suffix.setShuangpinProfile(context.shuangpinProfile());
                suffix.setCorrectionEnabled(!state->groupedInput_);
                suffix.type(input.substr(end));
                if (!suffix.candidates().empty()) {
                    syllables.merge(collect(suffix.candidates()[0], end));
                }
            } else {
                syllables.insert(after, tail.end());
            }
        }
    }

    // The best sentence can stop before a confirmed pair. Its reading and
    // boundaries still belong to the composition, even without a word match.
    if (state->groupedInput_) {
        for (const auto &[from, to, reading] : context.confirmedSyllables()) {
            syllables.insert_or_assign(
                from, Syllable{to, reading.initial(), reading.final(), true});
        }
    }

    auto text = context.selectedSentence();
    std::vector<size_t> cursorPositions(input.size() + 1, text.size());
    bool previousSyllable = false;
    for (size_t from = selected; from < input.size();) {
        size_t to = from + 1;
        std::string shown;
        size_t initialLength = 0;
        if (input[from] == '\'') {
            shown = "'";
        } else if (const auto span = syllables.find(from);
                   span != syllables.end()) {
            to = span->second.end;
            const auto &syllable = span->second;
            const auto code = input.substr(from, to - from);
            const auto final = code.size() == 1 && !syllable.confirmed
                                   ? libime::PinyinFinal::Invalid
                                   : syllable.final;
            if (*config_.showActualPinyinInPreedit) {
                shown = libime::PinyinEncoder::initialFinalToPinyinString(
                    syllable.initial, final);
                initialLength =
                    libime::PinyinEncoder::initialToString(syllable.initial)
                        .size();
            } else {
                if (state->groupedInput_) {
                    std::string projected(code);
                    for (auto &key : projected) {
                        if (const auto letter = groupedExactLetter(key)) {
                            const auto group = std::ranges::find_if(
                                state->groupedKeys_,
                                [letter](const auto &letters) {
                                    return letters.find(letter) !=
                                           std::string::npos;
                                });
                            key = group == state->groupedKeys_.end()
                                      ? letter
                                      : group->front();
                        }
                    }
                    const auto key = groupedPreeditCodeKey(
                        projected, syllable.initial, final);
                    if (const auto spelling =
                            state->groupedPreeditCodes_.find(key);
                        spelling != state->groupedPreeditCodes_.end()) {
                        shown = spelling->second;
                        for (size_t i = 0; i < code.size() && i < shown.size();
                             ++i) {
                            if (const auto letter =
                                    groupedExactLetter(code[i])) {
                                shown[i] = letter;
                            }
                        }
                    }
                } else {
                    shown = code;
                }
            }
        }
        if (shown.empty()) {
            const auto code = input.substr(from, to - from);
            shown = forCommit ? (state->groupedInput_ ? groupedExactText(code)
                                                      : std::string(code))
                              : groupedInputText(code, state->groupedKeys_,
                                                 semicolon, false);
        }
        const bool isSyllable = input[from] != '\'';
        if (shownSyllables && isSyllable) {
            shownSyllables->push_back({from, to, shown});
        }
        if (previousSyllable && isSyllable) {
            text += ' ';
        }
        const auto start = text.size();
        text += shown;
        for (size_t at = from + 1; at <= to; ++at) {
            const auto offset =
                at == to ? shown.size()
                : *config_.showActualPinyinInPreedit && initialLength
                    ? std::min(initialLength, shown.size())
                    : std::min(at - from, shown.size());
            cursorPositions[at] = start + offset;
        }
        previousSyllable = isSyllable;
        from = to;
    }
    return {std::move(text), cursorPositions[cursor]};
}

void PinyinEngine::setGroupedInput(InputContext *inputContext, bool grouped,
                                   const std::vector<std::string> *groups) {
    auto *state = inputContext->propertyFor(&factory_);
    const auto source = ime_->shuangpinProfile();
    if (grouped && !groups) {
        groups = &state->configuredGroupedKeys_;
    }
    if (state->groupedInput_ == grouped &&
        (!grouped || state->groupedSourceProfile_ == source) &&
        (!groups || state->groupedKeys_ == *groups)) {
        return;
    }
    std::vector<std::string> normalizedGroups;
    if (groups) {
        normalizedGroups = *groups;
        std::ranges::sort(normalizedGroups);
        groups = &normalizedGroups;
    }
    // A profile can change before Android sends its next layout transaction.
    if (grouped && !validGroupedKeys(groups ? *groups : state->groupedKeys_,
                                     source->validInput().contains(';'))) {
        normalizedGroups = defaultGroupedKeys();
        groups = &normalizedGroups;
    }
    const bool groupsChanged = groups && state->groupedKeys_ != *groups;
    if (!groupsChanged && state->groupedInput_ == grouped &&
        (!grouped || state->groupedSourceProfile_ == source)) {
        return;
    }
    // Finish the old composition before changing its interpretation. This
    // also handles a physical keyboard taking over from the compact layout.
    if (!state->context_.empty() || !state->literalInput_.empty()) {
        if (!state->literalInput_.empty() || state->context_.candidates().empty()) {
            const auto text = preeditCommitString(inputContext);
            if (!text.empty()) commitCandidate(inputContext, text, false, true);
        } else {
            commitDefault(inputContext);
        }
        doReset(inputContext);
    }
    if (grouped && !*config_.compactTypoDefaultApplied) {
        // Apply after committing the old composition: changing IME flags
        // clears matching contexts.
        config_.fuzzyConfig.mutableValue()->commonTypo.setValue(false);
        config_.compactTypoDefaultApplied.setValue(true);
        if (const auto *entry = instance_->inputMethodEntry(inputContext)) {
            auto &saved = ensurePerImConfig(entry->uniqueName());
            saved.fuzzyConfig.mutableValue()->commonTypo.setValue(false);
            saved.compactTypoDefaultApplied.setValue(true);
            safeSaveAsIni(saved, StandardPathsType::PkgConfig,
                          perImConfigPath(entry->uniqueName()));
        }
        ime_->setFuzzyFlags(ime_->fuzzyFlags()
                               .unset(libime::PinyinFuzzyFlag::CommonTypo)
                               .unset(libime::PinyinFuzzyFlag::AdvancedTypo));
    }
    if (groupsChanged) {
        state->groupedKeys_ = *groups;
    }
    if (grouped && (groupsChanged || state->groupedSourceProfile_ != source)) {
        const auto mapping = groupedKeyMapping(state->groupedKeys_);
        std::unordered_map<char, std::vector<char>> expandedMapping;
        for (const auto &[key, representative] : mapping) {
            auto &alternatives = expandedMapping[key];
            alternatives.push_back(representative);
            if (charutils::islower(key)) {
                alternatives.push_back(GroupedExactCharacters[key - 'a']);
            }
        }
        state->groupedProfile_ = std::make_shared<libime::ShuangpinProfile>(
            *source, expandedMapping);
        state->groupedSourceProfile_ = source;
        auto scope = shuangpinSelectionScope(*source, state->scheme_);
        for (const auto &group : state->groupedKeys_) {
            scope += ':';
            scope += group;
        }
        scope += ':';
        state->groupedPinPrefix_ = pinKey(scope);
        state->groupedPreeditCodes_.clear();
        for (const auto &[code, syllables] : source->table()) {
            std::string mapped;
            for (const auto key : code) {
                const auto group = mapping.find(key);
                if (group == mapping.end()) {
                    break;
                }
                mapped += group->second;
            }
            if (mapped.size() != code.size()) {
                continue;
            }
            for (const auto &[syllable, flags] : syllables) {
                if (flags == libime::PinyinFuzzyFlag::None) {
                    state->groupedPreeditCodes_.try_emplace(
                        groupedPreeditCodeKey(mapped, syllable.initial(),
                                              syllable.final()),
                        code);
                }
            }
        }
    }
    state->context_.setShuangpinProfile(grouped ? state->groupedProfile_
                                                : nullptr);
    if (grouped) {
        state->context_.setCorrectionEnabled(false);
    }
    state->groupedInput_ = grouped;
}

void PinyinEngine::updatePreedit(InputContext *inputContext) const {
    auto &inputPanel = inputContext->inputPanel();
    auto [clientPreedit, preedit] = this->preedit(inputContext);
    inputPanel.setClientPreedit(clientPreedit);
    inputPanel.setPreedit(preedit);
}

std::string PinyinEngine::compactKeyGroup(InputContext *ic, uint32_t sym) const {
    if (sym >= GroupedKeyBase && sym < GroupedKeyBase + GroupedKeys.size()) {
        return std::string(GroupedKeys[sym - GroupedKeyBase]);
    }
    if (!ic || sym < GroupedRepresentativeBase ||
        sym >= GroupedRepresentativeBase + GroupedAlphabetSize) {
        return {};
    }
    const auto index = sym - GroupedRepresentativeBase;
    const char representative = index == 26 ? ';' : char('a' + index);
    const auto &groups = ic->propertyFor(&factory_)->configuredGroupedKeys_;
    const auto found = std::ranges::find_if(groups, [representative](const auto &group) {
        return group.front() == representative;
    });
    return found == groups.end() ? std::string{} : *found;
}

std::vector<CandidateAction>
PinyinEngine::preeditSyllableActions(InputContext *inputContext) const {
    if (!inputContext) {
        return {};
    }
    const auto *entry = instance_->inputMethodEntry(inputContext);
    if (!entry || entry->addon() != "pinyin") {
        return {};
    }
    const auto *state = inputContext->propertyFor(&factory_);
    const auto &context = state->context_;
    if (context.cursor() != context.size() ||
        !state->literalInput_.empty() || state->englishInput_) {
        return {};
    }
    auto *tabbed = currentPinyinTabbed(inputContext);
    if (!tabbed || tabbed->inStrokeFilterMode()) {
        return {};
    }
    if (inputContext->inputPanel().preedit().empty()) {
        // The Android strip is hidden without panel preedit. Clear stale action
        // IDs without traversing candidates to build a projection.
        return tabbed->preeditSyllableActions({});
    }
    std::vector<libime::PinyinPreeditSyllable> syllables;
    preeditWithCursor(inputContext, false, &syllables);
    return tabbed->preeditSyllableActions(syllables);
}

// The regular Pinyin list has a tab controller even when no tabs are
// currently selected. Filter once before the first presentation is built.
bool PinyinEngine::applyCandidateBlocks(
    InputContext *ic, CommonCandidateList &list,
    PinyinCandidatePresentation *presentation, bool tabChanged) const {
    auto *tab = dynamic_cast<PinyinTabbedCandidateList *>(list.toTabbed());
    if (!tab) return false;
    auto *frontend = instance_->addonManager().addon("androidfrontend");
    uint64_t version = 0;
    std::function<bool(const std::string &)> blocked;
    if (frontend) {
        try {
            blocked = frontend->call<IAndroidFrontend::pinyinBlockFilter>(ic, version);
        } catch (const std::runtime_error &error) {
            if (std::string_view(error.what()) !=
                IAndroidFrontend::pinyinBlockFilter::Name::data()) throw;
        }
    }
    uint64_t conversion = 0;
    if (blocked) {
        if (auto *converter = instance_->addonManager().addon("chttrans")) {
            try {
                conversion = converter->call<IChttrans::outputConversionVersion>(ic);
            } catch (const std::runtime_error &error) {
                if (std::string_view(error.what()) !=
                    IChttrans::outputConversionVersion::Name::data()) throw;
                // An older converter cannot signal a toggle. Always recheck.
                conversion = UINT64_MAX;
            }
        }
    }
    if (!tabChanged && version == tab->blockedVersion &&
        conversion != UINT64_MAX && conversion == tab->conversionVersion &&
        (tab->pendingCloud.isNull() ||
         (tab->pendingCloud.isValid() && !tab->pendingCloud.get()->filled())) &&
        (!presentation || !presentation->modified())) return false;
    tab->pendingCloud.unwatch();
    tab->blockedVersion = version;
    tab->conversionVersion = conversion;
    const bool restore = tab->hasBlockedWords;
    tab->hasBlockedWords = false;
    const bool oldDefaultBlocked = std::exchange(tab->defaultBlocked, false);
    if (!blocked && !restore && !tabChanged) return oldDefaultBlocked;

    // Gather matching identities from the unfiltered source. A hit does
    // not need a second round of output conversion or string hashing.
    std::unordered_set<const CandidateWord *> excluded;
    if (blocked) {
        auto *state = ic->propertyFor(&factory_);
        if (conversion) {
            const auto &scheme = instance_->inputMethodEntry(ic)->uniqueName();
            if (conversion == UINT64_MAX || state->blockCacheVersion_ != version ||
                state->blockCacheConversion_ != conversion ||
                state->blockCacheScheme_ != scheme) {
                state->convertedBlocks_.assign(65536, 0);
                state->supplementaryBlocks_.assign(4096, 0);
                state->blockCacheVersion_ = version;
                state->blockCacheConversion_ = conversion;
                state->blockCacheScheme_ = scheme;
            }
        }
        const auto matches = [&](const Text &text) {
            if (conversion) {
                // Short codes can generate thousands of the same Hanzi on
                // successive keys. Keep phrase conversion context-sensitive.
                if (text.size() == 1 && utf8::length(text.stringAt(0)) == 1) {
                    const auto code = utf8::getChar(text.stringAt(0));
                    if (code < state->convertedBlocks_.size()) {
                        auto &slot = state->convertedBlocks_[code];
                        if (!slot) {
                            slot = blocked(instance_->outputFilter(ic, text).toString()) ? 2 : 1;
                        }
                        return slot == 2;
                    }
                    auto &slot = state->supplementaryBlocks_[code % state->supplementaryBlocks_.size()];
                    if ((slot >> 1) == code) return (slot & 1) != 0;
                    const bool hit = blocked(instance_->outputFilter(ic, text).toString());
                    slot = (code << 1) | hit;
                    return hit;
                }
                return blocked(instance_->outputFilter(ic, text).toString());
            }
            if (text.size() != 1) return blocked(text.toString());
            const auto &raw = text.stringAt(0);
            return blocked(raw);
        };
        const auto &decoded = state->context_.candidates();
        tab->defaultBlocked = !decoded.empty() && matches(Text(decoded.front().toString()));
        for (size_t i = 0, n = list.originSize(); i < n; ++i) {
            const auto &word = list.originCandidate(i);
            if (*config_.cloudPinyinEnabled && tab->pendingCloud.isNull()) {
                const auto *cloud =
                    dynamic_cast<const CustomCloudPinyinCandidateWord *>(&word);
                if (cloud && !cloud->filled()) tab->pendingCloud = cloud->watch();
            }
            if (!word.sourceCandidate() && !word.isPlaceHolder() && matches(word.text())) {
                excluded.insert(&word);
            }
        }
    }
    tab->hasBlockedWords = !excluded.empty();
    if (!restore && !tabChanged && excluded.empty()) {
        return oldDefaultBlocked != tab->defaultBlocked;
    }

    std::function<bool(const CandidateWord &)> visible;
    const bool filterTab = tab->hasFilter();
    if (filterTab || !excluded.empty()) {
        visible = [&](const CandidateWord &word) {
            return !excluded.contains(&word) && (!filterTab || tab->filter(word));
        };
    }
    if (presentation) {
        presentation->filterOriginal(visible);
        presentation->refresh();
    } else if (visible) {
        list.setFilter(visible);
    } else {
        list.clearFilter();
    }
    if (list.empty()) list.setGlobalCursorIndex(-1);
    else if (list.globalCursorIndex() < 0) list.setGlobalCursorIndex(0);
    return true;
}

int PinyinEngine::refreshAndroidCandidateFilter(InputContext *ic) const {
    const auto &list = ic->inputPanel().candidateList();
    auto *presentation = dynamic_cast<PinyinCandidatePresentation *>(list.get());
    auto *original = presentation ? presentation->original().get()
                                  : dynamic_cast<CommonCandidateList *>(list.get());
    if (!original || !currentPinyinTabbed(ic)) return -1;
    return applyCandidateBlocks(ic, *original, presentation) ? 1 : 0;
}

bool PinyinEngine::filterAndroidCandidates(
    InputContext *inputContext,
    const std::function<bool(const CandidateWord &)> &visible) const {
    const auto list = inputContext->inputPanel().candidateList();
    auto *presentation = dynamic_cast<PinyinCandidatePresentation *>(list.get());
    auto *common = presentation ? presentation->original().get()
                                : dynamic_cast<CommonCandidateList *>(list.get());
    if (!common) return false;

    auto *tabbed = currentPinyinTabbed(inputContext);
    const bool filterTab = tabbed && tabbed->hasFilter();
    std::function<bool(const CandidateWord &)> filter;
    if (filterTab || visible) {
        filter = [&](const CandidateWord &word) {
            return (!filterTab || tabbed->filter(word)) && (!visible || visible(word));
        };
    }
    if (presentation) {
        presentation->filterOriginal(filter);
        presentation->refresh();
    } else if (filter) {
        common->setFilter(filter);
    } else {
        common->clearFilter();
    }
    return true;
}

void PinyinEngine::refreshCandidatePreedit(InputContext *inputContext) const {
    updatePreedit(inputContext);
    inputContext->updatePreedit();
}

void PinyinEngine::updatePuncPreedit(InputContext *inputContext) const {
    auto candidateList = inputContext->inputPanel().candidateList();

    if (inputContext->capabilityFlags().test(CapabilityFlag::Preedit)) {
        if (candidateList->cursorIndex() >= 0) {
            Text preedit;

            const auto &candidate =
                candidateList->candidate(candidateList->cursorIndex());
            if (const auto *puncCandidate =
                    dynamic_cast<const PinyinPunctuationCandidateWord *>(
                        &candidate)) {
                preedit.append(puncCandidate->word());
            }

            preedit.setCursor(preedit.textLength());
            inputContext->inputPanel().setClientPreedit(preedit);
        }
        inputContext->updatePreedit();
    }
}

void PinyinEngine::updatePuncCandidate(
    InputContext *inputContext, const std::string &original,
    const std::vector<std::string> &candidates) const {
    inputContext->inputPanel().reset();
    auto *state = inputContext->propertyFor(&factory_);
    auto puncCandidateList = std::make_unique<CommonCandidateList>();
    puncCandidateList->setPageSize(*config_.pageSize);
    puncCandidateList->setCursorPositionAfterPaging(
        CursorPositionAfterPaging::ResetToFirst);
    for (const auto &result : candidates) {
        puncCandidateList->append<PinyinPunctuationCandidateWord>(
            this, result, original == result);
    }
    puncCandidateList->setCursorIncludeUnselected(false);
    puncCandidateList->setCursorKeepInSamePage(false);
    puncCandidateList->setGlobalCursorIndex(0);
    puncCandidateList->setSelectionKey(selectionKeys_);
    state->mode_ = PinyinMode::Punctuation;
    inputContext->inputPanel().setCandidateList(std::move(puncCandidateList));
    updatePuncPreedit(inputContext);
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

void PinyinEngine::prepareShuangpinSelection(InputContext *inputContext,
                                             size_t selectLength,
                                             std::string word,
                                             bool correction) {
    auto *state = inputContext->propertyFor(&factory_);
    state->pendingShuangpinSelection_.reset();
    const auto &context = state->context_;
    const bool groupedInput = state->groupedInput_;
    if (!shouldLearn(inputContext) || !context.useShuangpin() ||
        !context.shuangpinProfile() ||
        selectLength != context.size() - context.selectedLength() ||
        (!groupedInput && state->shuangpinCorrectionScope_.empty())) {
        return;
    }
    const auto scope = shuangpinSelectionScope(
        *context.shuangpinProfile(),
        std::string_view(context.userInput()).substr(context.selectedLength()));
    if (!groupedInput && scope != state->shuangpinCorrectionScope_) {
        return;
    }
    state->pendingShuangpinSelection_ = PinyinState::ShuangpinSelection{
        scope,           context.userInput(),      context.selectedSentence(),
        std::move(word), context.selectedLength(), correction};
}

void PinyinEngine::forgetShuangpinSelection(InputContext *inputContext,
                                            const CandidateWord &candidate,
                                            std::optional<bool> isOnFirstPage) {
    const auto *item =
        dynamic_cast<const ShuangpinCorrectionCandidate *>(&candidate);
    if (!item) {
        return;
    }
    const auto &context = inputContext->propertyFor(&factory_)->context_;
    if (context.useShuangpin() && context.shuangpinProfile()) {
        const auto &word = item->correction().word;
        const auto &encoded = item->correction().encodedPinyin;
        // Only rare readings use global coded history for first-page eligibility.
        // Ordinary correction resets stay scoped to this profile and key pair.
        if (isRareReading(encoded, word)) {
            ime_->model()->history().forgetUnigramWithCode({word, encoded});
            shuangpinHistory_.forget(word, readingSelectionCode(encoded));
        }
        // Frontends supply the actual visible homepage. Without that optional
        // hint, retain native page semantics for other clients and shortcuts.
        if (!isOnFirstPage.has_value()) {
            isOnFirstPage = false;
            const auto list = inputContext->inputPanel().candidateList();
            if (list) {
                const auto *bulk = list->toBulk();
                const auto count = std::max<size_t>(5, *config_.pageSize);
                for (size_t index = 0; index < count; ++index) {
                    if (bulk && bulk->totalSize() >= 0 &&
                        index >= static_cast<size_t>(bulk->totalSize())) {
                        break;
                    }
                    if (!bulk && index >= static_cast<size_t>(list->size())) {
                        break;
                    }
                    try {
                        const auto &candidate =
                            bulk ? bulk->candidateFromAll(index)
                                 : list->candidate(index);
                        if (candidate.text().toString() == word) {
                            isOnFirstPage = true;
                            break;
                        }
                    } catch (const std::invalid_argument &) {
                        break;
                    }
                }
            }
        }
        resetShuangpinCorrection(
            shuangpinHistory_, shuangpinPlacements_,
            shuangpinSelectionScope(*context.shuangpinProfile(),
                                    std::string_view(context.userInput())
                                        .substr(context.selectedLength())),
            word, *isOnFirstPage);
        updateUI(inputContext);
    }
}

bool PinyinEngine::candidateIsPreferredFallback(
    const CandidateWord *candidate) const {
    const auto *pinyin =
        dynamic_cast<const PinyinAbstractCandidateWord *>(candidate);
    return pinyin && pinyin->isPreferredFallback() &&
           !pinyin->isDeferredFallback();
}

bool PinyinEngine::candidateIsShuangpinCorrection(
    const CandidateWord *candidate) const {
    return dynamic_cast<const ShuangpinCorrectionCandidate *>(candidate) != nullptr;
}

bool PinyinEngine::candidateIsLua(const CandidateWord *candidate) const {
    return dynamic_cast<const LuaCandidateWord *>(candidate) != nullptr;
}

bool PinyinEngine::candidatePinyinAnnotationOnTop(
    const CandidateWord *candidate) const {
    if (*config_.pinyinAnnotationPlacement != PinyinAnnotationPlacement::Top ||
        !candidate || candidate->comment().empty()) {
        return false;
    }
    return dynamic_cast<const PinyinCandidateWord *>(candidate) ||
           dynamic_cast<const StrokeCandidateWord *>(candidate) ||
           dynamic_cast<const ShuangpinCorrectionCandidate *>(candidate);
}

bool PinyinEngine::shouldShowPinyinAnnotation(
    std::string_view candidate) const {
    if (utf8::length(candidate) != 1 || utf8::getChar(candidate) < 0x80) {
        return false;
    }
    switch (*config_.pinyinAnnotation) {
    case PinyinAnnotation::None:
        return false;
    case PinyinAnnotation::Rare:
        return !isStandardHanzi(utf8::getChar(candidate));
    case PinyinAnnotation::Always:
    case PinyinAnnotation::Auto:
        return true;
    }
    return false;
}

std::string PinyinEngine::candidatePinyinAnnotation(
    std::string_view candidate, std::string_view fullPinyin) {
    if (!shouldShowPinyinAnnotation(candidate)) {
        return {};
    }
    const bool alternate = *config_.pinyinAnnotation == PinyinAnnotation::Auto;
    auto *helper = pinyinhelper();
    if (!helper) {
        return alternate ? std::string{} : std::string(fullPinyin);
    }
    const auto readings = helper->call<IPinyinHelper::fullLookup>(
        utf8::getChar(candidate));
    if (readings.empty()) {
        return alternate ? std::string{} : std::string(fullPinyin);
    }

    const auto normalized = stringutils::replaceAll(
        stringutils::replaceAll(std::string(fullPinyin), "u:", "ü"), "v", "ü");
    const auto character = utf8::getChar(candidate);
    const auto usageBegin = std::lower_bound(
        std::begin(PinyinReadingData), std::end(PinyinReadingData), character,
        [](const auto &entry, uint32_t codepoint) {
            return entry.character < codepoint;
        });
    const auto usageFor = [&](std::string_view toned) {
        for (auto it = usageBegin;
             it != std::end(PinyinReadingData) && it->character == character;
             ++it) {
            if (it->reading == toned) {
                return std::pair{it->frequency, it->customary};
            }
        }
        return std::pair{0, false};
    };
    // Prefer observed per-reading frequencies, then a customary reading.
    // System dictionary weights are a fallback for unrecorded readings and
    // deliberately omit user learning so annotations do not fluctuate.
    const auto mostCommon = [&](const auto &excluded) {
        size_t best = readings.size();
        auto bestScore =
            std::tuple{0, false, -std::numeric_limits<float>::infinity()};
        for (size_t i = 0; i < readings.size(); ++i) {
            if (excluded(i)) {
                continue;
            }
            const auto &toned = std::get<0>(readings[i]);
            const auto &plain = std::get<1>(readings[i]);
            float score = -std::numeric_limits<float>::infinity();
            try {
                score = ime_->dict()
                            ->lookupWord(libime::PinyinDictionary::SystemDict,
                                         stringutils::replaceAll(plain, "ü", "v"),
                                         candidate)
                            .value_or(score);
            } catch (const std::invalid_argument &) {
                // The helper also contains syllabic readings unsupported by
                // the pinyin encoder; they have no system-dictionary weight.
            }
            const auto [frequency, customary] = usageFor(toned);
            const auto rank = std::tuple{frequency, customary, score};
            if (best == readings.size() || rank > bestScore) {
                best = i;
                bestScore = rank;
            }
        }
        return best;
    };

    size_t current = readings.size();
    bool explicitTone = false;
    for (size_t i = 0; i < readings.size(); ++i) {
        const auto &[toned, plain, tone] = readings[i];
        if (normalized == toned && toned != plain) {
            current = i;
            explicitTone = true;
            break;
        }
    }
    // Stroke input has no current pinyin; use the most common reading as its
    // baseline before selecting an alternate.
    if (current == readings.size()) {
        current = mostCommon([&](size_t i) {
            return !fullPinyin.empty() && std::get<1>(readings[i]) != normalized;
        });
    }
    // Preserve a decoder spelling not found in the helper table, rather than
    // replacing it with an unrelated reading.
    if (current == readings.size()) {
        return alternate ? std::string{} : std::string(fullPinyin);
    }
    const auto &currentToned = std::get<0>(readings[current]);
    const auto &currentPlain = std::get<1>(readings[current]);
    const auto [frequency, customary] = usageFor(currentToned);
    const bool currentKnown =
        explicitTone || frequency > 0 || customary ||
        std::ranges::none_of(readings, [&](const auto &reading) {
            return std::get<1>(reading) == currentPlain &&
                   std::get<0>(reading) != currentToned;
        });
    size_t selected = current;
    if (alternate) {
        selected = mostCommon([&](size_t i) {
            return currentKnown ? std::get<0>(readings[i]) == currentToned
                                : std::get<1>(readings[i]) == currentPlain;
        });
        if (selected == readings.size()) {
            return {};
        }
    }
    const auto &[selectedToned, selectedPlain, selectedTone] = readings[selected];
    const auto [selectedFrequency, selectedCustomary] = usageFor(selectedToned);
    if (selectedFrequency > 0 || selectedCustomary ||
        (!alternate && explicitTone)) {
        return selectedToned;
    }
    // Unknown frequencies are not evidence of rarity. When multiple tones
    // remain possible without a customary reading, retain the plain syllable.
    for (const auto &[toned, plain, tone] : readings) {
        if (plain != selectedPlain ||
            (alternate && currentKnown && toned == currentToned)) {
            continue;
        }
        if (toned != selectedToned) {
            return selectedPlain;
        }
    }
    return selectedToned;
}

bool PinyinEngine::isRareReading(const std::string &encoded,
                                 std::string_view word) const {
    if (encoded.size() != 2) {
        return false;
    }
    const auto it = rareReadings_.find(encoded);
    return it != rareReadings_.end() && utf8::length(word) == 1 &&
           it->second.find(word) != std::string::npos;
}

void PinyinEngine::updateUI(InputContext *inputContext, bool selectedSymbol) {
    auto *state = inputContext->propertyFor(&factory_);
    const auto selected = state->context_.selectedLength();
    auto &choices = state->selections_;
    while (!choices.empty() && choices.back().inputEnd > selected) {
        choices.pop_back();
    }
    if (selected && (choices.empty() || choices.back().inputEnd < selected)) {
        choices.push_back({selected, state->context_.selectedSentence().size(), selectedSymbol});
    }
    if (state->literalInput_.empty()) {
        if (state->context_.empty()) {
            state->nonTapPositions_.clear();
        }
        state->englishInput_ = false;
        state->englishGroupedCode_.reset();
        state->englishInputPrefix_.clear();
        state->englishGroups_.clear();
    }
    inputContext->inputPanel().reset();
    state->shuangpinCorrectionScope_.clear();
    auto &history = ime_->model()->history();
    const bool sensitive = inputContext->capabilityFlags().testAny(
        CapabilityFlag::PasswordOrSensitive);
    const auto learnedReading = [&](const std::string &encoded,
                                    std::string_view word) {
        return !sensitive && history.containsUnigramWithCode({word, encoded});
    };
    const auto englishFrequency = [&](std::string_view word) {
        return sensitive ? 0 : history.rawUnigramFrequency({word, ""});
    };
    const auto englishFrequencies = [&](const std::vector<std::string> &letters,
                                        const EnglishInputCase &casing) {
        EnglishPredictor::LearnedFrequencies frequencies;
        if (sensitive) {
            return frequencies;
        }
        // Follow the fixed prefix in the history trie. A grouped key may
        // branch, so use the predictor to filter any remaining alternatives.
        std::string prefix(1, '\0');
        for (auto group = letters.begin() + 1;
             group != letters.end() && group->size() == 1 && *group != "*";
             ++group) {
            prefix.push_back(casing.letter(group->front(), prefix.size()));
        }
        for (const char initial : letters.front()) {
            prefix.front() = casing.letter(initial, 0);
            // "wel" can match both "well" and "we'll". History stores the
            // committed text, so look up their shared prefix in this case.
            const auto fixed = std::string_view(prefix).substr(
                0, englishPredictor().historyPrefixLength(prefix));
            for (const auto &[word, frequency] :
                 history.rawUnigramFrequencies(fixed)) {
                std::string lower = word;
                casing.apply(lower);
                if (lower == word) {
                    std::ranges::transform(lower, lower.begin(),
                                           charutils::tolower);
                    frequencies.try_emplace(std::move(lower), frequency);
                }
            }
        }
        return frequencies;
    };
    const auto rankEnglishHints = [&](std::vector<std::pair<std::string, size_t>> &words,
                                      size_t maxFirstPageLength) {
        std::ranges::stable_sort(words, {}, [&](const auto &item) {
            return std::pair{item.second > maxFirstPageLength,
                             -englishFrequency(item.first)};
        });
    };
    auto remainingEnglishCompletions = *config_.englishLongWordCandidateLimit;
    const auto takeCompletionSlot = [](int &remaining) {
        if (remaining == 0) {
            return false;
        }
        --remaining;
        return true;
    };
    // Use const ref to avoid accidentally change anything.
    const auto &context = state->context_;
    if (!state->literalInput_.empty()) {
        state->pendingShuangpinSelection_.reset();
        if (state->englishInput_) {
            const auto &fullInput = state->literalInput_.userInput();
            const auto &englishPrefix = state->englishInputPrefix_;
            const auto input = std::string_view(fullInput).substr(
                std::min(englishPrefix.size(), fullInput.size()));
            const auto star =
                EnglishPredictor::wildcardPosition(state->englishGroups_);
            const bool wildcard = star < state->englishGroups_.size();
            auto candidates = std::make_unique<CommonCandidateList>();
            candidates->setPageSize(*config_.pageSize);
            candidates->setSelectionKey(selectionKeys_);
            const bool groupedEnglish = hasEnglishGroups(*state);
            std::unordered_set<std::string> seen;
            PinyinCandidatePresentation::FollowKeys followKeys;
            size_t fixedLiteralCount = 0;
            if (!wildcard) {
                size_t customCandidateCount = 0;
                const auto phrasePins = [&]() -> const std::vector<CustomPhrase> * {
                    if (const auto &code = state->englishGroupedCode_) {
                        return groupedPins_ ? groupedPins_->lookup(
                            pinKey(*code, state->groupedPinPrefix_)) : nullptr;
                    }
                    return candidatePins_ ? candidatePins_->lookup(
                        candidatePinKey(*state, input)) : nullptr;
                };
                const std::vector<CustomPhrase> *hidden = nullptr;
                bool checkedPins = false;
                foreachCustomPhrase(
                    customPhrase_, *state,
                    [&](const std::vector<CustomPhrase> &results) {
                        if (!checkedPins) {
                            hidden = phrasePins();
                            checkedPins = true;
                        }
                        for (const auto &result : results) {
                            if (result.order() <= 0 ||
                                hiddenCustomPhrase(hidden, result.value())) {
                                continue;
                            }
                            auto phrase = result.evaluate(
                                [this, inputContext](std::string_view key) {
                                    return evaluateCustomPhrase(inputContext, key);
                                });
                            if (result.autoFollow() && phrase == fullInput && !groupedEnglish) {
                                continue; // Leave the literal candidate in its original slot.
                            }
                            if (!phrase.empty() && seen.insert(phrase).second) {
                                if (result.autoFollow()) {
                                    followKeys.emplace(phrase, result.followKey());
                                } else {
                                    ++fixedLiteralCount;
                                }
                                candidates->append<LiteralCandidateWord>(
                                    this, inputContext, fullInput,
                                    std::move(phrase),
                                    LiteralCandidateWord::Kind::CustomPhrase);
                                if (++customCandidateCount >= 64) {
                                    return false;
                                }
                            }
                        }
                        return true;
                    });
                if (!groupedEnglish && seen.insert(fullInput).second) {
                    candidates->append<LiteralCandidateWord>(
                        this, inputContext, fullInput, fullInput);
                }
            }
            const auto prefixLength = input.size() - wildcard;
            const auto maxFirstPageLength =
                maxEnglishLengthOnFirstPage(prefixLength);
            bool hasDeferredCompletions = false;
            bool hasFirstPageCompletion = false;
            const auto appendEnglishCandidate = [&](std::string word,
                                                    size_t matchedLength) {
                const bool automaticCompletion =
                    !wildcard && matchedLength > prefixLength;
                const bool deferred = matchedLength > maxFirstPageLength;
                if (!wildcard && deferred) {
                    return;
                }
                word.insert(0, englishPrefix);
                if (seen.insert(word).second &&
                    (!automaticCompletion ||
                     takeCompletionSlot(remainingEnglishCompletions))) {
                    candidates->append<LiteralCandidateWord>(
                        this, inputContext, fullInput, std::move(word),
                        deferred ? LiteralCandidateWord::Kind::DeferredCompletion
                                 : LiteralCandidateWord::Kind::Literal);
                    hasDeferredCompletions |= deferred;
                    hasFirstPageCompletion |= !deferred;
                }
            };
            std::vector<std::pair<std::string, size_t>> englishWords;
            if (!state->englishGroups_.empty()) {
                const EnglishInputCase casing(input, star);
                for (auto &match : englishPredictor().match(
                         state->englishGroups_, 64, {}, maxFirstPageLength,
                         englishFrequencies(state->englishGroups_, casing),
                         !wildcard && remainingEnglishCompletions == 0)) {
                    casing.apply(match.word);
                    englishWords.emplace_back(std::move(match.word),
                                              match.matchedLength);
                }
            }
            if (!wildcard && !groupedEnglish && spell()) {
                const auto hints = spell()->call<ISpell::hintWithProvider>(
                    "en", SpellProvider::Custom, std::string(input),
                    std::max<size_t>(10, *config_.pageSize));
                for (const auto &hint : hints) {
                    if (isEnglishCandidate(hint)) {
                        const auto omitted =
                            input.find('\'') == std::string_view::npos
                                ? std::ranges::count(hint, '\'')
                                : 0;
                        englishWords.emplace_back(
                            hint, hint.size() - omitted);
                    }
                }
                rankEnglishHints(englishWords, maxFirstPageLength);
            }
            for (auto &item : englishWords) {
                appendEnglishCandidate(std::move(item.first), item.second);
            }
            if (wildcard && !hasFirstPageCompletion) {
                candidates->append<LiteralCandidateWord>(
                    this, inputContext, fullInput,
                    literalPreedit(*state, nullptr).first);
            }
            if (!candidates->empty()) {
                candidates->setGlobalCursorIndex(0);
            }
            auto &inputPanel = inputContext->inputPanel();
            if (hasDeferredCompletions || !followKeys.empty()) {
                std::shared_ptr<CommonCandidateList> original(
                    std::move(candidates));
                inputPanel.setCandidateList(
                    std::make_unique<PinyinCandidatePresentation>(
                        std::move(original), selectionKeys_, *config_.pageSize,
                        state->candidateViewportPageSize_, false,
                        FirstPageCandidateQuotas{}, false, false,
                        std::move(followKeys), fixedLiteralCount));
            } else {
                inputPanel.setCandidateList(std::move(candidates));
            }
        }
        updatePreedit(inputContext);
        inputContext->updatePreedit();
        inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
        return;
    }
    if (context.selected()) {
        auto sentence = context.sentence();
        auto choice =
            std::exchange(state->pendingShuangpinSelection_, std::nullopt);
        auto previousEnglish =
            std::exchange(state->lastEnglishCommit_, std::string{});
        if (shouldLearn(inputContext)) {
            if (choice && context.userInput() == choice->input &&
                sentence == choice->prefix + choice->word &&
                context.useShuangpin() && context.shuangpinProfile() &&
                choice->scope == shuangpinSelectionScope(
                                     *context.shuangpinProfile(),
                                     std::string_view(choice->input)
                                         .substr(choice->selectedLength))) {
                if (choice->correction)
                    shuangpinPlacements_.erase(choice->scope);
                learnShuangpinSelection(shuangpinHistory_, choice->scope,
                                        choice->word);
            }
            if (!previousEnglish.empty() && !sentence.empty() &&
                utf8::getChar(sentence) >= 0x80) {
                state->context_.setContextWordsWithPinyin(
                    {{previousEnglish, ""}});
            }
            state->context_.learn();
            // If we already add the full sentence for cross-language
            // prediction, it also records the English selections.
            auto selectedWords = context.selectedWordsWithPinyin();
            if (selectedWords.size() == 1) {
                const auto &[word, encoded] = selectedWords.front();
                if (isRareReading(encoded, word)) {
                    shuangpinHistory_.addWithCode(
                        {{word, readingSelectionCode(encoded)}});
                }
            }
            if (!previousEnglish.empty() && !sentence.empty() &&
                utf8::getChar(sentence) >= 0x80 &&
                !history.containsBigram(previousEnglish, sentence) &&
                !selectedWords.empty() &&
                std::ranges::none_of(selectedWords, [](const auto &word) {
                    return word.first.empty();
                })) {
                selectedWords.insert(selectedWords.begin(),
                                     {previousEnglish, ""});
                history.addWithCode(selectedWords);
            } else {
                for (const auto &[word, code] : selectedWords) {
                    if (code.empty() && isEnglishWord(word)) {
                        history.addWithCode({{word, ""}});
                    }
                }
            }
        }
        commitCandidate(inputContext, sentence);
        choices.clear();
        inputContext->updatePreedit();
        inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
        initPredict(inputContext);
        state->context_.clear();
        state->nonTapPositions_.clear();
        return;
    }
    // Only a direct, complete candidate selection may survive to the commit
    // branch.
    state->pendingShuangpinSelection_.reset();

    do {
        if (context.userInput().empty()) {
            break;
        }
        // Update Preedit.
        updatePreedit(inputContext);
        auto &inputPanel = inputContext->inputPanel();
        // Update candidate
        const auto &pinyinCandidates = context.candidatesToCursor();
        const bool exactComposition =
            context.cursor() == context.size() &&
            context.selectedLength() == 0 &&
            !context.hasSelectedSyllable(0, context.size());
        const auto compactCode =
            state->groupedInput_ && exactComposition
                ? exactGroupedCode(context.userInput(), state->groupedKeys_)
                : std::nullopt;
        std::vector<std::string> codeCandidates;
        std::unordered_set<std::string> codeCandidateSet;
#if defined(__ANDROID__) && defined(FCITX_HAS_LUA)
        // This is an Android loader extension. Upstream imeapi does not have
        // the entry point and would log an error if we called it there.
        // Keep the exact whole buffer: neither decoded text, the cursor view,
        // nor a compact layout's projected keys identify a shortcut.
        const std::string *exactCode = nullptr;
        if (state->compactLayout_ && compactCode &&
            state->literalInput_.empty() && !state->englishInput_ &&
            exactComposition && !context.userInput().empty()) {
            exactCode = &*compactCode;
        } else if (!state->groupedInput_ && !state->compactLayout_ &&
                   state->literalInput_.empty() && !state->englishInput_ &&
                   exactComposition) {
            exactCode = &context.userInput();
        }
        if (exactCode && imeapi()) {
            for (auto &word : luaCandidateTrigger(inputContext, *exactCode,
                                                  "androidCodeTrigger")) {
                if (codeCandidateSet.insert(word).second) {
                    codeCandidates.push_back(std::move(word));
                }
            }
        }
#endif
        auto corrections =
            !state->compactLayout_ && !state->groupedInput_
                ? shuangpinCorrections(context, &shuangpinHistory_)
                : std::vector<ShuangpinCorrection>{};
        auto correction = corrections.empty()
                              ? std::optional<ShuangpinCorrection>{}
                              : std::make_optional(corrections.front());
        if (correction) {
            state->shuangpinCorrectionScope_ =
                shuangpinSelectionScope(*context.shuangpinProfile(),
                                        std::string_view(context.userInput())
                                            .substr(context.selectedLength()));
        }
        // Precompute some values.
        const auto selectedLength = context.selectedLength();
        const auto selectedSentence = context.selectedSentence();

        const bool fullResult = (context.cursor() == context.size() ||
                                 context.cursor() == context.selectedLength());

        const auto pyLength = context.cursor() > selectedLength
                                  ? context.cursor() - selectedLength
                                  : std::string::npos;
        const auto pyBeforeCursor =
            context.userInput().substr(selectedLength, pyLength);

        // The front page is what a user sees without paging or expanding.
        constexpr size_t minFrontSize = 5;
        const auto frontSize = std::max<size_t>(minFrontSize, *config_.pageSize);
        const bool remainingPair = isTwoKeyShuangpin(context, pyBeforeCursor);
        const bool twoKey = !selectedLength && remainingPair;
        const bool hasUpper =
            std::ranges::any_of(pyBeforeCursor, charutils::isupper);
        // Complete Shuangpin pairs can suppress spelling suggestions even
        // when the entire 26-key input is a dictionary word (or-an-ge).
        const bool exactEnglish =
            !state->groupedInput_ && *config_.spellEnabled &&
            (isCommonShortEnglishWord(pyBeforeCursor) ||
             (context.useShuangpin() && !state->compactLayout_ &&
              exactComposition && pyBeforeCursor.size() >= 2 &&
              std::ranges::all_of(pyBeforeCursor, charutils::islower) &&
              englishPredictor().contains(pyBeforeCursor)));
        const auto effectiveEnglishLength = [&](std::string_view word) {
            if (pyBeforeCursor.find('\'') != std::string_view::npos) {
                return word.size();
            }
            return word.size() - std::ranges::count(word, '\'');
        };
        // A dictionary-restored apostrophe consumes no key. Grouped matches
        // already checked every key, while Spell also returns corrections.
        const auto exactContraction = [&](std::string_view word) {
            if (word.size() <= pyBeforeCursor.size() ||
                word.find('\'') == std::string_view::npos) {
                return false;
            }
            if (state->groupedInput_) {
                return effectiveEnglishLength(word) == pyBeforeCursor.size();
            }
            return std::ranges::equal(
                word | std::views::filter([](char c) { return c != '\''; }),
                pyBeforeCursor);
        };
        const auto isCommonEnglish = [&](std::string_view word,
                                         bool automaticCompletion = false) {
            return hasUpper || isCommonShortEnglishWord(word) ||
                   exactContraction(word) ||
                   (!twoKey &&
                    englishPredictor().isCommon(word, automaticCompletion));
        };
        std::vector<EnglishPrediction> groupedSpellCandidates;
        if (state->groupedInput_ && *config_.spellEnabled &&
            pyBeforeCursor.size() >= 2 &&
            context.nextSyllableOffset() == selectedLength &&
            !context.hasSelectedSyllable(selectedLength, context.size())) {
            const auto letters =
                groupedEnglishLetters(pyBeforeCursor, state->groupedKeys_);
            if (!letters.empty()) {
                // Several common words can share the same groups. Keep the
                // alternatives available after the first page.
                constexpr size_t maxGroupedSpellCandidates = 64;
                groupedSpellCandidates = englishPredictor().match(
                    letters, maxGroupedSpellCandidates,
                    [&](const EnglishPrediction &match) {
                        // The matching trie entry already carries its cost.
                        return hasUpper ||
                               isCommonShortEnglishWord(match.word) ||
                               exactContraction(match.word) ||
                               (!twoKey && match.isCommon());
                    },
                    maxEnglishLengthOnFirstPage(letters.size()),
                    englishFrequencies(letters, {}),
                    letters.size() == 2);
            }
        }
        std::vector<EnglishPrediction> learnedSpellCandidates;
        if (!state->groupedInput_ && *config_.spellEnabled && !sensitive &&
            exactComposition && pyBeforeCursor.size() >= 3 &&
            remainingEnglishCompletions > 0 &&
            std::ranges::all_of(pyBeforeCursor, charutils::islower)) {
            std::vector<std::string> letters;
            letters.reserve(pyBeforeCursor.size());
            for (char c : pyBeforeCursor) {
                letters.emplace_back(1, c);
            }
            // Dictionary-driven point lookups avoid materializing a wide
            // history prefix (including contraction aliases). Separate exact
            // words from completions so only longer words consume the quota.
            learnedSpellCandidates = englishPredictor().match(
                letters, remainingEnglishCompletions,
                [&](const EnglishPrediction &match) {
                    return match.isCommon() &&
                           match.matchedLength <=
                               maxEnglishLengthOnFirstPage(letters.size());
                },
                letters.size(), {}, false, englishFrequency);
        }
        auto candidateList = std::make_unique<CommonCandidateList>();
        candidateList->setPageSize(*config_.pageSize);
        candidateList->setCursorPositionAfterPaging(
            CursorPositionAfterPaging::ResetToFirst);
        for (const auto &word : codeCandidates) {
            candidateList->append<LuaCandidateWord>(
                this, context.size(), word, context.userInput(),
                state->compactLayout_ && state->groupedInput_);
        }

        std::unordered_map<std::string,
                           std::unique_ptr<PinyinAbstractCandidateWord>>
            customCandidateMap;
        PinyinCandidatePresentation::FollowKeys followKeys;
        std::vector<std::pair<std::string, const CustomPhrase *>> following;
        /// Create custom phrase candidate {{{
        const auto &store = state->groupedInput_ ? groupedPins_ : candidatePins_;
        const auto *pins = store ? store->lookup(candidatePinKey(*state, pyBeforeCursor))
                                 : nullptr;
        // Replacing spelling candidates can shrink the map between phrases.
        size_t phraseSequence = 0;
        const auto addPhrase = [&](const std::string &text, int order,
                                   std::string record) {
            if (text.empty() || customCandidateMap.contains(text)) {
                return;
            }
            customCandidateMap.emplace(
                text, std::make_unique<CustomPhraseCandidateWord>(
                          this, pyBeforeCursor.size(),
                          CandidateOrder{order - 1, phraseSequence++},
                          text, std::move(record)));
        };
        foreachCustomPhrase(customPhrase_, *state, [&](const auto &phrases) {
            // '@' refers to a live, enabled source entry. Negative records
            // hide only this raw value, before any dynamic evaluation.
            for (const auto &result : phrases) {
                if (result.order() <= 0 ||
                    hiddenCustomPhrase(pins, result.value())) {
                    continue;
                }
                const auto phrase = result.evaluate(
                    [this, inputContext](std::string_view key) {
                        return evaluateCustomPhrase(inputContext, key);
                    });
                if (result.autoFollow() && !phrase.empty()) {
                    following.emplace_back(phrase, &result);
                } else {
                    addPhrase(phrase, result.order(), "@" + result.value());
                }
            }
            return true;
        });
        if (pinyinCandidates.empty() && !correction &&
            groupedSpellCandidates.empty() && learnedSpellCandidates.empty() &&
            !exactEnglish &&
            codeCandidates.empty() && customCandidateMap.empty() && following.empty()) {
            break;
        }
        // Keep the raw source above when a later import matches a literal.
        // A leading ':' records a literal. Other compact pins need a live
        // reading below. Never override a confirmed compact syllable.
        if (pins && (!state->groupedInput_ ||
                     !context.hasSelectedSyllable(selectedLength, context.size()))) {
            for (const auto &pin : *pins) {
                if (pin.order() > 0 && pin.value().starts_with(':')) {
                    addPhrase(pin.value().substr(1), pin.order(), pin.value());
                }
            }
        }
        /// }}}

        /// Create cloud candidate. {{{
        if (!pinyinCandidates.empty() && *config_.cloudPinyinEnabled &&
            cloudpinyin() &&
            !inputContext->capabilityFlags().testAny(
                CapabilityFlag::PasswordOrSensitive) &&
            fullResult) {
            using namespace std::placeholders;
            auto fullPinyin = context.useShuangpin()
                                  ? context.candidateFullPinyin(0)
                                  : context.userInput().substr(selectedLength);
            auto cand = std::make_unique<CustomCloudPinyinCandidateWord>(
                this, fullPinyin, selectedSentence, inputContext,
                [this, fullPinyin](InputContext *ic,
                                   const std::string &selected,
                                   const std::string &word) {
                    cloudPinyinSelected(ic, selected, word, fullPinyin);
                },
                CandidateOrder{*config_.cloudPinyinIndex - 1,
                               customCandidateMap.size()});
            if (!cand->filled() ||
                (!cand->word().empty() &&
                 !customCandidateMap.contains(cand->word()) &&
                 !context.candidatesToCursorSet().contains(cand->word()))) {
                customCandidateMap.emplace(cand->word(), std::move(cand));
            }
        }
        /// }}}

        /// Create spell candidate {{{
        // Keep the leading Chinese choice, but leave room beside it for an
        // exact short spelling and its emoji even after repeated learning.
        const auto exactShortEnglishWithSymbol = [&](std::string_view word) {
            if (!context.useShuangpin() || !*config_.symbolsEnabled ||
                *config_.firstPageSymbolQuota <= 0 ||
                *config_.firstPageMixedEnglishQuota == 0 ||
                word.size() != pyBeforeCursor.size() ||
                (!state->groupedInput_ && word != pyBeforeCursor) ||
                !isCommonShortEnglishWord(word)) {
                return false;
            }
            const auto *symbols = symbols_.lookup(word);
            return symbols && !symbols->empty();
        };
        const auto firstSpellPosition = [&] {
            size_t position = 1;
            if (sensitive || !context.useShuangpin()) {
                return position;
            }
            // Let learned Chinese choices that already rank near the top
            // take precedence over the ordinary English suggestion.
            const auto isLearned = [&](const libime::LatticeNode *node) {
                const auto &code =
                    node->as<libime::PinyinLatticeNode>().encodedPinyin();
                return !code.empty() &&
                       history.rawUnigramFrequency({node->word(), code}) > 0;
            };
            const auto count = std::min(frontSize, pinyinCandidates.size());
            for (size_t index = position; index < count; ++index) {
                const auto &sentence = pinyinCandidates[index].sentence();
                if (!sentence.empty() &&
                    sentence.back()->to()->index() == pyBeforeCursor.size() &&
                    std::ranges::all_of(sentence, isLearned)) {
                    position = index + 1;
                }
            }
            return position;
        };
        std::optional<size_t> spellPosition;
        const auto addSpellCandidate = [&](const std::string &word,
                                           size_t matchedLength) {
            if (matchedLength >
                    maxEnglishLengthOnFirstPage(pyBeforeCursor.size()) ||
                customCandidateMap.contains(word)) {
                return;
            }
            const bool preferSymbol =
                !spellPosition && exactShortEnglishWithSymbol(word);
            if (!spellPosition) {
                spellPosition = preferSymbol ? 1 : firstSpellPosition();
            }
            auto spell = std::make_unique<SpellCandidateWord>(
                this, word, pyBeforeCursor.size(),
                CandidateOrder{(*spellPosition)++, customCandidateMap.size()},
                matchedLength);
            spell->setPreferSymbol(preferSymbol);
            customCandidateMap.emplace(word, std::move(spell));
        };
        for (const auto &match : groupedSpellCandidates) {
            addSpellCandidate(match.word, match.matchedLength);
        }
        if (!state->groupedInput_ && *config_.spellEnabled) {
            const auto [parsedPy, parsedPyCursor] =
                context.preeditWithCursor(libime::PinyinPreeditMode::RawText);
            const auto [parsedUpper, engNess] =
                englishNess(parsedPy, context.useShuangpin());
            std::vector<std::pair<std::string, size_t>> spellHints;
            if (exactEnglish) {
                spellHints.emplace_back(pyBeforeCursor, pyBeforeCursor.size());
            }
            for (auto &match : learnedSpellCandidates) {
                spellHints.emplace_back(std::move(match.word),
                                        match.matchedLength);
            }
            if (engNess && spell() && parsedPyCursor >= selectedSentence.size() &&
                selectedLength <= context.cursor()) {
                auto results = spell()->call<ISpell::hintWithProvider>(
                    "en", SpellProvider::Custom, pyBeforeCursor, engNess);

                // Spell preserves dictionary casing (e.g. YWCA). Lowercase
                // pinyin input uses lowercase candidates and history keys.
                if (!parsedUpper) {
                    for (auto &word : results) {
                        for (auto &letter : word) {
                            letter = charutils::tolower(letter);
                        }
                    }
                }

                // Our hint doesn't work well with mixed case, so, always put a
                // word as is.
                if (parsedUpper && !pyBeforeCursor.empty()) {
                    if (std::find(results.begin(), results.end(),
                                  pyBeforeCursor) == results.end()) {
                        if (!charutils::isupper(pyBeforeCursor[0])) {
                            results.insert(results.begin(), pyBeforeCursor);
                        } else {
                            results.push_back(pyBeforeCursor);
                        }
                    }
                }

                for (auto &result : results) {
                    const auto omitted =
                        pyBeforeCursor.find('\'') == std::string_view::npos
                            ? std::ranges::count(result, '\'')
                            : 0;
                    const auto matchedLength = result.size() - omitted;
                    spellHints.emplace_back(std::move(result), matchedLength);
                }
            }
            rankEnglishHints(
                spellHints, maxEnglishLengthOnFirstPage(pyBeforeCursor.size()));
            if (spellHints.size() > 1 && !isCommonShortEnglishWord(pyBeforeCursor)) {
                // Prefer an exact contraction over a raw rare spelling or a
                // shorter correction, but keep common homographs like well.
                const auto match = std::ranges::find_if(spellHints, [&](const auto &hint) {
                    return exactContraction(hint.first);
                });
                if (match != spellHints.end()) {
                    std::rotate(spellHints.begin(), match, std::next(match));
                }
            }
            if (parsedUpper) {
                spellPosition = 0;
            }
            for (const auto &item : spellHints) {
                addSpellCandidate(item.first, item.second);
            }
        }
        /// }}}

        // Resolve automatic phrases only after the actual spelling candidates
        // exist. They never reserve a numeric slot or consume a completion.
        for (const auto &[text, result] : following) {
            auto existing = customCandidateMap.find(text);
            if (existing != customCandidateMap.end()) {
                if (text == result->followKey() ||
                    !dynamic_cast<SpellCandidateWord *>(existing->second.get())) {
                    continue;
                }
                customCandidateMap.erase(existing);
            }
            addPhrase(text, std::numeric_limits<int>::max(), "@" + result->value());
            followKeys.emplace(text, result->followKey());
        }

        /// Create stroke candidate {{{
        const auto &strokeCode =
            compactCode ? *compactCode : context.userInput();
        if ((!state->groupedInput_ || compactCode) &&
            *config_.strokeCandidateEnabled && pinyinhelper() &&
            context.selectedLength() == 0 && fullResult &&
            isStroke(strokeCode)) {
            int limit = (strokeCode.size() + 4) / 5;
            limit = std::min(limit, 3);
            auto results = pinyinhelper()->call<IPinyinHelper::lookupStroke>(
                strokeCode, limit);

            int strokeCandsPos =
                *config_.pageSize - static_cast<int>(results.size());
            if (strokeCandsPos < 0) {
                strokeCandsPos = *config_.pageSize - 1;
            }
            for (auto &result : results) {
                // A stroke match must not move an existing compact character
                // ahead of its normal decoder slot or change its reading.
                if (state->groupedInput_ &&
                    context.candidatesToCursorSet().contains(result.first)) {
                    continue;
                }
                customCandidateMap.try_emplace(
                    result.first,
                    std::make_unique<StrokeCandidateWord>(
                        this, result.first, context.userInput().size(),
                        CandidateOrder{strokeCandsPos++,
                                       customCandidateMap.size()}));
            }
        }
        /// }}}

        const auto candidateCompare = [](const auto &lhs, const auto &rhs) {
            return lhs->sortOrder() < rhs->sortOrder();
        };

        // Save the middle point for inplace_merge.
        std::vector<std::unique_ptr<PinyinAbstractCandidateWord>> candidates;
        candidates.reserve(customCandidateMap.size() + pinyinCandidates.size());
        // Reserve the space for custom candidate and start to lay them out.
        candidates.resize(customCandidateMap.size());
        // Explicit custom phrases keep their original selection and pinning
        // semantics rather than being replaced by a recovery hypothesis.
        std::erase_if(corrections, [&](const auto &item) {
            const auto it = customCandidateMap.find(item.word);
            return it != customCandidateMap.end() &&
                   it->second->selectLength() == item.inputLength;
        });
        correction = corrections.empty()
                         ? std::optional<ShuangpinCorrection>{}
                         : std::make_optional(corrections.front());

        const bool preferPairs =
            context.useShuangpin() && !state->compactLayout_ &&
            !state->groupedInput_ && context.cursor() == context.size() &&
            pyBeforeCursor.size() >= 4 && !correction;
        const auto ordinaryBegin = candidates.size();
        size_t preferredEnd = ordinaryBegin;
        std::optional<int> recentReading;
        bool hasDeferredReading = false;
        std::optional<float> decodedCorrectionScore;
        std::unordered_map<uint64_t, size_t> groupedCharacterSlots;
        if (state->groupedInput_) {
            groupedCharacterSlots.reserve(pinyinCandidates.size());
        }
        PhraseReadingCache phraseReadingCache{
            pinyinhelper(), fallbackLookup_, {}, {}};
        for (size_t idx = 0; idx < pinyinCandidates.size(); ++idx) {
            const auto &candidate = pinyinCandidates[idx];
            auto candidateString = candidate.toString();
            const auto candidateLength =
                candidate.sentence().empty()
                    ? 0
                    : candidate.sentence().back()->to()->index();
            const auto encodedPinyin = getEncodedPinyin(candidate);
            const bool inCorrectionGroup =
                std::ranges::any_of(corrections, [&](const auto &item) {
                    return item.word == candidateString &&
                           item.inputLength == candidateLength &&
                           std::ranges::equal(item.encodedPinyin,
                                              encodedPinyin);
                });
            if (inCorrectionGroup) {
                if (correction && correction->word == candidateString &&
                    correction->inputLength == candidateLength &&
                    std::ranges::equal(correction->encodedPinyin,
                                       encodedPinyin) &&
                    (!decodedCorrectionScore ||
                     candidate.score() > *decodedCorrectionScore)) {
                    decodedCorrectionScore = candidate.score();
                }
                continue;
            }
            // Keep all decoder-matched readings alongside the ranked recovery
            // group; inCorrectionGroup already removes its exact duplicates.
            if (state->groupedInput_ &&
                !customCandidateMap.contains(candidateString) &&
                isRareShuangpinAbbreviation(candidate, *ime_->model())) {
                continue;
            }
            auto iter = customCandidateMap.find(candidateString);
            CandidateOrder order{candidates.size() - customCandidateMap.size(),
                                 customCandidateMap.size()};
            if (iter != customCandidateMap.end()) {
                if (iter->second->selectLength() != candidateLength ||
                    iter->second->isPinyinCandidate()) {
                    // The first matching reading owns the pinned slot; other
                    // readings and selection ranges remain separate choices.
                    iter = customCandidateMap.end();
                } else {
                    order = iter->second->sortOrder();
                }
            }
            const bool pinned = iter != customCandidateMap.end();
            if (!pinned && candidate.sentence().size() > 1 &&
                conflictsWithPhraseReading(context, candidate, candidateString,
                                           phraseReadingCache)) {
                continue;
            }
            // Different lengths leave different input to select next. Only
            // for a final pair prefer the complete syllable in the first slot.
            size_t slot = candidates.size();
            if (state->groupedInput_ && !pinned &&
                utf8::length(candidateString) == 1) {
                const uint64_t length = remainingPair ? 0 : candidateLength;
                const auto key = (length << 32) | utf8::getChar(candidateString);
                const auto [pos, inserted] =
                    groupedCharacterSlots.try_emplace(key, slot);
                if (!inserted) {
                    slot = pos->second;
                    if (candidateLength <= candidates[slot]->selectLength()) {
                        continue;
                    }
                    order = candidates[slot]->sortOrder();
                }
            }
            const bool rareReading =
                !pinned && isRareReading(encodedPinyin, candidateString);
            const bool deferReading =
                rareReading && !learnedReading(encodedPinyin, candidateString);
            auto pinyinCandidate = std::make_unique<PinyinCandidateWord>(
                this, inputContext, Text(std::move(candidateString)),
                candidateLength, idx, order);
            pinyinCandidate->setPinyinInComment();
            if (deferReading) {
                pinyinCandidate->deferFromFirstPage();
                hasDeferredReading = true;
            } else if (!pinned) {
                // Only the complete syllable can recall a recent choice.
                // Do not promote prefixes of phrases or typo corrections.
                if (rareReading && !recentReading && selectedLength == 0 &&
                    context.cursor() == context.size() &&
                    candidateLength == context.size()) {
                    const bool exact = context.useShuangpin()
                        ? twoKey && !candidate.sentence().front()
                                         ->as<libime::PinyinLatticeNode>()
                                         .isCorrection()
                        : libime::PinyinEncoder::decodeFullPinyin(encodedPinyin) ==
                              pyBeforeCursor;
                    if (exact && shuangpinHistory_.recentWordForCode(
                                     readingSelectionCode(encodedPinyin)) ==
                                     pinyinCandidate->text().toString()) {
                        recentReading = pinyinCandidate->candidateIndex();
                    }
                }
                if (!state->compactLayout_ && !state->groupedInput_) {
                    pinyinCandidate->setAbbreviationHint(
                        context.isShuangpinAbbreviation(candidate),
                        context.isBestShuangpinAbbreviation(candidate));
                }
                if (context.useShuangpin() &&
                    isRareShuangpinCompletion(candidate, *ime_->model())) {
                    pinyinCandidate->setRareCompletion(true);
                    if (!pinyinCandidate->isBestAbbreviation()) {
                        pinyinCandidate->deferFromFirstPage();
                    }
                }
            }
            if (iter != customCandidateMap.end()) {
                if (dynamic_cast<CustomPhraseCandidateWord *>(
                        iter->second.get())) {
                    pinyinCandidate->setCustomPhrase(iter->second->pinRecord());
                }
                iter->second = std::move(pinyinCandidate);
            } else if (slot < candidates.size()) {
                candidates[slot] = std::move(pinyinCandidate);
            } else if (preferPairs &&
                       preferredEnd - ordinaryBegin < frontSize &&
                       matchesCompletePairs(candidate, pyBeforeCursor)) {
                // Move only enough complete matches for the front page, in
                // decoder order. Each word keeps its original selection index.
                candidates.insert(
                    std::ranges::next(candidates.begin(), preferredEnd),
                    std::move(pinyinCandidate));
                ++preferredEnd;
            } else {
                candidates.push_back(std::move(pinyinCandidate));
            }
        }
        // The viewport already skips deferred candidates. Keep the raw
        // default usable as well, without reordering unrelated completions.
        const auto first = std::ranges::next(candidates.begin(), ordinaryBegin);
        bool reordered = false;
        if (first != candidates.end() && (*first)->isDeferredFallback() &&
            !static_cast<const PinyinCandidateWord &>(**first).isRareCompletion()) {
            const auto next = std::find_if_not(
                first, candidates.end(), [](const auto &word) {
                    return word->isDeferredFallback();
                });
            if (next != candidates.end()) {
                std::rotate(first, next, next + 1);
                reordered = true;
            }
        }
        if (recentReading) {
            // Keep the natural first choice. A very low dictionary score
            // must not bury the latest selection for this reading.
            const auto recent = std::find_if(
                first, candidates.end(), [&](const auto &word) {
                    return static_cast<const PinyinCandidateWord &>(*word)
                               .candidateIndex() == *recentReading;
                });
            if (recent != candidates.end() && recent - first > 1) {
                std::rotate(first + 1, recent, recent + 1);
                reordered = true;
            }
        }
        if (hasDeferredReading && context.cursor() == context.size() &&
            (twoKey || !context.useShuangpin())) {
            reordered |= rankRareReadings(
                std::span(candidates).subspan(ordinaryBegin), pinyinCandidates,
                pyBeforeCursor.size(), frontSize);
        }
        if (preferredEnd != ordinaryBegin || reordered) {
            // Custom phrases are merged by display position below.
            for (size_t i = ordinaryBegin; i < candidates.size(); ++i) {
                candidates[i]->setSortOrder({i - ordinaryBegin, ordinaryBegin});
            }
        }
        if (decodedCorrectionScore) {
            // Reuse the represented decoder path, including its dictionary,
            // fuzzy and EOS costs, before removing its duplicate display item.
            correction->score = *decodedCorrectionScore;
        }
        // Put the custom candidate in the first half.
        size_t middle = 0;
        for (auto &[_, candidate] : customCandidateMap) {
            candidates[middle++] = std::move(candidate);
        }
        // Sort the custom candidate half.
        std::sort(candidates.begin(),
                  std::ranges::next(candidates.begin(), middle),
                  candidateCompare);

        // Normalize the order
        // E.g. we have sort order 1, 1, 3, 6.
        // Since we would try to fit custom candidate as close as possible to
        // the position, In the final result would be like (x is pinyin
        // candidate)
        //
        // {x0, 1, 1, 3, x1, x2, 6, x3, x4, x5, ...}
        //
        // To achieve this, we'd re-number the order to be like
        //
        // {x0, 1, 1, 1, x1, x2, 3, x3, x4, x5, ...}
        //
        // the new number is number of "x" before it.
        std::optional<size_t> currentSegement = std::nullopt;
        for (size_t i = 0; i < middle; ++i) {
            const CandidateOrder current = candidates[i]->sortOrder();
            if (!currentSegement || current.first > *currentSegement + i) {
                currentSegement = current.first - i;
            }
            candidates[i]->setSortOrder({*currentSegement, i});
        }

        std::ranges::inplace_merge(
            candidates, std::ranges::next(candidates.begin(), middle),
            candidateCompare);

        // The cursor-specific view can add a decoded result from the lattice.
        // Check the Chinese limit here as well, before producing any pages.
        auto remainingChineseCompletions = *config_.longWordCandidateLimit;
        std::erase_if(candidates, [&](const auto &candidate) {
            if (const auto *spell =
                    dynamic_cast<const SpellCandidateWord *>(candidate.get())) {
                return spell->matchedLength() > candidate->selectLength() &&
                       !takeCompletionSlot(remainingEnglishCompletions);
            }
            if (!candidate->isPinyinCandidate() || candidate->isCustomPhrase()) {
                return false;
            }
            const auto index = static_cast<const PinyinCandidateWord &>(*candidate)
                                   .candidateIndex();
            const auto &sentence = pinyinCandidates[index].sentence();
            const bool completion = std::ranges::any_of(
                sentence, [](const auto *node) {
                    return node->template as<libime::PinyinLatticeNode>()
                        .isPartialLongWordCompletion();
                });
            return completion && !takeCompletionSlot(remainingChineseCompletions);
        });

        // Work on the filtered, deduplicated list. A pin must not manufacture
        // a missing reading, change the consumed input, or duplicate a single.
        std::unordered_set<std::string> pinnedLiterals;
        if (pins) {
            auto next = candidates.begin();
            for (const auto &pin : *pins) {
                if (pin.order() <= 0)
                    continue;
                const std::string_view record = pin.value();
                const auto separator = record.find(':');
                const bool reference = record.starts_with('@');
                if (!reference && separator == std::string_view::npos)
                    continue;
                const auto found =
                    std::find_if(next, candidates.end(), [&](const auto &item) {
                        if (item->selectLength() != pyBeforeCursor.size())
                            return false;
                        if (reference)
                            return item->pinRecord() == record;
                        if (separator == 0)
                            return item->isCustomPhrase() &&
                                   item->text().toString() == record.substr(1);
                        auto *py =
                            dynamic_cast<PinyinCandidateWord *>(item.get());
                        return py && item->text().toString() == record.substr(separator + 1) &&
                               context.candidateFullPinyin(
                                   pinyinCandidates[py->candidateIndex()]) ==
                                   record.substr(0, separator);
                    });
                if (found == candidates.end())
                    continue;
                if (auto *py =
                        dynamic_cast<PinyinCandidateWord *>(found->get())) {
                    // Preserve the raw source when an independent pin and an
                    // imported phrase now refer to the same decoder word.
                    if (!py->isCustomPhrase()) {
                        py->setCustomPhrase(record);
                    }
                    py->deferFromFirstPage(false);
                } else {
                    pinnedLiterals.insert((*found)->text().toString());
                }
                if (!followKeys.empty()) {
                    followKeys.erase((*found)->text().toString());
                }
                (*found)->setSortOrder(
                    {static_cast<size_t>(next - candidates.begin()), 0});
                std::rotate(next, found, std::next(found));
                ++next;
            }
        }

        // Candidates that are generated from another candidate.
        struct CandidateExtras {
            std::vector<std::string> lua;
            const std::vector<std::string> *symbols = nullptr;
        };
        const auto extrasFor = [&](const PinyinAbstractCandidateWord &candidate,
                                   const std::string &candidateString) {
            CandidateExtras extras;
#ifdef FCITX_HAS_LUA
            // Only trigger lua for top N candidates to avoid too much overhead.
            if (candidate.order() <
                    std::max<size_t>(*config_.nbest, *config_.pageSize) &&
                imeapi()) {
                extras.lua = luaCandidateTrigger(inputContext, candidateString);
                std::erase_if(extras.lua, [&](const auto &word) {
                    return codeCandidateSet.contains(word);
                });
            }
#else
            FCITX_UNUSED(candidate);
#endif
            if (*config_.symbolsEnabled) {
                extras.symbols = symbols_.lookup(candidateString);
            }
            return extras;
        };

        const auto appendCandidate =
            [&](std::unique_ptr<PinyinAbstractCandidateWord> candidatePtr,
                CandidateExtras extras, bool foldSymbols) {
                // Candidate pointer shall still valid here.
                auto *candidate = candidatePtr.get();
                if (!codeCandidateSet.empty() &&
                    codeCandidateSet.contains(candidate->text().toString())) {
                    return;
                }
                candidateList->append(std::move(candidatePtr));
                for (auto &extraCandidate : extras.lua) {
                    candidateList->append<LuaCandidateWord>(
                        this, candidate->selectLength(),
                        std::move(extraCandidate));
                }

                if (!extras.symbols || extras.symbols->empty()) {
                    return;
                }
                std::vector<std::string> filtered;
                const auto pinnedSymbol = [&](const auto &symbol) {
                    return pinnedLiterals.contains(symbol);
                };
                if (!pinnedLiterals.empty() &&
                    std::ranges::any_of(*extras.symbols, pinnedSymbol)) {
                    filtered = *extras.symbols;
                    std::erase_if(filtered, pinnedSymbol);
                    if (filtered.empty())
                        return;
                    extras.symbols = &filtered;
                }
                const auto &symbols = *extras.symbols;
                std::string encodedPinyin;
                int pinyinCandidateIndex = -1;
                if (candidate->isPinyinCandidate()) {
                    auto *pinyinCandidate =
                        static_cast<PinyinCandidateWord *>(candidate);
                    pinyinCandidateIndex = pinyinCandidate->candidateIndex();
                    encodedPinyin = getEncodedPinyin(
                        pinyinCandidates[pinyinCandidateIndex]);
                }
                const bool isFull =
                    candidate->selectLength() == pyBeforeCursor.size();
                const auto listed = foldSymbols ? 1 : symbols.size();
                for (size_t i = 0; i < listed; i++) {
                    auto symbolCandidate =
                        std::make_unique<SymbolCandidateWord>(
                            this, symbols[i], encodedPinyin,
                            candidate->selectLength(), isFull,
                            pinyinCandidateIndex, candidate);
                    if (foldSymbols) {
                        symbolCandidate->setFoldedSymbols(
                            {std::next(symbols.begin()), symbols.end()});
                    }
                    candidateList->append(std::move(symbolCandidate));
                }
            };

        std::vector<CandidateExtras> extras;
        std::vector<CandidateInfo> infos;
        extras.reserve(candidates.size());
        infos.reserve(candidates.size());
        const bool foldSymbolCandidates = *config_.foldSymbolCandidates;
        for (const auto &candidate : candidates) {
            const auto candidateString = candidate->text().toString();
            const auto &extra =
                extras.emplace_back(extrasFor(*candidate, candidateString));
            const auto kind =
                candidateKind(*candidate, candidateString, pinyinCandidates,
                              pyBeforeCursor.size(), *ime_->model(),
                              [&](std::string_view word) {
                                  const bool completion =
                                      context.useShuangpin() &&
                                      effectiveEnglishLength(word) >
                                          pyBeforeCursor.size();
                                  return isCommonEnglish(word, completion) ||
                                         englishFrequency(word) > 0;
                              });
            if (auto *spell = dynamic_cast<SpellCandidateWord *>(candidate.get())) {
                const bool rare = kind == CandidateKind::RareEnglish;
                spell->setRareEnglish(rare);
                if (rare) {
                    spell->deferFromFirstPage();
                }
            }
            infos.push_back({kind, foldSymbolCandidates && extra.symbols &&
                                       !extra.symbols->empty()});
        }
        auto placements = placeCandidatesInOrder(infos);
        // Keep the existing decoder guard for a guessed single at the head.
        // Apply it before score-ranked recovery and learned preferences.
        if (!infos.empty() && infos.front().kind == CandidateKind::LooseSingle) {
            const auto exact = std::ranges::find_if(infos, [](const auto &info) {
                return info.kind == CandidateKind::Single ||
                       info.kind == CandidateKind::Phrase;
            });
            if (exact != infos.end()) {
                promoteCandidatePreservingPins(placements, infos, exact - infos.begin());
            }
        }
        const bool rankLearnedShuangpinSelections =
            correction.has_value() || state->groupedInput_;
        const auto scope = rankLearnedShuangpinSelections &&
                                   context.shuangpinProfile()
                               ? shuangpinSelectionScope(
                                     *context.shuangpinProfile(), pyBeforeCursor)
                               : std::string();
        const auto correctionPlacement = shuangpinCorrectionPlacement(
            shuangpinHistory_, shuangpinPlacements_, scope);
        const bool learnedCorrection =
            correction &&
            correctionPlacement == ShuangpinCorrectionPlacement::Adaptive;
        const bool afterLegalCorrection =
            correction &&
            correctionPlacement == ShuangpinCorrectionPlacement::AfterLegal;
        const bool deferredCorrection =
            correction &&
            (correctionPlacement == ShuangpinCorrectionPlacement::Deferred ||
             afterLegalCorrection ||
             (isRareReading(correction->encodedPinyin, correction->word) &&
              !learnedReading(correction->encodedPinyin, correction->word)));
        const auto correctionIndex = candidates.size();
        if (correction && !deferredCorrection) {
            // Ordinary corrections compete at their decoder score.
            const auto position = std::ranges::find_if(
                placements, [&](const auto &placement) {
                    const auto *candidate = dynamic_cast<PinyinCandidateWord *>(
                        candidates[placement.index].get());
                    return candidate && !candidate->isCustomPhrase() &&
                           pinyinCandidates[candidate->candidateIndex()]
                                   .score() <
                               correction->score;
                });
            candidates.push_back(
                std::make_unique<ShuangpinCorrectionCandidate>(
                    this, inputContext, *correction, context.userInput(),
                    !learnedCorrection && codeCandidates.empty()));
            extras.emplace_back();
            infos.push_back({utf8::length(correction->word) == 1
                                 ? CandidateKind::LooseSingle
                                 : CandidateKind::LoosePhrase,
                             false});
            placements.insert(position, {correctionIndex, false});
        }
        if (rankLearnedShuangpinSelections &&
            hasShuangpinSelections(shuangpinHistory_, scope)) {
            // Rank roots before adding their Lua/symbol children. User-pinned
            // slots retain their positions; ties retain the balanced base
            // order. A manual correction placement retains legal preferences.
            std::vector<size_t> base;
            for (const auto &placement : placements)
                base.push_back(placement.index);
            std::vector<size_t> movableSlots;
            std::vector<size_t> movableIndices;
            std::vector<std::string> words;
            std::optional<size_t> movableCorrectionIndex;
            for (size_t i = 0; i < base.size(); ++i) {
                const auto index = base[i];
                if ((candidates[index]->isPinyinCandidate() &&
                     !candidates[index]->isCustomPhrase()) ||
                    (learnedCorrection && index == correctionIndex)) {
                    movableSlots.push_back(i);
                    movableIndices.push_back(index);
                    if (learnedCorrection && index == correctionIndex) {
                        movableCorrectionIndex = words.size();
                    }
                    words.push_back(candidates[index]->text().toString());
                }
            }
            std::vector<std::string_view> views(words.begin(), words.end());
            const auto order = rankShuangpinCandidates(
                views, shuangpinHistory_, scope, movableCorrectionIndex);
            for (size_t i = 0; i < order.size(); ++i) {
                base[movableSlots[i]] = movableIndices[order[i]];
            }
            std::vector<CandidateInfo> rankedInfos;
            for (const auto index : base)
                rankedInfos.push_back(infos[index]);
            placements = placeCandidatesInOrder(rankedInfos);
            for (auto &placement : placements)
                placement.index = base[placement.index];
        }
        if (correction && !deferredCorrection && codeCandidates.empty()) {
            const auto head = std::ranges::find_if(
                placements, [&](const auto &entry) {
                    return entry.index != correctionIndex;
                });
            if (head != placements.end()) {
                const auto &first = *candidates[head->index];
                if (first.isPinyinCandidate() && !first.isCustomPhrase() &&
                    preferShuangpinCorrectionForLength(
                        pyBeforeCursor, *correction, first.text().toString()) &&
                    promoteCandidatePreservingPins(placements, infos,
                                                    correctionIndex)) {
                    candidates[correctionIndex]->setPreferredFallback(true);
                    // Apply after learning, and keep the complete correction
                    // ahead of a mismatched abbreviation or partial result.
                }
            }
        }
        for (const auto &[index, foldSymbols] : placements) {
            appendCandidate(std::move(candidates[index]),
                            std::move(extras[index]), foldSymbols);
        }
        const auto deferredStart = std::max(frontSize, codeCandidates.size());
        if (deferredCorrection) {
            candidateList->insert(
                afterLegalCorrection
                    ? candidateList->totalSize()
                    : std::min<size_t>(deferredStart, candidateList->totalSize()),
                std::make_unique<ShuangpinCorrectionCandidate>(
                    this, inputContext, std::move(*correction),
                    context.userInput(), false, true));
        }
        // Only the best recovery hypothesis competes for the homepage. Other
        // unique hypotheses remain selectable after all ordinary candidates;
        // they share the scope's manual placement and learning policy.
        for (size_t index = 1; index < corrections.size(); ++index) {
            candidateList->append(
                std::make_unique<ShuangpinCorrectionCandidate>(
                    this, inputContext, std::move(corrections[index]),
                    context.userInput(), false, true));
        }

        candidateList->setSelectionKey(selectionKeys_);
        if (!candidateList->empty()) {
            candidateList->setGlobalCursorIndex(0);
        }
        candidateList->setActionableImpl(
            std::make_unique<PinyinActionableCandidateList>(this,
                                                            inputContext));
        candidateList->setTabbedImpl(
            std::make_unique<PinyinTabbedCandidateList>(this, inputContext,
                                                        candidateList.get()));
        bool needsFirstPagePolicy = false;
        for (int index = 0;
             index < candidateList->totalSize() && !needsFirstPagePolicy;
             ++index) {
            const auto &word = candidateList->candidateFromAll(index);
            needsFirstPagePolicy = word.isBestAbbreviation() ||
                                   word.isDeferredFallback() ||
                                   word.sourceCandidate();
        }
        applyCandidateBlocks(inputContext, *candidateList, nullptr);
        const auto quota = [](int value) -> std::optional<size_t> {
            return value < 0 ? std::nullopt : std::optional<size_t>(value);
        };
        FirstPageCandidateQuotas quotas{
            quota(*config_.firstPageSymbolQuota),
            quota(*config_.firstPageMixedEnglishQuota),
            quota(*config_.firstPageAbbreviationQuota),
            quota(*config_.firstPageCorrectionQuota),
            quota(*config_.firstPageTwoKeyWordQuota)};
        if ((*config_.symbolsEnabled && *config_.foldSymbolCandidates) ||
            needsFirstPagePolicy || correction || quotas.configured() || !followKeys.empty()) {
            std::shared_ptr<CommonCandidateList> original(std::move(candidateList));
            inputPanel.setCandidateList(std::make_unique<PinyinCandidatePresentation>(
                std::move(original), selectionKeys_, *config_.pageSize,
                state->candidateViewportPageSize_,
                *config_.symbolsEnabled && *config_.foldSymbolCandidates,
                std::move(quotas), twoKey, context.useShuangpin(),
                std::move(followKeys)));
        } else {
            inputPanel.setCandidateList(std::move(candidateList));
        }
    } while (0);
    if (!context.empty()) {
        updatePreedit(inputContext);
    }
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

const EnglishPredictor &PinyinEngine::englishPredictor() {
    if (!englishPredictor_) {
        englishPredictor_ = std::make_unique<EnglishPredictor>();
        const auto file = StandardPaths::global().open(
            StandardPathsType::PkgData, "spell/en_dict.fscd",
            StandardPathsMode::System);
        if (file.isValid()) {
            if (!englishPredictor_->load(file)) {
                FCITX_WARN() << "Unable to load grouped English dictionary: "
                                "invalid spell/en_dict.fscd";
            }
        } else {
            FCITX_WARN() << "Unable to open grouped English dictionary: "
                            "spell/en_dict.fscd";
        }
    }
    return *englishPredictor_;
}

bool PinyinEngine::shouldLearn(const InputContext *inputContext) const {
    return *config_.learning && !inputContext->capabilityFlags().testAny(
                                    CapabilityFlag::PasswordOrSensitive);
}

std::string PinyinEngine::evaluateCustomPhrase(InputContext *inputContext,
                                               std::string_view key) {
    FCITX_UNUSED(inputContext);
    auto result = CustomPhrase::builtinEvaluator(key);
    if (!result.empty()) {
        return result;
    }

#ifdef FCITX_HAS_LUA
    if (key.starts_with("lua:")) {
        RawConfig config;
        auto ret = imeapi()->call<ILuaAddon::invokeLuaFunction>(
            inputContext, std::string(key.substr(4)), config);
        if (!ret.value().empty()) {
            return ret.value();
        }
    }
#endif
    return "";
}

PinyinEngine::PinyinEngine(Instance *instance)
    : instance_(instance),
      factory_([this](InputContext &) { return new PinyinState(this); }),
      worker_(instance->eventDispatcher()) {
    ime_ = std::make_unique<libime::PinyinIME>(
        std::make_unique<libime::PinyinDictionary>(),
        std::make_unique<libime::UserLanguageModel>(
            libime::DefaultLanguageModelResolver::instance()
                .languageModelFileForLanguage("zh_CN")));

    const auto &standardPath = StandardPaths::global();
    auto systemDictFile =
        standardPath.open(StandardPathsType::Data, "libime/sc.dict");
    if (systemDictFile.isValid()) {
        IFDStreamBuf buffer(systemDictFile.fd());
        std::istream in(&buffer);
        ime_->dict()->load(libime::PinyinDictionary::SystemDict, in,
                           libime::PinyinDictFormat::Binary);
    } else {
        ime_->dict()->load(libime::PinyinDictionary::SystemDict,
                           LIBIME_INSTALL_PKGDATADIR "/sc.dict",
                           libime::PinyinDictFormat::Binary);
    }
    // Keep dictionary costs intact for phrases and learned readings.
    // Only standalone candidates from the reviewed system entries are deferred.
    constexpr auto systemDict = libime::PinyinDictionary::SystemDict;
    for (const auto &[syllable, characters] : rarePinyinReadings) {
        const auto encoded = libime::PinyinEncoder::encodeFullPinyin(syllable);
        auto &present = rareReadings_[std::string(encoded.begin(), encoded.end())];
        for (const auto word : utf8::MakeUTF8StringViewRange(characters)) {
            if (ime_->dict()->lookupWord(systemDict, syllable, word)) {
                present.append(word);
            }
        }
    }
    prediction_.setUserLanguageModel(ime_->model());
    prediction_.setPinyinDictionary(ime_->dict());

    do {
        auto file =
            standardPath.open(StandardPathsType::PkgData, "pinyin/user.dict");

        if (!file.isValid()) {
            break;
        }

        try {
            IFDStreamBuf buffer(file.fd());
            std::istream in(&buffer);
            ime_->dict()->load(libime::PinyinDictionary::UserDict, in,
                               libime::PinyinDictFormat::Binary);
        } catch (const std::exception &e) {
            PINYIN_ERROR() << "Failed to load pinyin dict: " << e.what();
        }
    } while (0);
    do {
        auto file =
            standardPath.open(StandardPathsType::PkgData, "pinyin/user.history",
                              StandardPathsMode::User);

        try {
            IFDStreamBuf buffer(file.fd());
            std::istream in(&buffer);
            ime_->model()->load(in);
        } catch (const std::exception &e) {
            PINYIN_ERROR() << "Failed to load pinyin history: " << e.what();
        }
    } while (0);
    do {
        auto file = standardPath.open(StandardPathsType::PkgData,
                                      "pinyin/shuangpin.history",
                                      StandardPathsMode::User);
        if (!file.isValid())
            break;
        try {
            IFDStreamBuf buffer(file.fd());
            std::istream in(&buffer);
            libime::HistoryBigram loaded;
            loaded.load(in);
            shuangpinHistory_ = std::move(loaded);
        } catch (const std::exception &e) {
            PINYIN_ERROR() << "Failed to load shuangpin selection history: "
                           << e.what();
        }
    } while (0);

    do {
        auto file = standardPath.open(StandardPathsType::PkgData,
                                      "pinyin/shuangpin-placement.conf",
                                      StandardPathsMode::User);
        if (!file.isValid())
            break;
        RawConfig raw;
        readFromIni(raw, file.fd());
        for (const auto &scope : raw.subItems()) {
            const auto item = raw.get(scope);
            if (item->value() == "Default") {
                shuangpinPlacements_[scope] =
                    ShuangpinCorrectionPlacement::Default;
            } else if (item->value() == "Deferred") {
                shuangpinPlacements_[scope] =
                    ShuangpinCorrectionPlacement::Deferred;
            } else if (item->value() == "AfterLegal") {
                shuangpinPlacements_[scope] =
                    ShuangpinCorrectionPlacement::AfterLegal;
            }
        }
    } while (0);

    ime_->setScoreFilter(1);
    loadBuiltInDict();
    reloadConfig();
    loadExtraDict();
    loadCustomPhrase();
    instance_->inputContextManager().registerProperty("pinyinState", &factory_);
    KeySym syms[] = {
        FcitxKey_1, FcitxKey_2, FcitxKey_3, FcitxKey_4, FcitxKey_5,
        FcitxKey_6, FcitxKey_7, FcitxKey_8, FcitxKey_9, FcitxKey_0,
    };

    KeyStates states;
    for (auto sym : syms) {
        selectionKeys_.emplace_back(sym, states);
    }

    KeySym numpadsyms[] = {
        FcitxKey_KP_1, FcitxKey_KP_2, FcitxKey_KP_3, FcitxKey_KP_4,
        FcitxKey_KP_5, FcitxKey_KP_6, FcitxKey_KP_7, FcitxKey_KP_8,
        FcitxKey_KP_9, FcitxKey_KP_0,
    };

    KeyStates numpadStates;
    for (auto sym : numpadsyms) {
        numpadSelectionKeys_.emplace_back(sym, numpadStates);
    }

    predictionAction_.setShortText(*config_.predictionEnabled
                                       ? _("Prediction Enabled")
                                       : _("Prediction Disabled"));
    predictionAction_.setLongText(_("Show prediction words"));
    predictionAction_.setIcon(*config_.predictionEnabled
                                  ? "fcitx-remind-active"
                                  : "fcitx-remind-inactive");
    predictionAction_.connect<SimpleAction::Activated>(
        [this](InputContext *ic) {
            std::string activeName;
            auto *perIm = activePerImConfig(&activeName);
            auto *target = perIm ? perIm : &globalConfig_;
            target->predictionEnabled.setValue(!(*target->predictionEnabled));
            if (perIm) {
                safeSaveAsIni(*perIm, StandardPathsType::PkgConfig,
                              perImConfigPath(activeName));
            } else {
                safeSaveAsIni(globalConfig_, "conf/pinyin.conf");
            }
            config_ = *target;
            applyPredictionActionState(ic);
        });
    instance_->userInterfaceManager().registerAction("pinyin-prediction",
                                                     &predictionAction_);

    auto toggleCandidateOption = [this](InputContext *ic, auto member) {
        std::string activeName;
        auto *perIm = activePerImConfig(&activeName);
        auto *target = perIm ? perIm : &globalConfig_;
        auto &option = (target->*member);
        option.setValue(!*option);
        if (perIm) {
            safeSaveAsIni(*perIm, StandardPathsType::PkgConfig,
                          perImConfigPath(activeName));
        } else {
            safeSaveAsIni(globalConfig_, "conf/pinyin.conf");
        }
        config_ = *target;
        // Candidate and display toggles can reuse the active composition.
        // Dictionary toggles still need the decoder's runtime reset.
        if (member == &PinyinEngineConfig::extBEnabled) {
            applyImeRuntime();
            applyCurrentShuangpinProfile();
        }
        if (*config_.spellEnabled) {
            spell();
        }
        applyPredictionActionState(ic);
        if (ic) {
            updateUI(ic);
        }
    };

    spellAction_.setShortText(_("Show English Candidates"));
    spellAction_.setLongText(_("Show English Candidates"));
    spellAction_.connect<SimpleAction::Activated>(
        [toggleCandidateOption](InputContext *ic) {
            toggleCandidateOption(ic, &PinyinEngineConfig::spellEnabled);
        });
    instance_->userInterfaceManager().registerAction("pinyin-english",
                                                     &spellAction_);

    symbolsAction_.setShortText(_("Show symbol candidates"));
    symbolsAction_.setLongText(_("Show symbol candidates"));
    symbolsAction_.connect<SimpleAction::Activated>(
        [toggleCandidateOption](InputContext *ic) {
            toggleCandidateOption(ic, &PinyinEngineConfig::symbolsEnabled);
        });
    instance_->userInterfaceManager().registerAction("pinyin-symbols",
                                                     &symbolsAction_);

    foldSymbolsAction_.setShortText(_("Fold emoji"));
    foldSymbolsAction_.setLongText(_("Fold emoji"));
    foldSymbolsAction_.connect<SimpleAction::Activated>(
        [toggleCandidateOption](InputContext *ic) {
            toggleCandidateOption(ic, &PinyinEngineConfig::foldSymbolCandidates);
        });
    instance_->userInterfaceManager().registerAction("pinyin-fold-symbols",
                                                     &foldSymbolsAction_);

    fullPinyinAction_.setShortText(_("Show complete pinyin in preedit"));
    fullPinyinAction_.setLongText(_("Show complete pinyin in preedit"));
    fullPinyinAction_.connect<SimpleAction::Activated>(
        [toggleCandidateOption](InputContext *ic) {
            toggleCandidateOption(ic,
                                  &PinyinEngineConfig::showActualPinyinInPreedit);
        });
    instance_->userInterfaceManager().registerAction("pinyin-full-pinyin",
                                                     &fullPinyinAction_);

    extBAction_.setShortText(
        _("Enable more Characters after Unicode CJK Extension B"));
    extBAction_.setLongText(
        _("Enable more Characters after Unicode CJK Extension B"));
    extBAction_.connect<SimpleAction::Activated>(
        [toggleCandidateOption](InputContext *ic) {
            toggleCandidateOption(ic, &PinyinEngineConfig::extBEnabled);
        });
    instance_->userInterfaceManager().registerAction("pinyin-extb",
                                                     &extBAction_);
    applyCandidateActionState(nullptr);

    event_ = instance_->watchEvent(
        EventType::InputContextKeyEvent, EventWatcherPhase::PreInputMethod,
        [this](Event &event) {
            auto &keyEvent = static_cast<KeyEvent &>(event);
            auto *inputContext = keyEvent.inputContext();
            const auto *entry = instance_->inputMethodEntry(inputContext);
            if (!entry || entry->addon() != "pinyin") {
                return;
            }
            handle2nd3rdSelection(keyEvent);
        });
    candidateViewportEvent_ = instance_->watchEvent(
        EventType::InputContextFlushUI, EventWatcherPhase::PreInputMethod,
        [](Event &event) {
            auto &flush = static_cast<InputContextFlushUIEvent &>(event);
            if (flush.component() != UserInterfaceComponent::InputPanel) return;
            auto *inputContext = flush.inputContext();
            auto *presentation = dynamic_cast<PinyinCandidatePresentation *>(
                inputContext->inputPanel().candidateList().get());
            if (!presentation || !presentation->dirty()) return;
            auto *tabbed = currentPinyinTabbed(inputContext);
            presentation->filterOriginal(
                tabbed && tabbed->hasFilter()
                    ? std::function<bool(const CandidateWord &)>(
                          [tabbed](const CandidateWord &word) { return tabbed->filter(word); })
                    : std::function<bool(const CandidateWord &)>{});
            presentation->refresh(presentation->modified());
        });

    // Scheme selection moved to the input method add dialog. Keep the option
    // loadable for migrating the legacy "shuangpin" entry, but do not show it.
    config_.shuangpinProfile.annotation().setHidden(true);
    globalConfig_.shuangpinProfile.annotation().setHidden(true);

    deferredPreload_ = instance_->eventLoop().addDeferEvent([this](
                                                                EventSource *) {
        bool hasCloudPinyin = cloudpinyin() != nullptr;
        for (auto *configPtr : {&config_, &globalConfig_}) {
            configPtr->cloudPinyinEnabled.annotation().setHidden(
                !hasCloudPinyin);
            configPtr->cloudPinyinIndex.annotation().setHidden(!hasCloudPinyin);
            configPtr->cloudPinyinAnimation.annotation().setHidden(
                !hasCloudPinyin);
            configPtr->keepCloudPinyinPlaceHolder.annotation().setHidden(
                !hasCloudPinyin);
            configPtr->cloudpinyin.setHidden(!hasCloudPinyin);
        }
        deferredPreload_.reset();
        return true;
    });
}

PinyinEngine::~PinyinEngine() {}

void PinyinEngine::loadSymbols(const UnixFD &file) {
    if (!file.isValid()) {
        return;
    }
    IFDStreamBuf buffer(file.fd());
    std::istream in(&buffer);
    try {
        PINYIN_DEBUG() << "Loading symbol dict.";
        symbols_.load(in);
    } catch (const std::exception &e) {
        PINYIN_ERROR() << "Failed to load symbol dict: " << e.what();
    }
}

void PinyinEngine::loadDict(const std::string &fullPath,
                            std::list<std::unique_ptr<TaskToken>> &taskTokens) {
    if (fullPath.empty()) {
        return;
    }
    ime_->dict()->addEmptyDict();
    PINYIN_DEBUG() << "Loading pinyin dict " << fullPath;
    std::packaged_task<libime::PinyinDictionary::TrieType()> task([fullPath]() {
        std::ifstream in(fullPath, std::ios::in | std::ios::binary);
        auto trie = libime::PinyinDictionary::load(
            in, libime::PinyinDictFormat::Binary);
        return trie;
    });
    taskTokens.push_back(worker_.addTask(
        std::move(task),
        [this, index = ime_->dict()->dictSize() - 1, fullPath](
            std::shared_future<libime::PinyinDictionary::TrieType> &future) {
            try {
                PINYIN_DEBUG()
                    << "Load pinyin dict " << fullPath << " finished.";
                ime_->dict()->setTrie(index, future.get());
            } catch (const std::exception &e) {
                PINYIN_ERROR() << "Failed to load pinyin dict " << fullPath
                               << ": " << e.what();
            }
        }));
}

void PinyinEngine::loadBuiltInDict() {
    const auto &standardPath = StandardPaths::global();
    {
        auto file =
            standardPath.open(StandardPathsType::PkgData, "pinyin/symbols");
        loadSymbols(file);
    }
    {
        auto file = standardPath.locate(StandardPathsType::PkgData,
                                        "pinyin/chaizi.dict");
        loadDict(file, persistentTask_);
    }
    {
        auto file =
            standardPath.locate(StandardPathsType::Data, "libime/extb.dict");
        // Try again with absolute libime path.
        if (file.empty()) {
            file = standardPath.locate(StandardPathsType::Data,
                                       LIBIME_INSTALL_PKGDATADIR "/extb.dict");
        }
        loadDict(file, persistentTask_);
    }
    if (ime_->dict()->dictSize() !=
        libime::TrieDictionary::UserDict + 1 + NumBuiltInDict) {
        throw std::runtime_error("Failed to load built-in dictionary");
    }
}

void PinyinEngine::loadExtraDict() {
    const auto &standardPath = StandardPaths::global();
    auto files =
        standardPath.locate(StandardPathsType::PkgData, "pinyin/dictionaries",
                            pathfilter::extension(".dict"));
    std::unordered_set<std::filesystem::path> disableFilesSet;
    for (const auto &item :
         standardPath.locate(StandardPathsType::PkgData, "pinyin/dictionaries",
                             pathfilter::extension(".disable")) |
             std::views::transform(
                 [](const auto &item) { return item.first.stem(); })) {
        disableFilesSet.insert(item);
    }
    FCITX_ASSERT(ime_->dict()->dictSize() >=
                 libime::TrieDictionary::UserDict + NumBuiltInDict + 1)
        << "Dict size: " << ime_->dict()->dictSize();
    tasks_.clear();
    ime_->dict()->removeFrom(libime::TrieDictionary::UserDict + NumBuiltInDict +
                             1);
    for (auto &file : files) {
        if (disableFilesSet.contains(file.first)) {
            PINYIN_DEBUG() << "Dictionary: " << file.first << " is disabled.";
            continue;
        }
        PINYIN_DEBUG() << "Loading extra dictionary: " << file.first;
        loadDict(file.second, tasks_);
    }
}

void PinyinEngine::loadCustomPhrase() {
    const auto &paths = StandardPaths::global();
    const auto load = [](auto &file, CustomPhraseDict &dict) {
        try {
            IFDStreamBuf buffer(file.fd());
            std::istream in(&buffer);
            dict.load(in, true);
        } catch (const std::exception &e) {
            PINYIN_ERROR() << e.what();
        }
    };
    auto file = paths.open(StandardPathsType::PkgData, CustomPhraseFile);
    if (file.isValid()) {
        load(file, customPhrase_);
    } else {
        customPhrase_.clear();
    }
    const auto loadPins = [&](const char *path, auto &store, bool dirty) {
        // Do not discard a pending menu change during a settings reload.
        if (dirty)
            return;
        auto pins = paths.open(StandardPathsType::PkgData, path,
                               StandardPathsMode::User);
        if (pins.isValid()) {
            load(pins, store.emplace());
        } else {
            store.reset();
        }
    };
    loadPins(GroupedPinFile, groupedPins_, groupedPinsDirty_);
    loadPins(CandidatePinFile, candidatePins_, candidatePinsDirty_);
}

void PinyinEngine::populateConfig() {
    if (*config_.firstRun) {
        config_.firstRun.setValue(false);
        globalConfig_.firstRun.setValue(false);
        safeSaveAsIni(globalConfig_, "conf/pinyin.conf");
        deferEvent_ = instance_->eventLoop().addDeferEvent([this](
                                                               EventSource *) {
            if (cloudpinyin() && !*config_.cloudPinyinEnabled &&
                notifications()) {
                const auto &key =
                    cloudpinyin()->call<ICloudPinyin::toggleKey>();

                std::string msg;
                if (key.empty()) {
                    msg = _("Do you want to enable cloudpinyin now for better "
                            "prediction? You can always toggle it later in "
                            "configuration.");
                } else {
                    msg = _(
                        "Do you want to enable cloudpinyin now for better "
                        "prediction? You can always toggle it later in "
                        "configuration or by pressing {}.",
                        Key::keyListToString(key, KeyStringFormat::Localized));
                }
                std::vector<std::string> actions = {"yes", _("Yes"), "no",
                                                    _("No")};

                notifications()->call<INotifications::sendNotification>(
                    _("Pinyin"), 0, "fcitx-pinyin", _("Enable Cloudpinyin"),
                    msg, actions, -1,
                    [this](const std::string &action) {
                        if (action == "yes") {
                            for (auto *configPtr : {&config_, &globalConfig_}) {
                                configPtr->cloudPinyinEnabled.setValue(true);
                            }
                            save();
                        }
                    },
                    nullptr);
            }
            deferEvent_.reset();
            return true;
        });
    }
    applyImeRuntime();
}

void PinyinEngine::applyImeRuntime() {
    ime_->setNBest(*config_.nbest);
    ime_->setWordCandidateLimit(*config_.wordCandidateLimit);
    ime_->setPartialLongWordLimit(*config_.longWordLimit);
    ime_->setPartialLongWordCandidateLimit(*config_.longWordCandidateLimit);
    ime_->setPartialSpLength(*config_.partialSpLength);
    ime_->setPreeditMode(*config_.showActualPinyinInPreedit
                             ? libime::PinyinPreeditMode::Pinyin
                             : libime::PinyinPreeditMode::RawText);

    // Setup fuzzy flags.
    libime::PinyinFuzzyFlags flags;
    const auto &fuzzyConfig = *config_.fuzzyConfig;
#define SET_FUZZY_FLAG(VAR, ENUM)                                              \
    if (*fuzzyConfig.VAR) {                                                    \
        flags |= libime::PinyinFuzzyFlag::ENUM;                                \
    }
    SET_FUZZY_FLAG(ue, VE_UE)
    SET_FUZZY_FLAG(commonTypo, CommonTypo)
    SET_FUZZY_FLAG(commonTypo, AdvancedTypo)
    SET_FUZZY_FLAG(lowerCaseMatchLetter, Letter)
    SET_FUZZY_FLAG(inner, Inner)
    SET_FUZZY_FLAG(innerShort, InnerShort)
    SET_FUZZY_FLAG(partialFinal, PartialFinal)
    if (*config_.partialSpLength > 0) {
        flags |= libime::PinyinFuzzyFlag::PartialSp;
    }
    if (!*config_.shuangpinInitialFuzzy) {
        flags |= libime::PinyinFuzzyFlag::DisableShuangpinInitialFuzzy;
    }
    SET_FUZZY_FLAG(v, V_U)
    SET_FUZZY_FLAG(an, AN_ANG)
    SET_FUZZY_FLAG(en, EN_ENG)
    SET_FUZZY_FLAG(ian, IAN_IANG)
    SET_FUZZY_FLAG(in, IN_ING)
    SET_FUZZY_FLAG(ou, U_OU)
    SET_FUZZY_FLAG(uan, UAN_UANG)
    SET_FUZZY_FLAG(c, C_CH)
    SET_FUZZY_FLAG(f, F_H)
    SET_FUZZY_FLAG(l, L_N)
    SET_FUZZY_FLAG(r, L_R)
    SET_FUZZY_FLAG(s, S_SH)
    SET_FUZZY_FLAG(z, Z_ZH)

    {
        std::shared_ptr<libime::PinyinCorrectionProfile> correctionProfile;
        switch (*fuzzyConfig.correction) {
        case CorrectionLayout::None:
            break;
        case CorrectionLayout::Qwerty:
            correctionProfile =
                std::make_shared<libime::PinyinCorrectionProfile>(
                    libime::BuiltinPinyinCorrectionProfile::Qwerty);
            break;
        }
        ime_->setCorrectionProfile(std::move(correctionProfile));
    }

    if (ime_->correctionProfile()) {
        flags |= libime::PinyinFuzzyFlag::Correction;
    }
    ime_->setFuzzyFlags(flags);

    ime_->setShuangpinProfile(std::make_shared<libime::ShuangpinProfile>(
        builtinShuangpinProfile(*config_.shuangpinProfile),
        ime_->correctionProfile().get()));

    // Always set a profile to avoid crash.
    if (!ime_->shuangpinProfile()) {
        ime_->setShuangpinProfile(std::make_shared<libime::ShuangpinProfile>(
            libime::ShuangpinBuiltinProfile::Ziranma,
            ime_->correctionProfile().get()));
    }

    quickphraseTriggerRegex_.clear();
    for (const std::string &regStr : *config_.quickphraseTriggerRegex) {
        if (regStr.empty()) {
            continue;
        }
        try {
            std::regex reg{regStr};
            quickphraseTriggerRegex_.push_back(std::move(reg));
        } catch (const std::exception &e) {
            PINYIN_DEBUG() << "Invalid regular expression: \"" << regStr
                           << "\", " << e.what();
        }
    }
    PINYIN_DEBUG() << "Quick Phrase Trigger Regex size: "
                   << quickphraseTriggerRegex_.size();

    ime_->dict()->setFlags(libime::TrieDictionary::UserDict + 1,
                           *config_.chaiziEnabled
                               ? libime::PinyinDictFlag::FullMatch
                               : libime::PinyinDictFlag::Disabled);
    ime_->dict()->setFlags(libime::TrieDictionary::UserDict + 2,
                           *config_.extBEnabled
                               ? libime::PinyinDictFlag::NoFlag
                               : libime::PinyinDictFlag::Disabled);
}

void PinyinEngine::applyShuangpinProfile(const InputMethodEntry &entry) {
    if (isCustomShuangpinEntry(entry.uniqueName()) ||
        (entry.uniqueName() == ShuangpinUniqueName &&
         *config_.shuangpinProfile == ShuangpinProfileEnum::Custom)) {
        std::shared_ptr<libime::ShuangpinProfile> profile;
        auto file = StandardPaths::global().open(StandardPathsType::PkgConfig,
                                                 "pinyin/sp.dat");
        if (file.isValid()) {
            try {
                IFDStreamBuf buffer(file.fd());
                std::istream in(&buffer);
                profile = std::make_shared<libime::ShuangpinProfile>(
                    in, ime_->correctionProfile().get());
            } catch (const std::exception &e) {
                PINYIN_ERROR()
                    << "Failed to load custom shuangpin profile: " << e.what();
            }
        } else {
            PINYIN_ERROR() << "Failed to open shuangpin profile.";
        }
        if (!profile) {
            profile = std::make_shared<libime::ShuangpinProfile>(
                libime::ShuangpinBuiltinProfile::Ziranma,
                ime_->correctionProfile().get());
        }
        ime_->setShuangpinProfile(std::move(profile));
    } else if (auto profile =
                   builtinShuangpinProfileForEntry(entry.uniqueName())) {
        ime_->setShuangpinProfile(std::make_shared<libime::ShuangpinProfile>(
            *profile, ime_->correctionProfile().get()));
    } else if (entry.uniqueName() == ShuangpinUniqueName) {
        ime_->setShuangpinProfile(std::make_shared<libime::ShuangpinProfile>(
            builtinShuangpinProfile(*config_.shuangpinProfile),
            ime_->correctionProfile().get()));
    }
}

void PinyinEngine::reloadConfig() {
    PINYIN_DEBUG() << "Reload pinyin config.";
    RawConfig raw;
    readAsIni(raw, "conf/pinyin.conf");
    migrateAbbreviationConfig(raw);
    config_.load(raw);
    config_.abbreviationConfigMigrated.setValue(true);
    // Drop the per-IM caches, so that entries without their own config file
    // re-seed from the refreshed global defaults.
    perImConfigs_.clear();
    globalConfig_ = config_;
    populateConfig();
    applyCurrentShuangpinProfile();
    // Re-apply the per-IM overlay for the active pinyin/shuangpin input
    // method.
    if (auto *entry = activeInputMethodEntry();
        entry && isPerImConfigEntry(*entry)) {
        config_ = ensurePerImConfig(entry->uniqueName());
        applyImeRuntime();
        applyPredictionActionState(nullptr);
        applyCurrentShuangpinProfile();
    }
}

void PinyinEngine::applyCurrentShuangpinProfile() {
    if (auto *inputContext = instance_->mostRecentInputContext()) {
        if (const auto *entry = instance_->inputMethodEntry(inputContext)) {
            applyShuangpinProfile(*entry);
        }
    }
}

std::filesystem::path
PinyinEngine::perImConfigPath(const std::string &uniqueName) const {
    return stringutils::concat("conf/pinyin/", uniqueName, ".conf");
}

PinyinEngineConfig &
PinyinEngine::ensurePerImConfig(const std::string &uniqueName) const {
    auto it = perImConfigs_.find(uniqueName);
    if (it != perImConfigs_.end()) {
        return *it->second;
    }

    auto configPtr = std::make_unique<PinyinEngineConfig>();
    auto &config = *configPtr;
    // Seed from the current global values, so that existing users keep their
    // settings after the update until they customize a specific input method.
    RawConfig defaultRaw;
    globalConfig_.save(defaultRaw);
    config.load(defaultRaw, false);
    if (uniqueName == "pinyin") {
        // Full pinyin keeps the existing default abbreviation threshold of 2.
        config.partialSpLength.setValue(2);
        config.partialSpLength.syncDefaultValueToCurrent();
    }

    if (auto file = StandardPaths::global().open(StandardPathsType::PkgConfig,
                                                 perImConfigPath(uniqueName));
        file.isValid()) {
        RawConfig fileRaw;
        readFromIni(fileRaw, file.fd());
        migrateAbbreviationConfig(fileRaw, uniqueName == "pinyin");
        // Overlay the per-IM file on top of the global defaults.
        config.load(fileRaw, false);
    }

    // Keep the annotation state in sync with what the constructor does for
    // config_/globalConfig_.
    config.shuangpinProfile.annotation().setHidden(true);
    if (uniqueName == "pinyin") {
        // The plain pinyin entry has no shuangpin-specific options.
        config.showShuangpinMode.annotation().setHidden(true);
        config.shuangpinInitialFuzzy.annotation().setHidden(true);
        config.firstPageAbbreviationQuota.annotation().setHidden(true);
        config.firstPageCorrectionQuota.annotation().setHidden(true);
        config.firstPageTwoKeyWordQuota.annotation().setHidden(true);
    }
    // cannot use the lazy FCITX_ADDON_DEPENDENCY_LOADER accessor here because
    // this method is const.
    bool hasCloudPinyin =
        instance_->addonManager().addon("cloudpinyin", true) != nullptr;
    config.cloudPinyinEnabled.annotation().setHidden(!hasCloudPinyin);
    config.cloudPinyinIndex.annotation().setHidden(!hasCloudPinyin);
    config.cloudPinyinAnimation.annotation().setHidden(!hasCloudPinyin);
    config.keepCloudPinyinPlaceHolder.annotation().setHidden(!hasCloudPinyin);
    config.cloudpinyin.setHidden(!hasCloudPinyin);

    perImConfigs_[uniqueName] = std::move(configPtr);
    return config;
}

const InputMethodEntry *PinyinEngine::activeInputMethodEntry() const {
    if (auto *inputContext = instance_->mostRecentInputContext()) {
        return instance_->inputMethodEntry(inputContext);
    }
    return nullptr;
}

PinyinEngineConfig *PinyinEngine::activePerImConfig(std::string *nameOut) {
    const auto *entry = activeInputMethodEntry();
    if (!entry || !isPerImConfigEntry(*entry)) {
        return nullptr;
    }
    if (nameOut) {
        *nameOut = entry->uniqueName();
    }
    return &ensurePerImConfig(entry->uniqueName());
}

void PinyinEngine::applyPredictionActionState(InputContext *inputContext) {
    predictionAction_.setShortText(*config_.predictionEnabled
                                       ? _("Prediction Enabled")
                                       : _("Prediction Disabled"));
    predictionAction_.setIcon(*config_.predictionEnabled
                                  ? "fcitx-remind-active"
                                  : "fcitx-remind-inactive");
    if (inputContext) {
        predictionAction_.update(inputContext);
    }
    applyCandidateActionState(inputContext);
}

void PinyinEngine::applyCandidateActionState(InputContext *inputContext) {
    spellAction_.setIcon(*config_.spellEnabled ? "fcitx-pinyin-english-active"
                                               : "fcitx-pinyin-english-inactive");
    symbolsAction_.setIcon(*config_.symbolsEnabled
                               ? "fcitx-pinyin-symbols-active"
                               : "fcitx-pinyin-symbols-inactive");
    foldSymbolsAction_.setIcon(*config_.foldSymbolCandidates
                                  ? "fcitx-pinyin-fold-symbols-active"
                                  : "fcitx-pinyin-fold-symbols-inactive");
    fullPinyinAction_.setIcon(*config_.showActualPinyinInPreedit
                                 ? "fcitx-pinyin-full-pinyin-active"
                                 : "fcitx-pinyin-full-pinyin-inactive");
    extBAction_.setIcon(*config_.extBEnabled ? "fcitx-pinyin-extb-active"
                                            : "fcitx-pinyin-extb-inactive");
    if (inputContext) {
        spellAction_.update(inputContext);
        symbolsAction_.update(inputContext);
        foldSymbolsAction_.update(inputContext);
        fullPinyinAction_.update(inputContext);
        extBAction_.update(inputContext);
    }
}

void PinyinEngine::applyActiveEntryConfig(const InputMethodEntry &entry) {
    if (isPerImConfigEntry(entry)) {
        config_ = ensurePerImConfig(entry.uniqueName());
    } else {
        config_ = globalConfig_;
    }
    applyImeRuntime();
    applyPredictionActionState(nullptr);
    applyCurrentShuangpinProfile();
}

void PinyinEngine::setConfig(const RawConfig &config) {
    globalConfig_.load(config, true);
    globalConfig_.abbreviationConfigMigrated.setValue(true);
    safeSaveAsIni(globalConfig_, "conf/pinyin.conf");
    // Existing per-IM overrides stay on disk; drop the caches so they are
    // re-seeded from the new global defaults and overlaid on next access.
    perImConfigs_.clear();
    if (auto *entry = activeInputMethodEntry();
        entry && isPerImConfigEntry(*entry)) {
        config_ = ensurePerImConfig(entry->uniqueName());
        applyImeRuntime();
        applyPredictionActionState(nullptr);
        applyCurrentShuangpinProfile();
        return;
    }
    config_ = globalConfig_;
    populateConfig();
    applyCurrentShuangpinProfile();
}

void PinyinEngine::setConfigForInputMethod(const InputMethodEntry &entry,
                                           const RawConfig &config) {
    if (!isPerImConfigEntry(entry)) {
        setConfig(config);
        return;
    }

    auto &imConfig = ensurePerImConfig(entry.uniqueName());
    imConfig.load(config, true);
    imConfig.abbreviationConfigMigrated.setValue(true);
    safeSaveAsIni(imConfig, StandardPathsType::PkgConfig,
                  perImConfigPath(entry.uniqueName()));

    // If the changed input method is the active one, apply it to the runtime
    // state immediately.
    if (auto *active = activeInputMethodEntry();
        active && active->uniqueName() == entry.uniqueName()) {
        config_ = imConfig;
        applyImeRuntime();
        applyPredictionActionState(nullptr);
        applyCurrentShuangpinProfile();
    }
}

void PinyinEngine::activate(const fcitx::InputMethodEntry &entry,
                            fcitx::InputContextEvent &event) {
    auto *inputContext = event.inputContext();
    // Apply the per-IM config overlay before any config_ read below, so that
    // spell/prediction states follow the settings of this input method.
    applyActiveEntryConfig(entry);
    // Request addons that gonna be used but not listed in optional
    // dependencies.
    fullwidth();
    chttrans();
    if (*config_.spellEnabled) {
        spell();
    }
    if (pinyinhelper()) {
        // Preload stroke data, since we gonna use it anyway.
        pinyinhelper()->call<IPinyinHelper::loadStroke>();
    }
    for (const auto *actionName : {"chttrans", "punctuation", "fullwidth"}) {
        if (auto *action =
                instance_->userInterfaceManager().lookupAction(actionName)) {
            inputContext->statusArea().addAction(StatusGroup::InputMethod,
                                                 action);
        }
    }
    for (auto *action : {&spellAction_, &symbolsAction_, &foldSymbolsAction_,
                         &fullPinyinAction_, &extBAction_, &predictionAction_}) {
        inputContext->statusArea().addAction(StatusGroup::InputMethod,
                                             action);
    }
    applyPredictionActionState(inputContext);
    auto *state = inputContext->propertyFor(&factory_);
    if (state->scheme_ != entry.uniqueName()) {
        state->groupedSourceProfile_.reset();
        state->pinPrefix_.clear();
    }
    state->scheme_ = entry.uniqueName();
    state->context_.setUseShuangpin(isShuangpinEntry(entry));
    state->context_.setShuangpinProfile(nullptr);
    state->context_.setCorrectionEnabled(true);
    state->groupedInput_ = false;
    state->compactLayout_ = false;
    state->pendingGroupedKeys_.reset();
    applyShuangpinProfile(entry);
    // TODO: use surrouding to re-build context.
    state->context_.clearContextWords();
}

void PinyinEngine::deactivate(const fcitx::InputMethodEntry &entry,
                              fcitx::InputContextEvent &event) {
    auto *inputContext = event.inputContext();
    do {
        if (event.type() != EventType::InputContextSwitchInputMethod) {
            break;
        }
        auto *state = inputContext->propertyFor(&factory_);
        if (state->mode_ == PinyinMode::Punctuation) {
            auto candidateList = inputContext->inputPanel().candidateList();
            if (!candidateList) {
                break;
            }
            auto index = candidateList->cursorIndex();
            if (index >= 0) {
                candidateList->candidate(index).select(inputContext);
            }
            break;
        }

        if (state->context_.empty() && state->literalInput_.empty()) {
            break;
        }

        switch (*config_.switchInputMethodBehavior) {
        case SwitchInputMethodBehavior::CommitPreedit:
            commitCandidate(inputContext, preeditCommitString(inputContext), false, true);
            break;
        case SwitchInputMethodBehavior::CommitDefault: {
            if (state->literalInput_.empty()) commitDefault(inputContext);
            else inputContext->commitString(preeditCommitString(inputContext));
            break;
        }
        case SwitchInputMethodBehavior::Clear:
            break;
        }
    } while (0);
    reset(entry, event);
}

bool PinyinEngine::handlePuncCandidate(KeyEvent &event) {
    auto *inputContext = event.inputContext();
    auto *state = inputContext->propertyFor(&factory_);
    if (state->mode_ != PinyinMode::Punctuation) {
        return false;
    }
    auto candidateList = inputContext->inputPanel().candidateList();
    if (!candidateList) {
        doReset(inputContext);
        return false;
    }
    if (event.key().check(FcitxKey_BackSpace)) {
        event.filterAndAccept();
        doReset(inputContext);
        return true;
    }
    if (!event.isVirtual()) {
        int idx = event.key().keyListIndex(selectionKeys_);
        if (idx == -1 && *config_.useKeypadAsSelectionKey) {
            idx = event.key().keyListIndex(numpadSelectionKeys_);
        }
        if (idx >= 0) {
            event.filterAndAccept();
            if (idx < candidateList->size()) {
                candidateList->candidate(idx).select(inputContext);
            }
            return true;
        }

        if (auto *movable = candidateList->toCursorMovable()) {
            if (event.key().checkKeyList(*config_.nextCandidate)) {
                movable->nextCandidate();
                updatePuncPreedit(inputContext);
                inputContext->updateUserInterface(
                    UserInterfaceComponent::InputPanel);
                event.filterAndAccept();
                return true;
            }
            if (event.key().checkKeyList(*config_.prevCandidate)) {
                movable->prevCandidate();
                updatePuncPreedit(inputContext);
                inputContext->updateUserInterface(
                    UserInterfaceComponent::InputPanel);
                event.filterAndAccept();
                return true;
            }
        }
    }

    auto index = candidateList->cursorIndex();
    if (index >= 0) {
        candidateList->candidate(index).select(inputContext);
    }

    doReset(inputContext);
    return false;
}

bool PinyinEngine::handleCloudpinyinTrigger(KeyEvent &event) {
    if (cloudpinyin() && event.key().checkKeyList(
                             cloudpinyin()->call<ICloudPinyin::toggleKey>())) {
        std::string activeName;
        auto *perIm = activePerImConfig(&activeName);
        auto *target = perIm ? perIm : &globalConfig_;
        target->cloudPinyinEnabled.setValue(!*target->cloudPinyinEnabled);
        if (perIm) {
            safeSaveAsIni(*perIm, StandardPathsType::PkgConfig,
                          perImConfigPath(activeName));
            config_ = *perIm;
        } else {
            config_ = globalConfig_;
            safeSaveAsIni(globalConfig_, "conf/pinyin.conf");
        }

        if (notifications()) {
            notifications()->call<INotifications::showTip>(
                "fcitx-cloudpinyin-toggle", _("Pinyin"), "",
                _("Cloud Pinyin Status"),
                *target->cloudPinyinEnabled ? _("Cloud Pinyin is enabled.")
                                            : _("Cloud Pinyin is disabled."),
                1000);
        }
        if (*target->cloudPinyinEnabled) {
            cloudpinyin()->call<ICloudPinyin::resetError>();
        }
        event.filterAndAccept();
        return true;
    }
    return false;
}

bool PinyinEngine::handle2nd3rdSelection(KeyEvent &event) {
    auto *inputContext = event.inputContext();
    auto candidateList = inputContext->inputPanel().candidateList();
    if (!candidateList) {
        return false;
    }

    struct {
        const KeyList &list;
        int selection;
    } keyHandlers[] = {
        // Index starts with 0
        {.list = *config_.secondCandidate, .selection = 1},
        {.list = *config_.thirdCandidate, .selection = 2},
    };

    auto *state = inputContext->propertyFor(&factory_);
    int keyReleased = state->keyReleased_;
    int keyReleasedIndex = state->keyReleasedIndex_;
    // Keep these two values, and reset them in the state
    state->keyReleased_ = -1;
    state->keyReleasedIndex_ = -2;
    const bool isModifier = event.key().isModifier();
    if (event.isRelease()) {
        int idx = 0;
        for (auto &keyHandler : keyHandlers) {
            if (keyReleased == idx &&
                keyReleasedIndex == event.key().keyListIndex(keyHandler.list)) {
                if (isModifier) {
                    if (instance_->globalConfig().checkModifierOnlyKeyTimeout(
                            state->lastKeyPressedTime_) &&
                        keyHandler.selection < candidateList->size()) {
                        candidateList->candidate(keyHandler.selection)
                            .select(inputContext);
                    }
                    state->lastKeyPressedTime_ = 0;
                    event.filterAndAccept();
                    return true;
                }
                event.filter();
                return true;
            }
            idx++;
        }
    }

    if (!event.filtered() && !event.isRelease()) {
        int idx = 0;
        for (auto &keyHandler : keyHandlers) {
            auto keyIdx = event.key().keyListIndex(keyHandler.list);
            if (keyIdx >= 0) {
                state->keyReleased_ = idx;
                state->keyReleasedIndex_ = keyIdx;
                if (isModifier) {
                    state->lastKeyPressedTime_ = now(CLOCK_MONOTONIC);
                    // don't forward to input method, but make it pass
                    // through to client.
                    event.filter();
                    return true;
                }
                if (keyHandler.selection < candidateList->size()) {
                    candidateList->candidate(keyHandler.selection)
                        .select(inputContext);
                }
                event.filterAndAccept();
                return true;
            }
            idx++;
        }
    }
    return false;
}

bool PinyinEngine::handleCandidateList(
    KeyEvent &event, const std::shared_future<uint32_t> &keyChr) {
    auto *inputContext = event.inputContext();
    auto candidateList = inputContext->inputPanel().candidateList();
    if (!candidateList) {
        return false;
    }
    auto *state = inputContext->propertyFor(&factory_);
    if (event.key().checkKeyList(*config_.currentCandidate) &&
        !state->predictWords_) {
        if (!candidateList->empty()) {
            event.filterAndAccept();
            int idx = std::max(candidateList->cursorIndex(), 0);
            candidateList->candidate(idx).select(inputContext);
            return true;
        }
    }

    if (event.isVirtual()) {
        return false;
    }

    int idx = event.key().keyListIndex(selectionKeys_);
    if (idx == -1 && *config_.useKeypadAsSelectionKey) {
        idx = event.key().keyListIndex(numpadSelectionKeys_);
    }
    if (idx >= 0) {
        event.filterAndAccept();
        if (idx < candidateList->size()) {
            candidateList->candidate(idx).select(inputContext);
        }
        return true;
    }

    if (event.key().checkKeyList(*config_.prevPage)) {
        auto *pageable = candidateList->toPageable();
        if (!pageable->hasPrev()) {
            if (pageable->usedNextBefore()) {
                event.filterAndAccept();
                return true;
            }
            // Only let key go through if it can reach handlePunc.
            auto c = keyChr.get();
            if (event.key().hasModifier() || !c) {
                event.filterAndAccept();
                return true;
            }
        } else {
            event.filterAndAccept();
            pageable->prev();
            updatePreedit(inputContext);
            inputContext->updatePreedit();
            inputContext->updateUserInterface(
                UserInterfaceComponent::InputPanel);
            return true;
        }
    }

    if (handleNextPage(event)) {
        return true;
    }

    if (auto *movable = candidateList->toCursorMovable()) {
        if (event.key().checkKeyList(*config_.nextCandidate)) {
            movable->nextCandidate();
            updatePreedit(inputContext);
            inputContext->updatePreedit();
            inputContext->updateUserInterface(
                UserInterfaceComponent::InputPanel);
            event.filterAndAccept();
            return true;
        }
        if (event.key().checkKeyList(*config_.prevCandidate)) {
            movable->prevCandidate();
            updatePreedit(inputContext);
            inputContext->updatePreedit();
            inputContext->updateUserInterface(
                UserInterfaceComponent::InputPanel);
            event.filterAndAccept();
            return true;
        }
    }
    return false;
}

bool PinyinEngine::handleNextPage(KeyEvent &event) const {
    auto *inputContext = event.inputContext();
    auto candidateList = inputContext->inputPanel().candidateList();
    if (event.key().checkKeyList(*config_.nextPage)) {
        event.filterAndAccept();
        candidateList->toPageable()->next();
        updatePreedit(inputContext);
        inputContext->updatePreedit();
        inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
        return true;
    }
    return false;
}

void PinyinEngine::updateFilter(InputContext *inputContext) {
    auto &inputPanel = inputContext->inputPanel();
    auto *pinyinTabbed = currentPinyinTabbed(inputContext);

    Text aux;
    if (pinyinTabbed && pinyinTabbed->inStrokeFilterMode() && pinyinhelper()) {
        aux.append(_("[Stroke Filtering]"));
        aux.append(pinyinhelper()->call<IPinyinHelper::prettyStrokeString>(
            pinyinTabbed->strokeBuffer()));
    }
    inputPanel.setAuxUp(aux);
    inputPanel.setAuxDown(Text());

    auto *presentation = dynamic_cast<PinyinCandidatePresentation *>(
        inputPanel.candidateList().get());
    auto *candidateList = presentation
                              ? presentation->original().get()
                              : dynamic_cast<CommonCandidateList *>(
                                    inputPanel.candidateList().get());
    if (candidateList && pinyinTabbed) {
        applyCandidateBlocks(inputContext, *candidateList, presentation, true);
        if (candidateList->totalPages() > 0) candidateList->setPage(0);
    }
    updatePreedit(inputContext);
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

bool PinyinEngine::candidateViewportPolicyEnabled(InputContext *inputContext) const {
    if (!inputContext) return false;
    const auto *presentation = dynamic_cast<const PinyinCandidatePresentation *>(
        inputContext->inputPanel().candidateList().get());
    return presentation && !presentation->dirty();
}

std::optional<std::span<const int>> PinyinEngine::candidateViewportState(
    InputContext *inputContext, uint64_t &generation, bool &fold) const {
    generation = 0;
    if (!inputContext) return std::nullopt;
    const auto *presentation = dynamic_cast<const PinyinCandidatePresentation *>(
        inputContext->inputPanel().candidateList().get());
    if (!presentation) return std::nullopt;
    bool current;
    generation = presentation->generation(current);
    if (!current) return std::nullopt;
    fold = presentation->foldSymbols();
    return presentation->viewportOrder();
}

std::vector<int> PinyinEngine::candidateViewportOrder(
    InputContext *inputContext, bool &fold) const {
    uint64_t generation;
    const auto order = candidateViewportState(inputContext, generation, fold);
    if (!order) return {};
    return {order->begin(), order->end()};
}

std::span<const int> PinyinEngine::candidateFollowingIndices(InputContext *ic) const {
    if (const auto *presentation = dynamic_cast<const PinyinCandidatePresentation *>(
            ic->inputPanel().candidateList().get())) {
        return presentation->followingIndices();
    }
    return {};
}

uint64_t PinyinEngine::candidateViewportGeneration(InputContext *inputContext) const {
    uint64_t generation;
    bool fold;
    candidateViewportState(inputContext, generation, fold);
    return generation;
}

bool PinyinEngine::setCandidateViewport(
    InputContext *inputContext, int firstPageSize,
    const std::vector<const CandidateWord *> &firstPageCandidates,
    const CandidateWord *firstSymbolSource, bool automaticSymbols) {
    if (firstPageSize < 0 || (!automaticSymbols && firstPageCandidates.empty()) ||
        !candidateViewportPolicyEnabled(inputContext)) return false;
    auto *presentation = dynamic_cast<PinyinCandidatePresentation *>(
        inputContext->inputPanel().candidateList().get());
    bool sourceInPrefix = firstSymbolSource == nullptr;
    std::unordered_set<const CandidateWord *> seen;
    for (const auto *word : firstPageCandidates) {
        const bool eligible = std::ranges::any_of(
            presentation->viewportOrder(), [&](int index) {
                return &presentation->candidateFromAll(index) == word;
            });
        if (!eligible || !seen.insert(word).second) return false;
        if (const auto *symbol = dynamic_cast<const SymbolCandidateWord *>(word)) {
            if (!seen.contains(symbol->sourceCandidate())) return false;
            sourceInPrefix |= symbol->sourceCandidate() == firstSymbolSource;
        }
    }
    if (!sourceInPrefix) return false;
    auto *state = inputContext->propertyFor(&factory_);
    state->candidateViewportPageSize_ = firstPageSize;
    if (presentation->setViewport(firstPageSize, firstPageCandidates,
                                  firstSymbolSource, automaticSymbols)) {
        updatePreedit(inputContext);
        inputContext->updatePreedit();
        inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
    }
    return true;
}

void PinyinEngine::updateForgetCandidate(InputContext *inputContext) {
    auto *state = inputContext->propertyFor(&factory_);
    auto &inputPanel = inputContext->inputPanel();
    inputPanel.reset();

    updatePreedit(inputContext);
    Text aux(_("[Select the word to remove from history]"));
    inputPanel.setAuxUp(aux);

    auto candidateList = std::make_unique<CommonCandidateList>();
    candidateList->setPageSize(*config_.pageSize);
    candidateList->setCursorPositionAfterPaging(
        CursorPositionAfterPaging::ResetToFirst);

    auto *origCandidateList = state->forgetCandidateList_->toBulk();
    for (int i = 0; i < origCandidateList->totalSize(); i++) {
        const auto &candidate = origCandidateList->candidateFromAll(i);
        if (const auto *pyCandidate =
                dynamic_cast<const PinyinCandidateWord *>(&candidate)) {
            if (static_cast<size_t>(pyCandidate->candidateIndex()) >=
                    state->context_.candidatesToCursor().size() ||
                state->context_
                    .candidateFullPinyin(state->context_.candidatesToCursor()
                                             [pyCandidate->candidateIndex()])
                    .empty()) {
                continue;
            }

            candidateList->append<ForgetCandidateWord>(
                this, pyCandidate->text(), pyCandidate->candidateIndex());
        }
    }
    candidateList->setSelectionKey(selectionKeys_);
    if (!candidateList->empty()) {
        candidateList->setGlobalCursorIndex(0);
    }
    inputContext->inputPanel().setCandidateList(std::move(candidateList));
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

void PinyinEngine::resetForgetCandidate(InputContext *inputContext) const {
    auto *state = inputContext->propertyFor(&factory_);
    state->forgetCandidateList_.reset();
    if (state->mode_ == PinyinMode::ForgetCandidate) {
        state->mode_ = PinyinMode::Normal;
    }
}

void PinyinEngine::forgetCandidate(InputContext *inputContext, size_t index) {
    auto *state = inputContext->propertyFor(&factory_);

    const std::string currentInput = state->context_.userInput();

    if (index < state->context_.candidatesToCursor().size()) {
        const auto &sentence = state->context_.candidatesToCursor()[index];
        const auto text = sentence.toString();
        const auto encoded = getEncodedPinyin(sentence);
        const auto &context = state->context_;
        if (sentence.size() == 1) {
            const auto py = context.candidateFullPinyin(sentence);
            ime_->dict()->removeWord(libime::PinyinDictionary::UserDict, py,
                                     text);
        }
        // Forgetting one reading must not erase a separately learned reading
        // of the same character, or other commits in the retained context.
        // Retain the existing reset for words outside the reading table.
        const bool scoped = encoded.size() == 2 && utf8::length(text) == 1 &&
            std::ranges::any_of(rareReadings_, [&](const auto &entry) {
                return entry.second.find(text) != std::string::npos;
            });
        if (scoped) {
            ime_->model()->history().forgetUnigramWithCode({text, encoded});
            shuangpinHistory_.forget(text, readingSelectionCode(encoded));
            if (context.useShuangpin() && context.shuangpinProfile()) {
                const auto keys = std::string_view(currentInput).substr(
                    context.selectedLength());
                const auto scope =
                    shuangpinSelectionScope(*context.shuangpinProfile(), keys);
                shuangpinHistory_.forget(text, scope);
            }
        } else {
            shuangpinHistory_.forget(text);
            for (const auto &word : sentence.sentence()) {
                ime_->model()->history().forget(word->word());
                shuangpinHistory_.forget(word->word());
            }
        }
    }
    resetForgetCandidate(inputContext);
    auto nonTaps = std::move(state->nonTapPositions_);
    doReset(inputContext);

    state->context_.type(currentInput);
    state->nonTapPositions_ = std::move(nonTaps);
    updateUI(inputContext);
}

void PinyinEngine::savePins(bool grouped) {
    auto &dirty = grouped ? groupedPinsDirty_ : candidatePinsDirty_;
    const auto &pins = grouped ? groupedPins_ : candidatePins_;
    if (!dirty || !pins)
        return;
    if (StandardPaths::global().safeSave(
            StandardPathsType::PkgData, grouped ? GroupedPinFile : CandidatePinFile,
            [&pins](int fd) {
                OFDStreamBuf buffer(fd);
                std::ostream out(&buffer);
                try {
                    pins->save(out);
                    return static_cast<bool>(out.flush());
                } catch (const std::exception &e) {
                    PINYIN_ERROR() << "Failed to save candidate pins: " << e.what();
                    return false;
                }
            })) {
        dirty = false;
    }
}

void PinyinEngine::updateCustomPhrase(InputContext *inputContext,
                                      const CandidateWord &candidate,
                                      bool remove) {
    const auto *insertable =
        dynamic_cast<const InsertableAsCustomPhraseInterface *>(&candidate);
    if (!insertable)
        return;
    auto phrase = insertable->customPhraseString();
    if (phrase.empty())
        return;
    auto *state = inputContext->propertyFor(&factory_);
    const auto &context = state->context_;
    const auto start = context.selectedLength();
    const auto end =
        context.cursor() > start ? context.cursor() : context.size();
    if (end <= start)
        return;
    const auto code = std::string_view(context.userInput()).substr(start, end - start);
    const auto key = candidatePinKey(*state, code);
    const bool grouped = state->groupedInput_;
    auto &store = grouped ? groupedPins_ : candidatePins_;
    if (!store)
        store.emplace();
    const auto *word = dynamic_cast<const PinyinAbstractCandidateWord *>(&candidate);
    std::string record = word ? std::string(word->pinRecord()) : std::string();
    if (record.empty()) {
        if (const auto *py = dynamic_cast<const PinyinCandidateWord *>(&candidate)) {
            record = context.candidateFullPinyin(
                context.candidatesToCursor()[py->candidateIndex()]);
        }
        record += ':' + phrase;
        // Only evaluate hidden dynamic entries on an explicit re-pin. Keep
        // the original source so settings can still disable or edit it.
        if (const auto *pins = store->lookup(key); pins && !remove) {
            foreachCustomPhrase(customPhrase_, *state, [&](const auto &results) {
                for (const auto &result : results) {
                    if (result.order() <= 0 ||
                        !hiddenCustomPhrase(pins, result.value())) {
                        continue;
                    }
                    if (result.evaluate([this, inputContext](std::string_view name) {
                            return evaluateCustomPhrase(inputContext, name);
                        }) == phrase) {
                        record = "@" + result.value();
                        return false;
                    }
                }
                return true;
            });
        }
    }
    if (record.starts_with('@')) {
        // A source imported after a pin can share the displayed candidate.
        // Remove just its literal and matching reading before applying the
        // source action. Never evaluate a live template a second time here.
        const auto text = candidate.text().toString();
        store->removePhrase(key, ':' + text);
        if (const auto *py = dynamic_cast<const PinyinCandidateWord *>(&candidate)) {
            const auto reading = context.candidateFullPinyin(
                context.candidatesToCursor()[py->candidateIndex()]);
            store->removePhrase(key, reading + ':' + text);
        }
    }
    if (remove) {
        store->removePhrase(key, record);
        if (record.starts_with('@')) {
            store->addPhrase(key, record, -1);
        }
    } else {
        store->pinPhrase(key, record);
    }
    (grouped ? groupedPinsDirty_ : candidatePinsDirty_) = true;
    updateUI(inputContext);
    instance_->eventDispatcher().scheduleWithContext(
        watch(), [this, grouped]() { savePins(grouped); });
}

bool PinyinEngine::handleStrokeFilter(
    KeyEvent &event, const std::shared_future<uint32_t> &keyChr) {
    auto *inputContext = event.inputContext();
    auto candidateList = inputContext->inputPanel().candidateList();
    auto *state = inputContext->propertyFor(&factory_);
    auto *pinyinTabbed = currentPinyinTabbed(inputContext);

    // Any candidate list without PinyinTabbedCandidateList will not be able to
    // enter stroke filter mode.
    if (!pinyinTabbed) {
        return false;
    }

    // Stroke relies on PinyinHelper.
    if (!pinyinhelper()) {
        return false;
    }

    // Only available in normal mode.
    if (state->mode_ != PinyinMode::Normal) {
        return false;
    }

    if (!pinyinTabbed->inStrokeFilterMode()) {
        assert(candidateList);
        if (!candidateList->empty() && candidateList->toBulk() &&
            event.key().checkKeyList(*config_.selectByStroke)) {
            pinyinTabbed->setStrokeFilterMode();
            updateFilter(inputContext);
            handleNextPage(event);

            event.filterAndAccept();
            return true;
        }
        return false;
    }

    // If we are still not in stroke filter mode, return.
    if (!pinyinTabbed->inStrokeFilterMode()) {
        return false;
    }

    event.filterAndAccept();
    // A special case that allow prev page to quit stroke filtering.
    if ((pinyinTabbed->strokeBuffer().empty() &&
         event.key().checkKeyList(*config_.prevPage))) {
        auto candidateList = inputContext->inputPanel().candidateList();
        if (candidateList && candidateList->toPageable() &&
            candidateList->toPageable()->currentPage() <= 1) {
            pinyinTabbed->resetStrokeFilterMode();
            return true;
        }
    }

    if (handleCandidateList(event, keyChr)) {
        return true;
    }
    // Skip all key combination.
    if (event.key().states().testAny(KeyState::SimpleMask)) {
        return true;
    }

    if (event.key().check(FcitxKey_Escape)) {
        pinyinTabbed->resetStrokeFilterMode();
        return true;
    }
    if (event.key().check(FcitxKey_BackSpace)) {
        // Do backspace is stroke is not empty.
        if (!pinyinTabbed->popStroke()) {
            // Exit stroke mode when stroke buffer is empty.
            updateUI(inputContext);
        }
        return true;
    }
    // if it gonna commit something
    auto c = keyChr.get();
    if (!c) {
        return true;
    }

    if (event.key().check(FcitxKey_h) || event.key().check(FcitxKey_p) ||
        event.key().check(FcitxKey_s) || event.key().check(FcitxKey_n) ||
        event.key().check(FcitxKey_z)) {
        static const std::unordered_map<FcitxKeySym, char> strokeMap{
            {FcitxKey_h, '1'},
            {FcitxKey_s, '2'},
            {FcitxKey_p, '3'},
            {FcitxKey_n, '4'},
            {FcitxKey_z, '5'}};
        if (auto iter = strokeMap.find(event.key().sym());
            iter != strokeMap.end()) {
            pinyinTabbed->pushStroke(iter->second);
        }
    }

    return true;
}

bool PinyinEngine::handleForgetCandidate(KeyEvent &event) {
    auto *inputContext = event.inputContext();
    auto candidateList = inputContext->inputPanel().candidateList();
    auto *state = inputContext->propertyFor(&factory_);
    if (state->mode_ == PinyinMode::Normal) {
        if (!state->predictWords_ && candidateList && !candidateList->empty() &&
            candidateList->toBulk() &&
            event.key().checkKeyList(*config_.forgetWord)) {
            resetForgetCandidate(inputContext);
            state->forgetCandidateList_ = std::move(candidateList);
            state->mode_ = PinyinMode::ForgetCandidate;
            updateForgetCandidate(inputContext);
            event.filterAndAccept();
            return true;
        }
        return false;
    }

    if (state->mode_ != PinyinMode::ForgetCandidate) {
        return false;
    }

    event.filterAndAccept();
    // Skip all key combination.
    if (event.key().states().testAny(KeyState::SimpleMask)) {
        return true;
    }

    if (event.key().check(FcitxKey_Escape)) {
        resetForgetCandidate(inputContext);
        updateUI(inputContext);
        return true;
    }
    return true;
}

bool PinyinEngine::handleEnglishWildcard(KeyEvent &event) {
    const auto &key = event.key();
    if ((!key.check(FcitxKey_asterisk) &&
         !key.check(FcitxKey_KP_Multiply)) ||
        !*config_.spellEnabled || !*config_.englishWildcardEnabled) {
        return false;
    }

    auto *inputContext = event.inputContext();
    auto *state = inputContext->propertyFor(&factory_);
    auto &literal = state->literalInput_;
    auto &context = state->context_;
    if (state->mode_ != PinyinMode::Normal) {
        return false;
    }
    const auto isLetter = [](char c) {
        return charutils::islower(c) || charutils::isupper(c);
    };
    const auto hasLetters = [&](const auto &groups) {
        return !groups.empty() &&
               std::ranges::all_of(groups, [&](const auto &group) {
                   return std::ranges::any_of(group, isLetter);
               });
    };
    if (literal.empty()) {
        if (context.empty() || context.cursor() != context.size() ||
            context.selectedLength() || context.nextSyllableOffset() ||
            context.hasSelectedSyllable(context.selectedLength(),
                                        context.size())) {
            return false;
        }
        const auto &input = context.userInput();
        auto text = state->groupedInput_ ? groupedExactText(input) : input;
        auto letters = state->groupedInput_
                           ? groupedEnglishLetters(input, state->groupedKeys_)
                           : std::vector<std::string>{};
        if (!state->groupedInput_) {
            for (const auto c : text) {
                letters.emplace_back(1, charutils::tolower(c));
            }
        }
        if (!hasLetters(letters)) {
            return false;
        }
        if (state->groupedInput_) {
            state->englishGroupedCode_ = input;
        }
        context.clear();
        setGroupedInput(inputContext, false);
        // The compact Pinyin buffer already uses '*' as a private key alias.
        literal.type(text + '*');
        state->englishInput_ = true;
        state->englishInputPrefix_.clear();
        state->englishGroups_ = std::move(letters);
    } else if (!state->englishInput_ || literal.cursor() != literal.size() ||
               !hasLetters(state->englishGroups_) || !literal.type('*')) {
        return false;
    }
    if (auto &code = state->englishGroupedCode_) {
        code->push_back('*');
    }
    state->englishGroups_.emplace_back("*");
    event.filterAndAccept();
    updateUI(inputContext);
    return true;
}

bool PinyinEngine::handlePunc(KeyEvent &event,
                              const std::shared_future<uint32_t> &keyChr) {
    auto *inputContext = event.inputContext();
    auto candidateList = inputContext->inputPanel().candidateList();
    auto *state = inputContext->propertyFor(&factory_);
    if (event.filtered()) {
        return false;
    }
    // if it gonna commit something
    auto c = keyChr.get();
    if (event.key().hasModifier() || !c) {
        // Handle quick phrase with modifier
        if (event.key().check(*config_.quickphraseKey) && quickphrase()) {
            quickphrase()->call<IQuickPhrase::trigger>(inputContext, "", "", "",
                                                       "", Key());
            event.filterAndAccept();
            return true;
        }
        return false;
    }
    if (!state->literalInput_.empty()) {
        inputContext->commitString(preeditCommitString(inputContext));
        doReset(inputContext);
        candidateList.reset();
    }
    if (candidateList && !candidateList->empty()) {
        int idx = std::max(candidateList->cursorIndex(), 0);
        candidateList->candidate(idx).select(inputContext);
    }

    // We can't emit punctuation right now, since it's not yet fully selected.
    // There is an option to split the current input, however, it may not be
    // sane to do so based on the partial input and cursor location. E.g.
    // current input is n|i hao, and you press ",". Candidate will be filtered
    // until "ni", instead of "n". which means you are not inserting "," between
    // n & i. Thus, let's just make it select the default candidate.
    // Also, it can not work with punctuation candidate, or type punc in pair.
    if (!state->context_.empty()) {
        event.filterAndAccept();
        return true;
    }
    // It's a key not handled by engine, just clear the word context.
    // Need to do after candidate selection, so the context is properly reset.
    state->context_.clearContextWords();

    std::string punc;
    std::string puncAfter;
    // skip key pad
    if (c && !event.key().isKeyPad()) {
        auto candidates =
            punctuation()->call<IPunctuation::getPunctuationCandidates>("zh_CN",
                                                                        c);
        auto pushResult = punctuation()->call<IPunctuation::pushPunctuationV2>(
            "zh_CN", inputContext, c);
        if (candidates.size() == 1) {
            std::tie(punc, puncAfter) = pushResult;
        } else if (candidates.size() > 1) {
            updatePuncCandidate(inputContext, utf8::UCS4ToUTF8(c), candidates);
            event.filterAndAccept();
            return true;
        }
    }
    if (!event.isVirtual() && event.key().check(*config_.quickphraseKey) &&
        quickphrase()) {
        auto keyString = utf8::UCS4ToUTF8(c);
        // s is punc or key
        auto output = !punc.empty() ? (punc + puncAfter) : keyString;
        // alt is key or empty
        auto altOutput = !punc.empty() ? keyString : "";
        // if no punc: key -> key (s = key, alt = empty)
        // if there's punc: key -> punc, return -> key (s = punc, alt =
        // key)
        std::string text;
        if (!output.empty()) {
            if (!altOutput.empty()) {
                text = _("Press {} for {} and Return for {}", keyString, output,
                         altOutput);
            } else {
                text = _("Press {} for {}", keyString, output);
            }
        }
        quickphrase()->call<IQuickPhrase::trigger>(
            inputContext, text, "", output, altOutput, *config_.quickphraseKey);
        event.filterAndAccept();
        return true;
    }
    if (!punc.empty()) {
        event.filterAndAccept();
        auto paired = punc + puncAfter;
        if (inputContext->capabilityFlags().test(
                CapabilityFlag::CommitStringWithCursor)) {
            if (size_t length = utf8::lengthValidated(punc);
                length != 0 && length != utf8::INVALID_LENGTH) {
                inputContext->commitStringWithCursor(paired, length);
            } else {
                inputContext->commitString(paired);
            }
        } else {
            inputContext->commitString(paired);
            if (size_t length = utf8::lengthValidated(puncAfter);
                length != 0 && length != utf8::INVALID_LENGTH) {
                for (size_t i = 0; i < length; i++) {
                    inputContext->forwardKey(Key(FcitxKey_Left));
                }
            }
        }
    }
    state->lastIsPunc_ = true;
    return false;
}

bool PinyinEngine::handleCompose(KeyEvent &event) {
    auto *inputContext = event.inputContext();
    auto *state = inputContext->propertyFor(&factory_);
    if (event.key().states().testAny(
            KeyStates{KeyState::Ctrl, KeyState::Super}) ||
        state->mode_ != PinyinMode::Normal) {
        return false;
    }
    auto candidateList = inputContext->inputPanel().candidateList();
    if (event.filtered()) {
        return false;
    }
    auto compose =
        instance_->processComposeString(inputContext, event.key().sym());
    if (!compose) {
        // invalid compose or in the middle of compose.
        event.filterAndAccept();
        return true;
    }
    // Handle the key just like punc select.
    if (!compose->empty()) {
        // Reset predict in case we are in predict.
        resetPredict(inputContext);
        // punc like auto selection.
        auto candidateList = inputContext->inputPanel().candidateList();
        if (candidateList && !candidateList->empty()) {
            candidateList->candidate(0).select(inputContext);
        }
        inputContext->commitString(*compose);
        event.filterAndAccept();
        return true;
    }
    return false;
}

void PinyinEngine::resetPredict(InputContext *inputContext) {
    auto *state = inputContext->propertyFor(&factory_);
    if (!state->predictWords_) {
        return;
    }
    state->predictWords_.reset();
    inputContext->inputPanel().reset();
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

void PinyinEngine::keyEvent(const InputMethodEntry &entry, KeyEvent &event) {
    PINYIN_DEBUG() << "Pinyin receive key: " << event.key() << " "
                   << event.isRelease();
    auto *inputContext = event.inputContext();
    auto *state = inputContext->propertyFor(&factory_);

    const auto sym = event.key().sym();
    const bool legacyGroupedKey =
        sym >= GroupedKeyBase && sym < GroupedKeyBase + GroupedKeys.size();
    const bool representativeGroupedKey =
        sym >= GroupedRepresentativeBase &&
        sym < GroupedRepresentativeBase + GroupedAlphabetSize;
    const bool groupedKey = legacyGroupedKey || representativeGroupedKey;
    const bool groupedMode =
        sym == GroupedModeBase || sym == GroupedModeBase + 1;
    const bool groupedConfig =
        sym >= GroupedConfigBegin && sym < GroupedRepresentativeBase;
    const bool literalKey =
        sym >= GroupedLiteralBase && sym < GroupedLiteralBase + 52;
    const bool exactKey =
        sym >= GroupedExactBase && sym < GroupedExactBase + 26;
    if ((groupedKey || groupedMode || groupedConfig || literalKey ||
         exactKey) &&
        (event.isRelease() || !event.isVirtual() || !isShuangpinEntry(entry) ||
         event.key().hasModifier())) {
        event.filterAndAccept();
        return;
    }
    if (groupedConfig) {
        event.filterAndAccept();
        if (sym == GroupedConfigBegin) {
            state->pendingGroupedKeys_ = std::vector<std::string>{""};
        } else if (auto &pending = state->pendingGroupedKeys_; pending) {
            if (sym >= GroupedConfigCharacterBase &&
                sym < GroupedConfigCharacterBase + GroupedAlphabetSize &&
                pending->size() <= GroupedAlphabetSize &&
                pending->back().size() < GroupedAlphabetSize) {
                const auto index = sym - GroupedConfigCharacterBase;
                pending->back() += index == 26 ? ';' : char('a' + index);
            } else if (sym == GroupedConfigEndGroup &&
                       !pending->back().empty() &&
                       pending->size() <= GroupedAlphabetSize) {
                pending->emplace_back();
            } else if (sym == GroupedConfigCommit && pending->back().empty()) {
                auto groups = std::move(*pending);
                pending.reset();
                groups.pop_back();
                if (validGroupedKeys(
                        groups,
                        ime_->shuangpinProfile()->validInput().contains(';'))) {
                    std::ranges::sort(groups);
                    state->configuredGroupedKeys_ = std::move(groups);
                }
            } else {
                pending.reset();
            }
        }
        return;
    }
    if (!event.isRelease()) {
        state->pendingGroupedKeys_.reset();
    }
    if (groupedMode) {
        handlePuncCandidate(event);
        resetPredict(inputContext);
        state->compactLayout_ = sym == GroupedModeBase + 1;
        // Layout refreshes must not commit a literal composition. A group
        // press switches it back to shuangpin when the user actually types.
        if (state->literalInput_.empty()) {
            setGroupedInput(inputContext, state->compactLayout_);
        }
        state->context_.setCorrectionEnabled(!state->compactLayout_);
        event.filterAndAccept();
        updateUI(inputContext);
        return;
    }

    std::shared_future<uint32_t> keyChr =
        std::async(std::launch::deferred, [sym = event.key().sym()] {
            return Key::keySymToUnicode(sym);
        }).share();
    std::shared_future<std::string> keyStr =
        std::async(std::launch::deferred, [&keyChr] {
            return utf8::UCS4ToUTF8(keyChr.get());
        }).share();

    // 2nd/3rd selection is allowed to be modifier only, handle them before we
    // skip the release.
    if (handle2nd3rdSelection(event)) {
        return;
    }

    // by pass all key release
    if (event.isRelease()) {
        return;
    }

    // Small hack to debug tabbed candidate on desktop.
#if 0
    KeyList list;
    list.push_back(Key(FcitxKey_1, KeyState::Alt));
    list.push_back(Key(FcitxKey_2, KeyState::Alt));
    list.push_back(Key(FcitxKey_3, KeyState::Alt));
    list.push_back(Key(FcitxKey_4, KeyState::Alt));
    list.push_back(Key(FcitxKey_5, KeyState::Alt));
    list.push_back(Key(FcitxKey_6, KeyState::Alt));
    if (auto candidateList = inputContext->inputPanel().candidateList()) {
        if (auto *tabbed = candidateList->toTabbed()) {
            auto actions = tabbed->tabActions();
            if (auto idx = event.key().keyListIndex(list); idx >= 0 && idx < actions.size()) {
                tabbed->triggerTabAction(actions[idx].id());
                event.filterAndAccept();
                return;
            }
        }
    }
#endif

    if (handlePuncCandidate(event)) {
        return;
    }

    // and by pass all modifier
    if (event.key().isModifier()) {
        return;
    }

    if (handleCloudpinyinTrigger(event)) {
        return;
    }

    auto candidateList = inputContext->inputPanel().candidateList();
    bool lastIsPunc = state->lastIsPunc_;
    state->lastIsPunc_ = false;

    if (handleStrokeFilter(event, keyChr)) {
        return;
    }

    if (handleCompose(event)) {
        return;
    }

    if (handleEnglishWildcard(event)) {
        return;
    }

    // handle number key selection and prev/next page/candidate.
    if (handleCandidateList(event, keyChr)) {
        return;
    }

    if (handleForgetCandidate(event)) {
        return;
    }

    // In prediction, as long as it's not candidate selection, clear, then
    // fallback
    // to remaining operation.
    if (state->predictWords_) {
        resetPredict(inputContext);
        if (event.key().check(FcitxKey_Escape) ||
            (event.key().check(FcitxKey_BackSpace) &&
             (*config_.backspaceBehaviorOnPrediction ==
                  BackspaceBehaviorOnPrediction::OnlyClearCandidates ||
              (*config_.backspaceBehaviorOnPrediction ==
                   BackspaceBehaviorOnPrediction::
                       BackspaceWhenNotUsingOnScreenKeyboard &&
               event.isVirtual()))) ||
            event.key().check(FcitxKey_Delete)) {
            event.filterAndAccept();
            return;
        }
    }

    if (groupedKey) {
        event.filterAndAccept();
        state->compactLayout_ = true;
        if (state->englishInput_) {
            std::string letters;
            if (legacyGroupedKey) {
                letters = GroupedKeys[sym - GroupedKeyBase];
            } else {
                const auto index = sym - GroupedRepresentativeBase;
                const auto representative = index == 26 ? ';' : char('a' + index);
                const auto found = std::ranges::find_if(
                    state->configuredGroupedKeys_, [representative](const auto &group) {
                        return group.front() == representative;
                    });
                if (found == state->configuredGroupedKeys_.end()) {
                    return;
                }
                letters = *found;
            }
            std::erase_if(letters, [](char c) { return !charutils::islower(c); });
            if (letters.empty()) {
                return;
            }
            const auto cursor = state->literalInput_.cursor();
            // The placeholder has one editing position, but is never offered
            // or committed as an arbitrary representative letter.
            if (state->literalInput_.type(letters.size() == 1 ? letters : "*")) {
                editNonTapPositions(*state, cursor, 0, 1);
                updateEnglishInput(*state, cursor, 0, 1, std::move(letters));
            }
            updateUI(inputContext);
            return;
        }
        char chr;
        if (legacyGroupedKey) {
            state->configuredGroupedKeys_ = defaultGroupedKeys();
            setGroupedInput(inputContext, true, &defaultGroupedKeys());
            chr = GroupedKeys[sym - GroupedKeyBase].front();
        } else {
            const auto index = sym - GroupedRepresentativeBase;
            chr = index == 26 ? ';' : char('a' + index);
            if (std::ranges::none_of(state->configuredGroupedKeys_,
                                     [chr](const auto &group) {
                                         return group.front() == chr;
                                     })) {
                return;
            }
            setGroupedInput(inputContext, true);
            if (std::ranges::none_of(state->groupedKeys_,
                                     [chr](const auto &group) {
                                         return group.front() == chr;
                                     })) {
                return;
            }
        }
        state->context_.setCorrectionEnabled(false);
        const auto profile = state->context_.shuangpinProfile();
        if ((state->context_.empty() &&
             profile->validInitial().contains(chr)) ||
            (!state->context_.empty() && profile->validInput().contains(chr))) {
            const auto cursor = state->context_.cursor();
            if (state->context_.type(std::string(1, chr))) {
                editNonTapPositions(*state, cursor, 0, 1);
            }
            updateUI(inputContext);
        }
        return;
    }
    if (exactKey && !state->englishInput_ && state->literalInput_.empty()) {
        event.filterAndAccept();
        if (!state->compactLayout_) {
            return;
        }
        setGroupedInput(inputContext, true);
        state->context_.setCorrectionEnabled(false);
        const auto key = GroupedExactCharacters[sym - GroupedExactBase];
        // An exact letter is editable input even when this scheme cannot
        // start a syllable with it. Do not discard it with validInitial().
        const auto cursor = state->context_.cursor();
        if (state->context_.type(std::string(1, key))) {
            editNonTapPositions(*state, cursor, 0, 1);
        }
        updateUI(inputContext);
        return;
    }
    if (literalKey || exactKey) {
        event.filterAndAccept();
        if (!state->compactLayout_) {
            return;
        }
        const auto index =
            sym - (exactKey ? GroupedExactBase : GroupedLiteralBase);
        const char letter = index < 26 ? 'a' + index : 'A' + index - 26;
        if (literalKey && !state->englishInput_ &&
            state->literalInput_.empty() && !state->context_.empty() &&
            state->context_.hasSelectedSyllable(
                state->context_.selectedLength(), state->context_.size())) {
            const auto cursor = state->context_.cursor();
            if (state->context_.type(std::string(1, letter))) {
                editNonTapPositions(*state, cursor, 0, 1, true);
            }
            updateUI(inputContext);
            return;
        }
        const bool startsEnglish =
            state->context_.empty() && state->literalInput_.empty();
        bool startsGroupedEnglish = false;
        // Popup letters extend composing text. Only punctuation commits it.
        if (!state->context_.empty()) {
            const auto &context = state->context_;
            const auto selected = context.selectedLength();
            const auto allRemaining =
                std::string_view(context.userInput()).substr(selected);
            const auto cursorBefore =
                context.cursor() > selected ? context.cursor() - selected : 0;
            const auto beforeCursor = allRemaining.substr(
                0, std::min(cursorBefore, allRemaining.size()));
            const auto prefix = context.selectedSentence();
            const bool semicolon =
                state->groupedInput_ &&
                state->groupedSourceProfile_->validInput().contains(';');
            // An interior insertion preserves the existing raw code and
            // cursor instead of reinterpreting its ambiguous groups.
            const bool hasGroupedCode =
                state->groupedInput_ && selected == 0 &&
                context.cursor() == context.size() &&
                context.nextSyllableOffset() == selected && prefix.empty() &&
                !context.hasSelectedSyllable(selected, context.size()) &&
                !allRemaining.empty() &&
                std::ranges::all_of(allRemaining, [](char chr) {
                    return charutils::islower(chr) || groupedExactLetter(chr);
                });
            startsGroupedEnglish = hasGroupedCode && index < 26;
            const auto literalCode = [&](std::string_view code) {
                if (!state->groupedInput_) {
                    return std::string(code);
                }
                auto text = groupedInputText(code, state->groupedKeys_, semicolon);
                // These are presentation separators, not typed spaces.
                std::erase(text, ' ');
                return text;
            };
            const auto text = startsGroupedEnglish
                                  ? groupedExactText(allRemaining)
                                  : prefix + literalCode(allRemaining);
            const auto cursor =
                startsGroupedEnglish
                    ? std::min(cursorBefore, allRemaining.size())
                    : utf8::length(prefix) + utf8::length(literalCode(beforeCursor));
            const bool cursorAtEnd = context.selectedLength() == 0 &&
                                     context.cursor() == context.size();
            auto migratedEnglishGroups =
                startsGroupedEnglish
                    ? groupedEnglishLetters(allRemaining, state->groupedKeys_)
                    : std::vector<std::string>{};
            if (hasGroupedCode) {
                state->englishGroupedCode_ = allRemaining;
            }
            state->context_.clear();
            setGroupedInput(inputContext, false);
            state->literalInput_.type(text);
            state->literalInput_.setCursor(cursor);
            if (startsGroupedEnglish) {
                state->englishInput_ = true;
                state->englishInputPrefix_.clear();
                state->englishGroups_ = std::move(migratedEnglishGroups);
            } else if (cursorAtEnd) {
                state->englishInput_ = true;
                state->englishInputPrefix_ = text;
                state->englishGroups_.clear();
            }
        } else if (state->literalInput_.empty()) {
            setGroupedInput(inputContext, false);
        }
        if (startsEnglish) {
            state->englishGroupedCode_.emplace();
            state->englishInput_ = true;
            state->englishInputPrefix_.clear();
        }
        const auto cursor = state->literalInput_.cursor();
        if (state->literalInput_.type(letter) && state->englishInput_) {
            editNonTapPositions(*state, cursor, 0, 1, literalKey);
            updateEnglishInput(*state, cursor, 0, 1, {},
                               exactKey ? GroupedExactCharacters[index] : letter);
        }
        updateUI(inputContext);
        return;
    }
    const bool nonTapLetter = event.isVirtual() &&
                              event.origKey().states().test(NonTapLetter);
    // Keep capitalized English inside the current IM and onscreen layout.
    if (event.key().isUAZ() && state->context_.empty() &&
        state->literalInput_.empty()) {
        setGroupedInput(inputContext, false);
        state->englishInput_ = true;
        state->englishGroups_ = {std::string(1, charutils::tolower(keyChr.get()))};
        state->literalInput_.type(keyStr.get());
        editNonTapPositions(*state, 0, 0, 1, nonTapLetter);
        event.filterAndAccept();
        updateUI(inputContext);
        return;
    }
    if (state->groupedInput_ && (event.key().isLAZ() || event.key().isUAZ() ||
                                 event.key().check(FcitxKey_semicolon))) {
        setGroupedInput(inputContext, false);
    }
    if (event.key().isLAZ() || event.key().isUAZ() ||
        event.key().check(FcitxKey_semicolon)) {
        state->context_.setCorrectionEnabled(!event.isVirtual() ||
                                             !state->compactLayout_);
    }

    auto checkSp = [&keyChr](const KeyEvent &event, PinyinState *state) {
        auto shuangpinProfile = state->context_.shuangpinProfile();
        if (!state->context_.useShuangpin() || !shuangpinProfile ||
            !event.key().isSimple()) {
            return false;
        }
        // event.key().isSimple() make sure the return value is within range of
        // char.
        char chr = keyChr.get();
        // The compact layout uses punctuation and digits as private exact-key
        // aliases. They are decoded only from the private exact-key protocol;
        // a normal comma or period key must continue through punctuation
        // handling instead of becoming the alias letters k or m.
        if (state->groupedInput_ &&
            GroupedExactCharacters.find(chr) != std::string_view::npos) {
            return false;
        }
        return (!state->context_.empty() &&
                shuangpinProfile->validInput().contains(chr)) ||
               (state->context_.empty() &&
                shuangpinProfile->validInitial().contains(chr));
    };

    if (state->literalInput_.empty() && !event.key().hasModifier() &&
        quickphrase() && !quickphraseTriggerRegex_.empty() &&
        !keyStr.get().empty() && state->context_.selectedLength() == 0 &&
        state->context_.cursor() == state->context_.size()) {
        // Group and swipe events return above. Only a normal trigger key
        // should test a complete, unambiguous compact buffer against regexes.
        const auto &raw = state->context_.userInput();
        std::optional<std::string> compact;
        if (state->groupedInput_ && !raw.empty() &&
            !state->context_.hasSelectedSyllable(0, raw.size())) {
            compact = exactGroupedCode(raw, state->groupedKeys_);
        }
        if (!state->groupedInput_ || compact) {
            const auto &origin = compact ? *compact : raw;
            const auto text = stringutils::concat(origin, keyStr.get());
            if (std::ranges::any_of(quickphraseTriggerRegex_,
                                    [&](const auto &reg) {
                                        return std::regex_search(text, reg);
                                    })) {
                // QuickPhraseState caps its buffer at 30 Unicode characters.
                // Its void setter rejects the entire string on overflow, so
                // consume the trigger without discarding the composition.
                constexpr size_t quickPhraseCapacity = 30;
                if (utf8::lengthValidated(text) > quickPhraseCapacity) {
                    event.filterAndAccept();
                    return;
                }
                // QuickPhrase compares the visible buffer on backspace, while
                // the decoder must resume with the original group/swipe bytes.
                const auto saved = raw;
                const auto nonTaps = state->nonTapPositions_;
                const auto profile = compact ? state->groupedProfile_ : nullptr;
                doReset(inputContext);
                quickphrase()->call<IQuickPhrase::trigger>(inputContext, "", "",
                                                           "", "", Key());
                quickphrase()->call<IQuickPhrase::setBufferWithRestoreCallback>(
                    inputContext, text, compact ? *compact : saved,
                    [this, saved, profile, nonTaps](InputContext *ic,
                                           const std::string &) {
                        if (this->instance()->inputMethodEngine(ic) == this) {
                            auto *state = ic->propertyFor(&factory_);
                            // Never feed compact protocol bytes to a new
                            // layout.
                            if (profile &&
                                (!state->groupedInput_ ||
                                 state->groupedProfile_ != profile)) {
                                return;
                            }
                            doReset(ic);
                            state->context_.type(saved);
                            state->nonTapPositions_ = nonTaps;
                            updateUI(ic);
                        }
                    });
                event.filterAndAccept();
                return;
            }
        }
    }

    const bool literalInput = !state->literalInput_.empty();
    InputBuffer &buffer = literalInput ? state->literalInput_ : state->context_;
    const auto originalSize = buffer.size();
    const auto originalCursor = buffer.cursor();
    const auto selectedLength =
        literalInput ? 0 : state->context_.selectedLength();
    if (event.key().isLAZ() || event.key().isUAZ() ||
        (event.key().check(FcitxKey_apostrophe) &&
         (!state->context_.empty() || literalInput)) ||
        (literalInput && state->englishInput_ && !event.key().hasModifier() &&
         ((keyChr.get() >= '0' && keyChr.get() <= '9') ||
          event.key().check(FcitxKey_minus))) ||
        checkSp(event, state)) {
        // first v, use it to trigger quickphrase
        if (!literalInput && *config_.useVAsQuickphrase && quickphrase() &&
            state->context_.empty()) {
            const bool isSp = state->context_.useShuangpin();
            if ((event.key().check(FcitxKey_v) && !isSp) ||
                (event.key().check(FcitxKey_V) && isSp)) {
                const std::string leadingString =
                    Key::keySymToUTF8(event.key().sym());

                quickphrase()->call<IQuickPhrase::trigger>(
                    inputContext, "", leadingString, "", "",
                    Key(FcitxKey_None));
                event.filterAndAccept();
                return;
            }
        }
        event.filterAndAccept();
        if (!buffer.type(keyStr.get())) {
            return;
        }
    } else if (!buffer.empty()) {
        // Ctrl edits operate on the visible syllables. After cancelling a
        // selection the old candidate list no longer describes this input.
        const auto syllableBoundary = [&](bool forward) -> int {
            if (literalInput) {
                return forward ? static_cast<int>(buffer.size()) : 0;
            }
            if (selectedLength == state->context_.selectedLength()) {
                std::vector<libime::PinyinPreeditSyllable> spans;
                preeditWithCursor(inputContext, false, &spans);
                for (const auto &span : spans) {
                    if (forward && span.from <= originalCursor &&
                        originalCursor < span.to) {
                        return span.to;
                    }
                    if (!forward && span.from < originalCursor &&
                        originalCursor <= span.to) {
                        return span.from;
                    }
                }
            }
            return forward ? state->context_.pinyinAfterCursor()
                           : state->context_.pinyinBeforeCursor();
        };
        if (event.key().check(FcitxKey_BackSpace)) {
            if (!literalInput && state->context_.cancelSyllable()) {
                // Undo the latest syllable confirmation before deleting keys.
            } else if (*config_.useBackSpaceToUnselect &&
                       selectedLength) {
                state->context_.cancel();
            } else {
                buffer.backspace();
            }
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Delete) ||
                   event.key().check(FcitxKey_KP_Delete)) {
            buffer.del();
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_BackSpace, KeyState::Ctrl)) {
            if (!literalInput && buffer.cursor() == selectedLength) {
                state->context_.cancel();
            }
            const auto cursor = syllableBoundary(false);
            if (cursor >= 0) {
                buffer.erase(cursor, buffer.cursor());
            }
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Delete, KeyState::Ctrl) ||
                   event.key().check(FcitxKey_KP_Delete, KeyState::Ctrl)) {
            const auto cursor = syllableBoundary(true);
            if (cursor >= 0 &&
                static_cast<size_t>(cursor) <= buffer.size()) {
                buffer.erase(buffer.cursor(), cursor);
            }
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Home) ||
                   event.key().check(FcitxKey_KP_Home)) {
            buffer.setCursor(selectedLength);
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_End) ||
                   event.key().check(FcitxKey_KP_End)) {
            buffer.setCursor(buffer.size());
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Left) ||
                   event.key().check(FcitxKey_KP_Left)) {
            if (!literalInput && buffer.cursor() == selectedLength) {
                state->context_.cancel();
            }
            auto cursor = buffer.cursor();
            if (cursor > 0) {
                buffer.setCursor(cursor - 1);
            }
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Right) ||
                   event.key().check(FcitxKey_KP_Right)) {
            auto cursor = buffer.cursor();
            if (cursor < buffer.size()) {
                buffer.setCursor(cursor + 1);
            }
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Left, KeyState::Ctrl) ||
                   event.key().check(FcitxKey_KP_Left, KeyState::Ctrl)) {
            if (!literalInput && buffer.cursor() == selectedLength) {
                state->context_.cancel();
            }
            const auto cursor = syllableBoundary(false);
            if (cursor >= 0) {
                buffer.setCursor(cursor);
            }
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Right, KeyState::Ctrl) ||
                   event.key().check(FcitxKey_KP_Right, KeyState::Ctrl)) {
            const auto cursor = syllableBoundary(true);
            if (cursor >= 0 &&
                static_cast<size_t>(cursor) <= buffer.size()) {
                buffer.setCursor(cursor);
            }
            event.filterAndAccept();
        } else if (event.key().check(FcitxKey_Escape)) {
            buffer.clear();
            event.filterAndAccept();
        } else if (event.key().checkKeyList(*config_.commitRawInput)) {
            // Key normalization can remove Shift from keypad Enter.
            const auto originalKey = event.origKey();
            const bool plainEnter = originalKey.check(FcitxKey_Return) ||
                                    originalKey.check(FcitxKey_KP_Enter);
            if (plainEnter && !state->compactLayout_ && !state->groupedInput_) {
                commitCandidate(inputContext, preeditCommitString(inputContext), false, true);
            } else {
                commitCandidate(inputContext, preeditCommitString(
                    inputContext, originalKey.states().test(KeyState::Shift)), false, true);
            }
            buffer.clear();
            state->context_.clearContextWords();
            event.filterAndAccept();
        } else if (auto maybeIdx =
                       selectCharFromCandidateIndex(event.key(), config_)) {
            do {
                if (!candidateList || candidateList->empty() ||
                    candidateList->cursorIndex() < 0) {
                    break;
                }
                auto idx = maybeIdx.value();
                const auto &candidate =
                    candidateList->candidate(candidateList->cursorIndex());
                auto str = candidate.text().toStringForCommit();
                // Validate string and length.
                auto len = utf8::lengthValidated(str);
                if (len == utf8::INVALID_LENGTH || len == 0) {
                    break;
                }
                if (idx < 0) {
                    idx = len - 1;
                }
                if (static_cast<size_t>(idx) >= len) {
                    break;
                }
                // Get idx-th char.
                const std::string_view chr =
                    std::next(utf8::MakeUTF8CharRange(str).begin(), idx).view();
                if (literalInput) {
                    inputContext->commitString(std::string(chr));
                    doReset(inputContext);
                    event.filterAndAccept();
                    return;
                }
                auto segmentLength =
                    state->context_.size() - state->context_.selectedLength();
                const auto *pyCandidate =
                    dynamic_cast<const PinyinCandidateWord *>(&candidate);
                if (pyCandidate) {
                    const auto &contextCandidates =
                        state->context_.candidatesToCursor();
                    if (static_cast<size_t>(pyCandidate->candidateIndex()) <
                        contextCandidates.size()) {
                        const auto &sentence =
                            contextCandidates[pyCandidate->candidateIndex()]
                                .sentence();
                        const auto candidateSegmentLength =
                            sentence.back()->to()->index();
                        segmentLength =
                            std::min(segmentLength, candidateSegmentLength);
                    }
                }
                state->context_.selectCustom(segmentLength, chr);
                event.filterAndAccept();
            } while (false);
        }
    } else if (event.key().check(FcitxKey_BackSpace)) {
        if (lastIsPunc) {
            const std::string &puncStr =
                punctuation()->call<IPunctuation::cancelLast>("zh_CN",
                                                              inputContext);
            if (!puncStr.empty()) {
                // forward the original key is the best choice.
                state->cancelLastEvent_ = instance()->eventLoop().addTimeEvent(
                    CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 3000, 1,
                    [this, ref = inputContext->watch(),
                     puncStr = puncStr](EventSourceTime *, uint64_t) {
                        if (auto *inputContext = ref.get()) {
                            inputContext->commitString(puncStr);
                            auto *state = inputContext->propertyFor(&factory_);
                            state->cancelLastEvent_.reset();
                        }
                        return true;
                    });
                event.filter();
                return;
            }
        }
    }
    if (buffer.size() != originalSize) {
        const auto from = std::min(buffer.cursor(), originalCursor);
        const auto common = std::min(buffer.size(), originalSize);
        const auto removed = originalSize - common;
        const auto inserted = buffer.size() - common;
        editNonTapPositions(*state, from, removed, inserted, nonTapLetter);
        if (literalInput && state->englishInput_) {
            updateEnglishInput(*state, from, removed, inserted);
        }
    }
    if (handlePunc(event, keyChr)) {
        return;
    }

    if (event.filtered() && event.accepted()) {
        updateUI(inputContext);
    }
}

void PinyinEngine::setSubConfig(const std::string &path,
                                const RawConfig &config) {
    FCITX_UNUSED(config);
    if (path == "dictmanager") {
        loadExtraDict();
    } else if (path == "clearuserdict") {
        ime_->dict()->clear(libime::PinyinDictionary::UserDict);
    } else if (path == "clearalldict") {
        ime_->dict()->clear(libime::PinyinDictionary::UserDict);
        ime_->model()->history().clear();
        shuangpinHistory_.clear();
        shuangpinPlacements_.clear();
    } else if (path == "customphrase") {
        loadCustomPhrase();
    }
}

void PinyinEngine::reset(const InputMethodEntry & /*entry*/,
                         InputContextEvent &event) {
    auto *inputContext = event.inputContext();
    doReset(inputContext);
}

void PinyinEngine::selectEnglishCandidate(InputContext *inputContext,
                                          const std::string &text,
                                          std::string word) {
    commitCandidate(inputContext, text);
    doReset(inputContext);

    auto *state = inputContext->propertyFor(&factory_);
    if (shouldLearn(inputContext)) {
        state->lastEnglishCommit_ = word;
        state->context_.setContextWordsWithPinyin({{word, ""}});
        ime_->model()->history().addWithCode({{word, ""}});
    }

    if (*config_.predictionEnabled) {
        state->predictWords_ = std::vector<libime::HistoryBigram::WordWithCode>{
            {word, ""}};
        updatePredict(inputContext);
    }
}

void PinyinEngine::doReset(InputContext *inputContext) const {
    auto *state = inputContext->propertyFor(&factory_);
    state->literalInput_.clear();
    state->nonTapPositions_.clear();
    state->englishInput_ = false;
    state->englishGroupedCode_.reset();
    state->englishInputPrefix_.clear();
    state->lastEnglishCommit_.clear();
    state->englishGroups_.clear();
    state->englishInputPrefix_.clear();
    state->lastEnglishCommit_.clear();
    state->pendingGroupedKeys_.reset();
    state->pendingShuangpinSelection_.reset();
    resetForgetCandidate(inputContext);
    state->mode_ = PinyinMode::Normal;
    state->selections_.clear();
    state->context_.clear();
    state->context_.clearContextWords();
    state->predictWords_.reset();
    inputContext->inputPanel().reset();
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
    // state->lastIsPunc_ = false;

    state->keyReleased_ = -1;
    state->keyReleasedIndex_ = -2;
    instance_->resetCompose(inputContext);
}

void PinyinEngine::save() {
    // Shutdown can precede the deferred save queued by the last action.
    savePins(true);
    savePins(false);
    safeSaveAsIni(globalConfig_, "conf/pinyin.conf");
    RawConfig placements;
    for (const auto &[scope, placement] : shuangpinPlacements_) {
        placements[scope] =
            placement == ShuangpinCorrectionPlacement::AfterLegal ? "AfterLegal"
            : placement == ShuangpinCorrectionPlacement::Deferred ? "Deferred"
                                                                  : "Default";
    }
    safeSaveAsIni(placements, StandardPathsType::PkgData,
                  "pinyin/shuangpin-placement.conf");
    const auto &standardPath = StandardPaths::global();
    standardPath.safeSave(
        StandardPathsType::PkgData, "pinyin/user.dict", [this](int fd) {
            OFDStreamBuf buffer(fd);
            std::ostream out(&buffer);
            try {
                ime_->dict()->save(libime::PinyinDictionary::UserDict, out,
                                   libime::PinyinDictFormat::Binary);
                return static_cast<bool>(out);
            } catch (const std::exception &e) {
                PINYIN_ERROR() << "Failed to save pinyin dict: " << e.what();
                return false;
            }
        });
    standardPath.safeSave(
        StandardPathsType::PkgData, "pinyin/user.history", [this](int fd) {
            OFDStreamBuf buffer(fd);
            std::ostream out(&buffer);
            try {
                ime_->model()->save(out);
                return true;
            } catch (const std::exception &e) {
                PINYIN_ERROR() << "Failed to save pinyin history: " << e.what();
                return false;
            }
        });
    standardPath.safeSave(
        StandardPathsType::PkgData, "pinyin/shuangpin.history", [this](int fd) {
            OFDStreamBuf buffer(fd);
            std::ostream out(&buffer);
            try {
                shuangpinHistory_.save(out);
                return static_cast<bool>(out);
            } catch (const std::exception &e) {
                PINYIN_ERROR() << "Failed to save shuangpin selection history: "
                               << e.what();
                return false;
            }
        });
}

std::string PinyinEngine::subMode(const InputMethodEntry &entry,
                                  InputContext &inputContext) {
    FCITX_UNUSED(inputContext);
    if (isCustomShuangpinEntry(entry.uniqueName()) &&
        *config_.showShuangpinMode) {
        if (auto profile = ime_->shuangpinProfile();
            profile && !profile->name().empty()) {
            return profile->name();
        }
        return _("Custom Shuangpin");
    }
    if (builtinShuangpinProfileForEntry(entry.uniqueName()) &&
        *config_.showShuangpinMode) {
        return entry.name();
    }
    if (entry.uniqueName() == ShuangpinUniqueName &&
        *config_.showShuangpinMode) {
        return ShuangpinProfileEnumI18NAnnotation::toString(
            *config_.shuangpinProfile);
    }
    return {};
}

const Configuration *PinyinEngine::getConfig() const { return &globalConfig_; }

const Configuration *
PinyinEngine::getConfigForInputMethod(const InputMethodEntry &entry) const {
    // Each pinyin/shuangpin input method owns an independent configuration,
    // seeded from the addon defaults on first access.
    if (isPerImConfigEntry(entry)) {
        return &ensurePerImConfig(entry.uniqueName());
    }
    return &globalConfig_;
}

void PinyinEngine::invokeActionImpl(const InputMethodEntry &entry,
                                    InvokeActionEvent &event) {
    auto *inputContext = event.inputContext();
    auto *state = inputContext->propertyFor(&factory_);
    auto &context = state->context_;
    auto &inputPanel = inputContext->inputPanel();
    if (event.cursor() < 0 ||
        event.action() != InvokeActionEvent::Action::LeftClick ||
        !inputContext->capabilityFlags().test(CapabilityFlag::Preedit)) {
        InputMethodEngineV3::invokeActionImpl(entry, event);
        return;
    }
    auto [clientPreedit, _] = this->preedit(inputContext);

    auto preedit = clientPreedit.toString();
    size_t cursor = event.cursor();
    if (inputPanel.clientPreedit().toString() != clientPreedit.toString() ||
        inputPanel.clientPreedit().cursor() != clientPreedit.cursor() ||
        cursor > utf8::length(preedit)) {
        InputMethodEngineV3::invokeActionImpl(entry, event);
        return;
    }

    event.filter();

    if (!state->literalInput_.empty()) {
        if (hasEnglishGroups(*state) &&
            !highlightedCandidate(inputContext)) {
            // Unmatched ambiguous keys expand to [letters] in the preedit.
            // A click within a group stays before that editing position.
            size_t displayOffset = 0;
            size_t position = 0;
            for (const auto &letters : state->englishGroups_) {
                const auto width = letters.size() == 1 ? 1 : letters.size() + 2;
                if (displayOffset + width > cursor) {
                    break;
                }
                displayOffset += width;
                ++position;
            }
            cursor = position;
        }
        state->literalInput_.setCursor(cursor);
        updateUI(inputContext);
        return;
    }

    auto selectedSentence = context.selectedSentence();
    // The logic here need to match ::preedit()
    switch (*config_.preeditMode) {
    case PreeditMode::No:
        break;
    case PreeditMode::ComposingPinyin:
        if (utf8::length(selectedSentence) > cursor) {
            // If cursor is with in selected sentence range, cancel until cursor
            // is covered.
            do {
                context.cancel();
            } while (utf8::length(context.selectedSentence()) > cursor);
            context.setCursor(context.selectedLength());
        } else {
            // Probe offsets without moving the real cursor: moving it would
            // rebuild candidatesToCursor() under the old highlight index.
            auto position = context.selectedLength();
            while (position < context.size()) {
                const auto [text, offset] = this->preeditWithCursor(
                    inputContext, false, nullptr, position + 1);
                const auto displayed =
                    utf8::length(text.begin(), text.begin() + offset);
                if (displayed > cursor) {
                    break;
                }
                ++position;
                if (displayed == cursor) {
                    break;
                }
            }
            context.setCursor(position);
        }
        break;
    case PreeditMode::CommitPreview:
        if (utf8::length(selectedSentence) > cursor) {
            do {
                context.cancel();
            } while (utf8::length(context.selectedSentence()) > cursor);
        }
        break;
    }
    updateUI(inputContext);
}

void PinyinEngine::cloudPinyinSelected(InputContext *inputContext,
                                       const std::string &selected,
                                       const std::string &word,
                                       const std::string &fullPinyin) {
    auto *state = inputContext->propertyFor(&factory_);
    auto result = matchCloudPinyin(
        state->context_, selected, word,
        state->groupedInput_ ? std::make_optional<std::string_view>(fullPinyin)
                             : std::nullopt);
    if (result.has_value()) {
        // if pinyin is not valid, it may throw
        try {
            // If somehow all segments are consumed by matchCloudPinyin.
            // Though it's quite unlikely, but we should still handle it.
            if (!result->word.empty() && !result->fullPinyin.empty()) {
                auto encodedPinyin =
                    libime::PinyinEncoder::encodeFullPinyinWithFlags(
                        result->fullPinyin, libime::PinyinFuzzyFlag::VE_UE);
                PINYIN_DEBUG() << "Cloud pinyin saves word: " << result->word
                               << " " << result->fullPinyin;
                result->context.push_back(libime::HistoryBigram::WordWithCode{
                    std::string(result->word),
                    std::string(encodedPinyin.data(), encodedPinyin.size())});
            }
            if (shouldLearn(inputContext)) {
                if (!result->word.empty() && !result->fullPinyin.empty()) {
                    ime_->dict()->addWord(libime::PinyinDictionary::UserDict,
                                          result->fullPinyin, result->word);
                }
                ime_->model()->history().addWithCode(result->context);
            }
        } catch (const std::exception &e) {
            PINYIN_DEBUG() << "Failed to save cloudpinyin: " << e.what();
            result.reset();
        }
    }
    state->context_.clear();
    state->nonTapPositions_.clear();
    commitCandidate(inputContext, selected + word);
    state->selections_.clear();
    inputContext->inputPanel().reset();
    if (result.has_value()) {
        if (*config_.keepCurrentContext) {
            state->context_.appendContextWordsWithPinyin(result->context);
        }
        if (*config_.predictionEnabled) {
            state->predictWords_ = std::move(result->context);
            updatePredict(inputContext);
        }
    } else {
        state->context_.clearContextWords();
        resetPredict(inputContext);
    }
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

} // namespace fcitx
