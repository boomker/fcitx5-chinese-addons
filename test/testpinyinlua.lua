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
local instant, calls = 1800000000, 0
local clock = {year = 2026, month = 12, day = 12, hour = 12, min = 34, sec = 56}
local zone = "+0800"
os.time = function()
    calls = calls + 1
    return instant
end
os.date = function(format, time)
    assert(time == instant)
    if format == "*t" then return clock end
    if format == "%z" then return zone end
    error("Unexpected date format: " .. format)
end
local dir = assert(arg[1], "Missing script directory")
local plugins = {
    {"date", "rq", "pinyin_get_date", "日期", "pinyin_get_today"},
    {"time", "sj", "pinyin_get_time", "时间", "pinyin_get_current_time"},
    {"symbol", "fh", "pinyin_get_symbol"},
    {"timestamp"},
}
for _, plugin in ipairs(plugins) do
    local id = "pinyin." .. plugin[1]
    local file = assert(io.open(dir .. "/" .. id .. ".lua", "r"))
    assert(file:read("l") == "-- @id " .. id)
    assert(file:read("l"):match("^%-%- @name .+"))
    assert(file:read("l") == "-- @version 1.0.0")
    assert(file:read("l") == "-- @api 1")
    if plugin[1] == "timestamp" then
        local disabledMarker =
            "-- On Android the host checks pinyin.timestamp.disabled before loading this file."
        local found = false
        for _ = 1, 8 do
            local line = file:read("l")
            if not line then break end
            found = found or line == disabledMarker
        end
        assert(found, "missing Android disabled marker for pinyin.timestamp")
    end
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
assert(triggers["时间戳"] == "pinyin_get_timestamp")
for key in pairs(commands) do assert(key == "rq" or key == "sj" or key == "fh") end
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
    assert(_G[triggers["时间戳"]]("时间戳") == tostring(instant))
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
    assert(_G[triggers["时间戳"]]("时间戳") == nil, name)
    assert(_G[commands.rq]("2024-02-29") == nil, name)
    assert(_G[commands.sj]("09:05") == nil, name)
    assert(_G[commands.fh]("jt") == nil, name)
end

currentInputMethod = "shuangpin-xiaohe"
local mask, prefix = "111111111111", false
ime.datetime_options = function() return mask, prefix end
clock.month, clock.day, clock.hour, clock.min, clock.sec = 2, 5, 18, 7, 6
calls = 0
expectValues(pinyin_get_today(), {
    "2026-02-05", "2026年2月5日", "二〇二六年二月五日", "2026年02月05日",
    "2026/02/05", "2026.02.05", "2026.02.05 18:07:06", "Feb 05th, 2026",
    "05th February, 2026", "February 05th, 2026", "2026-02-05T18:07:06+08:00",
    "2026年02月05日 18点07分06秒",
})
assert(calls == 1)
mask = "000000000010"
for offset, expected in pairs({["+0000"] = "Z", ["-0330"] = "-03:30", ["+0545"] = "+05:45"}) do
    zone = offset
    expectValues(pinyin_get_today(), {"2026-02-05T18:07:06" .. expected})
end
mask = "000000011100"
for day, suffix in pairs({[1]="st", [2]="nd", [3]="rd", [11]="th", [12]="th", [13]="th",
                          [21]="st", [22]="nd", [23]="rd", [24]="th"}) do
    clock.day = day
    local ord = string.format("%02d%s", day, suffix)
    expectValues(pinyin_get_today(), {"Feb " .. ord .. ", 2026", ord .. " February, 2026",
                                     "February " .. ord .. ", 2026"})
end
expectValues(pinyin_get_date("2024-02-29"), {"2024-02-29", "2024年2月29日", "二〇二四年二月二十九日"})
assert(not pcall(pinyin_get_date, "2100-02-29"))

mask = "111111111"
calls = 0
expectValues(pinyin_get_current_time(), {"18:07", "18时7分", "十八时七分", "6:07 PM", "6:07:06 PM",
                                         "18:07:06", "18点07分", "18点07分06秒", "18时07分06秒"})
assert(calls == 1)
prefix = true
expectValues(pinyin_get_current_time(), {"夜晚 6:07", "夜晚 6时7分", "夜晚 六时七分", "6:07 PM", "6:07:06 PM",
                                         "夜晚 6:07:06", "夜晚 6点07分", "夜晚 6点07分06秒", "夜晚 6时07分06秒"})
mask = "100100000"
local boundaries = {{0,"午夜"}, {1,"凌晨"}, {6,"早上"}, {8,"上午"}, {12,"中午"}, {13,"下午"}, {18,"夜晚"}}
for index, boundary in ipairs(boundaries) do
    for _, delta in ipairs({-1, 0, 1}) do
        local hour = (boundary[1] + (delta < 0 and -1 or 0)) % 24
        local label = delta < 0 and boundaries[(index - 2) % #boundaries + 1][2] or boundary[2]
        clock.hour, clock.min, clock.sec = hour, delta < 0 and 59 or 0, delta % 60
        local hm = string.format("%d:%02d", (hour + 11) % 12 + 1, clock.min)
        expectValues(pinyin_get_current_time(), {label .. " " .. hm, hm .. (hour < 12 and " AM" or " PM")})
    end
end
expectValues(pinyin_get_time("09:05"), {"09:05", "9时5分", "九时五分"})
assert(not pcall(pinyin_get_time, "24:00"))

-- A two-result host above and a host without datetime_options both keep the old order.
local order = "ba3098765421"
ime.datetime_options = function() return mask, prefix, order end
clock.month, clock.day, clock.hour, clock.min, clock.sec = 12, 12, 18, 7, 6
zone = "+0800"
mask = "110100000011"
-- Formats 3 and 1 coincide on this date. Keep 3 before 0, dropping the later 1.
local orderedDate = {"2026年12月12日 18点07分06秒", "2026-12-12T18:07:06+08:00",
                     "2026年12月12日", "2026-12-12"}
expectValues(_G[triggers["日期"]]("日期"), orderedDate)
expectValues(_G[commands.rq](""), orderedDate)
expectValues(_G[commands.rq]("2024-02-29"), {"2024-02-29", "2024年2月29日", "二〇二四年二月二十九日"})
clock.month = 5
mask, order = "100000010100", "9071234568ab"
expectValues(pinyin_get_today(), {"May 12th, 2026", "2026-05-12"})
mask, order, prefix = "100100001", "873654210", true
local orderedTime = {"夜晚 6时07分06秒", "6:07 PM", "夜晚 6:07"}
expectValues(_G[triggers["时间"]]("时间"), orderedTime)
expectValues(_G[commands.sj](""), orderedTime)
expectValues(_G[commands.sj]("09:05"), {"09:05", "9时5分", "九时五分"})
print("pinyin Lua input-method regression tests passed")
