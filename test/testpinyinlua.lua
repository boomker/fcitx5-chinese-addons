-- SPDX-License-Identifier: GPL-2.0-or-later

-- Run with: lua testpinyinlua.lua /path/to/im/pinyin
local currentInputMethod = "pinyin"
fcitx = {currentInputMethod = function() return currentInputMethod end}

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
for _, plugin in ipairs(plugins) do
    local id = "pinyin." .. plugin[1]
    local file = assert(io.open(dir .. "/" .. id .. ".lua", "r"))
    assert(file:read("l") == "-- @id " .. id)
    assert(file:read("l"):match("^%-%- @name .+"))
    assert(file:read("l") == "-- @version 1.0.0")
    assert(file:read("l") == "-- @api 1")
    file:close()
    dofile(dir .. "/" .. id .. ".lua")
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
