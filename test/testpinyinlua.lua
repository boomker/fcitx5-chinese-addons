-- SPDX-License-Identifier: GPL-2.0-or-later

-- Run with: lua testpinyinlua.lua /path/to/im/pinyin
local disabledFiles
local currentInputMethod = "pinyin"
package.preload.fcitx = function()
    return {
        currentInputMethod = function() return currentInputMethod end,
        StandardPath = {PkgConfig = 1},
        standardPathLocate = function(pathType, path, suffix)
            assert(pathType == 1 and path == "lua/disabled" and suffix == ".disabled")
            return disabledFiles
        end,
    }
end

-- Capture the real extension's registrations without requiring a running IME.
local commands, triggers = {}, {}
ime = {
    register_command = function(name, callback)
        assert(not commands[name], "duplicate command " .. name)
        commands[name] = callback
    end,
    register_trigger = function(callback, description, inputStrings, candidateStrings)
        assert(#inputStrings == 0)
        assert(#candidateStrings == 1)
        assert(not triggers[candidateStrings[1]], "duplicate trigger")
        triggers[candidateStrings[1]] = callback
    end,
}
os.date = function(format)
    if format == "%Y-%m-%d" then return "2026-12-12" end
    if format == "%H:%M" then return "12:34" end
    error("Unexpected date format: " .. format)
end
local dir = assert(arg[1], "Missing script directory")
local plugins = {
    {"date", "rq", "pinyin_get_date", "日期", "pinyin_get_today"},
    {"time", "sj", "pinyin_get_time", "时间", "pinyin_get_current_time"},
    {"symbol", "fh", "pinyin_get_symbol"},
}
-- Like imeapi reload, use a fresh set of callbacks and registrations each time.
for _, mask in ipairs({7, 6, 5, 4, 3, 2, 1, 0, 7}) do
    commands, triggers, disabledFiles = {}, {}, {"/config/lua/disabled/other.pinyin.time.disabled"}
    local enabled = {}
    for i, plugin in ipairs(plugins) do
        enabled[i] = math.floor(mask / 2^(i-1)) % 2 == 1
        if not enabled[i] then
            table.insert(disabledFiles, "/config/lua/disabled/pinyin." .. plugin[1] .. ".disabled")
        end
        _G[plugin[3]] = nil
        if plugin[5] then _G[plugin[5]] = nil end
    end
    for i, plugin in ipairs(plugins) do
        dofile(dir .. "/pinyin." .. plugin[1] .. ".lua")
        assert(_G["pinyin_" .. plugin[1] .. "_enabled"]() == (enabled[i] and "1" or "0"))
        assert(commands[plugin[2]] == (enabled[i] and plugin[3] or nil))
        assert((type(_G[plugin[3]]) == "function") == enabled[i])
        if plugin[4] then
            assert(triggers[plugin[4]] == (enabled[i] and plugin[5] or nil))
            assert((type(_G[plugin[5]]) == "function") == enabled[i])
        end
    end
end

local function expectValues(actual, expected)
    assert(type(actual) == "table", currentInputMethod .. ": missing candidates")
    assert(#actual == #expected, currentInputMethod .. ": candidate count")
    for i, value in ipairs(expected) do
        assert(actual[i] == value, currentInputMethod .. ": candidate " .. i)
    end
end

assert(triggers["日期"] == "pinyin_get_today")
assert(triggers["时间"] == "pinyin_get_current_time")
assert(commands.rq == "pinyin_get_date")
assert(commands.sj == "pinyin_get_time")
assert(commands.fh == "pinyin_get_symbol")

local date = {"2026-12-12", "2026年12月12日", "二〇二六年十二月十二日"}
local time = {"12:34", "12时34分", "十二时三十四分"}
local accepted = {
    "pinyin", "shuangpin",
    "shuangpin-xiaohe", "shuangpin-ms", "shuangpin-ziguang", "shuangpin-gb",
    "shuangpin-ziranma", "shuangpin-abc", "shuangpin-zhongwenzhixing",
    "shuangpin-pinyinjiajia", "shuangpin-custom", "shuangpin-shoudao",
    "shuangpin-user-defined",
}
for _, name in ipairs(accepted) do
    currentInputMethod = name
    expectValues(_G[triggers["日期"]]("日期"), date)
    expectValues(_G[triggers["时间"]]("时间"), time)
    expectValues(_G[commands.rq](""), date)
    expectValues(_G[commands.sj](""), time)
    expectValues(_G[commands.rq]("2024-02-29"),
                 {"2024-02-29", "2024年2月29日", "二〇二四年二月二十九日"})
    expectValues(_G[commands.sj]("09:05"), {"09:05", "9时5分", "九时五分"})
    expectValues(_G[commands.fh]("jt"), {"←", "↑", "→", "↓", "↖", "↗", "↘", "↙"})
    local categories = _G[commands.fh]("")
    assert(#categories == 9)
    for i, code in ipairs({"sx", "lmsz", "dxxl", "xxxl", "dxew", "xxew", "sz", "hb", "jt"}) do
        assert(categories[i].suggest == code and #_G[commands.fh](code) > 0)
    end
    assert(_G[commands.fh]("unknown") == nil)
end

local rejected = {"", "keyboard-us", "rime", "pinyin-custom",
                  "shuangpinxiaohe", "shuangpin_xiaohe",
                  "other-shuangpin-xiaohe", "Shuangpin-xiaohe"}
for _, name in ipairs(rejected) do
    currentInputMethod = name
    assert(_G[triggers["日期"]]("日期") == nil, name)
    assert(_G[triggers["时间"]]("时间") == nil, name)
    assert(_G[commands.rq]("2024-02-29") == nil, name)
    assert(_G[commands.sj]("09:05") == nil, name)
    assert(_G[commands.fh]("jt") == nil, name)
end
print("pinyin Lua input-method regression tests passed")
