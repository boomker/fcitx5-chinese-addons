--
-- SPDX-FileCopyrightText: 2010 Peng Wu <alexepico@gmail.com>
-- SPDX-FileCopyrightText: 2020 Weng Xuetian <wengxt@gmail.com>
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--
---- encoding: UTF-8
local fcitx = require("fcitx")

-- Only inspect marker names. Never load code from the configuration directory.
local enabled = true
for _, file in ipairs(fcitx.standardPathLocate(fcitx.StandardPath.PkgConfig, "lua/disabled", ".disabled")) do
    if file:match("[^/]+$") == "pinyin.time.disabled" then
        enabled = false
        break
    end
end

-- LuaAddon keeps the previous state on reload failure. Report this state's snapshot.
function pinyin_time_enabled()
    return enabled and "1" or "0"
end
if not enabled then return end

local function is_pinyin_input_method()
    local name = fcitx.currentInputMethod()
    -- Built-in and custom shuangpin schemes have their own input method IDs.
    return name == "pinyin" or name == "shuangpin" or
           name:sub(1, #"shuangpin-") == "shuangpin-"
end

local _CHINESE_DIGITS = {
  [0] = "〇",
  [1] = "一",
  [2] = "二",
  [3] = "三",
  [4] = "四",
  [5] = "五",
  [6] = "六",
  [7] = "七",
  [8] = "八",
  [9] = "九",
  [10] = "十",
}
local _TIME_PATTERN = "^(%d+):(%d+)$"

local function get_chinese_math_num(num)
    local ret
    if num < 10 then
        ret = _CHINESE_DIGITS[num]
    elseif num < 20 then
        ret = _CHINESE_DIGITS[10]
        if num > 10 then
            ret = ret .. _CHINESE_DIGITS[num % 10]
        end
    elseif num < 100 then
        local mod = num % 10
        ret = _CHINESE_DIGITS[(num - mod) / 10] .. _CHINESE_DIGITS[10]
        if mod > 0 then
            ret = ret .. _CHINESE_DIGITS[mod]
        end
    else
        error("Invalid number")
    end
    return ret
end

local function _verify_time(hour, minute)
    if hour < 0 or hour > 23 or minute < 0 or minute > 59 then
        error("Invalid time")
    end
end

local function get_chinese_time(h, m, full)
    if full then
        local ret = get_chinese_math_num(h) .. "时"
        if m > 0 then
            ret = ret .. get_chinese_math_num(m) .. "分"
        end
        return ret
    else
        return h .. "时" .. m .. "分"
    end
end

local function normalize_time(h, m)
    return string.format("%02d:%02d", h, m)
end

function pinyin_get_time(input)
    if not is_pinyin_input_method() then
        return nil
    end

    local now = input
    if #input == 0 then
        now = os.date("%H:%M")
    end
    local hour, minute
    now:gsub(_TIME_PATTERN, function(h, m)
        hour = tonumber(h)
        minute = tonumber(m)
    end)
    _verify_time(hour, minute)
    return {
        normalize_time(hour, minute),
        get_chinese_time(hour, minute, false),
        get_chinese_time(hour, minute, true),
    }
end

function pinyin_get_current_time()
    return pinyin_get_time("")
end

ime.register_command("sj", "pinyin_get_time", "输入时间", "alpha", "输入可选时间，例如12:34")
ime.register_trigger("pinyin_get_current_time", "显示时间", {}, {'时间'})
