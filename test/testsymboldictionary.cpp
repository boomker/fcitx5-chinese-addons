#include "../im/pinyin/symboldictionary.h"
#include <cstdlib>
#include <fcitx-utils/log.h>
#include <fstream>
#include <sstream>
#include <string_view>

using namespace fcitx;

constexpr std::string_view testInput = R"TEST(
AAA BBB
"CDEF G" H
X "Y Z"
"Y""12"
"Y" "34"
"Y" "56"
)TEST";

void test_basic() {
    std::stringstream ss;

    ss << testInput;

    SymbolDict dict;
    dict.load(ss);
    auto *result = dict.lookup("P");
    FCITX_ASSERT(!result);

    result = dict.lookup("AAA");
    FCITX_ASSERT(*result == std::vector<std::string>{"BBB"});

    result = dict.lookup("CDEF G");
    FCITX_ASSERT(*result == std::vector<std::string>{"H"});

    result = dict.lookup("Y");
    FCITX_ASSERT(*result == std::vector<std::string>{"34", "56"});

    result = dict.lookup("X");
    FCITX_ASSERT(*result == std::vector<std::string>{"Y Z"});
}

void test_flags(const char *region, const std::vector<std::string> &expected) {
    setenv("FCITX_FLAG_REGION", region, 1);
    std::stringstream ss;
    ss << "旗帜 🎌\n旗帜 🚩\n旗帜 🏳️\n旗帜 🇨🇳\n旗帜 🎌\n"
          "旗幟 🎌\n旗子 🚩\n日本 🇯🇵\n";
    SymbolDict dict;
    dict.load(ss);
    FCITX_ASSERT(*dict.lookup("旗帜") == expected);
    FCITX_ASSERT(*dict.lookup("旗幟") ==
                 std::vector<std::string>{expected[0], expected[1], "🎌"});
    FCITX_ASSERT(*dict.lookup("旗子") ==
                 std::vector<std::string>{expected[0], expected[1], "🚩"});
    FCITX_ASSERT(*dict.lookup("日本") == std::vector<std::string>{"🇯🇵"});
    FCITX_ASSERT(!dict.lookup("国旗"));
}

void test_recent_flags() {
    setenv("FCITX_FLAG_REGION", "CN", 1);
    std::stringstream ss;
    ss << "旗帜 🎌\n旗帜 🚩\n旗幟 🎌\n旗子 🚩\n日本 🇯🇵\n";
    SymbolDict dict;
    dict.load(ss);
    setenv("FCITX_RECENT_FLAG_REGION", "GB", 1);
    const auto *simplified = dict.lookup("旗帜");
    const auto *traditional = dict.lookup("旗幟");
    FCITX_ASSERT(*simplified ==
                 std::vector<std::string>{"🇬🇧", "🏳️", "🇨🇳", "🎌", "🚩"});
    FCITX_ASSERT(*traditional ==
                 std::vector<std::string>{"🇬🇧", "🏳️", "🇨🇳", "🎌"});
    FCITX_ASSERT(*dict.lookup("旗子") ==
                 std::vector<std::string>{"🇬🇧", "🏳️", "🇨🇳", "🚩"});
    FCITX_ASSERT(*dict.lookup("日本") == std::vector<std::string>{"🇯🇵"});
    setenv("FCITX_RECENT_FLAG_REGION", "TW", 1);
    FCITX_ASSERT(*dict.lookup("旗帜") ==
                 std::vector<std::string>{"🇹🇼", "🏳️", "🇨🇳", "🎌", "🚩"});
    setenv("FCITX_RECENT_FLAG_REGION", "CN", 1);
    FCITX_ASSERT(*dict.lookup("旗帜") ==
                 std::vector<std::string>{"🇨🇳", "🏳️", "🎌", "🚩"});
    setenv("FCITX_RECENT_FLAG_REGION", "invalid", 1);
    FCITX_ASSERT(*dict.lookup("旗帜") ==
                 std::vector<std::string>{"🏳️", "🇨🇳", "🎌", "🚩"});
    unsetenv("FCITX_RECENT_FLAG_REGION");
    FCITX_ASSERT(*dict.lookup("旗帜") ==
                 std::vector<std::string>{"🏳️", "🇨🇳", "🎌", "🚩"});
    setenv("FCITX_RECENT_FLAG_REGION", "GB", 1);
    std::stringstream reloaded;
    reloaded << "旗帜 🚩\n";
    dict.load(reloaded);
    FCITX_ASSERT(*dict.lookup("旗帜") ==
                 std::vector<std::string>{"🇬🇧", "🏳️", "🇨🇳", "🚩"});
}

int main() {
    const auto *savedRecent = std::getenv("FCITX_RECENT_FLAG_REGION");
    const bool hadRecent = savedRecent;
    const std::string originalRecent = savedRecent ? savedRecent : "";
    unsetenv("FCITX_RECENT_FLAG_REGION");
    test_basic();
    const auto *savedRegion = std::getenv("FCITX_FLAG_REGION");
    const bool hadRegion = savedRegion;
    const std::string originalRegion = savedRegion ? savedRegion : "";
    test_flags("CN", {"🏳️", "🇨🇳", "🎌", "🚩"});
    test_flags("TW", {"🏳️", "🇹🇼", "🎌", "🚩", "🇨🇳"});
    test_flags("US", {"🏳️", "🇺🇸", "🎌", "🚩", "🇨🇳"});
    test_flags("GB", {"🏳️", "🇬🇧", "🎌", "🚩", "🇨🇳"});
    test_recent_flags();
    if (hadRegion) {
        setenv("FCITX_FLAG_REGION", originalRegion.c_str(), 1);
    } else {
        unsetenv("FCITX_FLAG_REGION");
    }
    if (hadRecent) {
        setenv("FCITX_RECENT_FLAG_REGION", originalRecent.c_str(), 1);
    } else {
        unsetenv("FCITX_RECENT_FLAG_REGION");
    }
    return 0;
}
