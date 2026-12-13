-- @id pinyin.time
-- @name 时间
-- @version 1.0.0
-- @api 1
--
-- SPDX-FileCopyrightText: 2010 Peng Wu <alexepico@gmail.com>
-- SPDX-FileCopyrightText: 2020 Weng Xuetian <wengxt@gmail.com>
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--
---- encoding: UTF-8
-- On Android the host checks pinyin.time.disabled before loading this file.
local fcitx = fcitx or require("fcitx")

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

local function period(hour)
    if hour < 1 then return "午夜 " end
    if hour < 6 then return "凌晨 " end
    if hour < 8 then return "早上 " end
    if hour < 12 then return "上午 " end
    if hour < 13 then return "中午 " end
    if hour < 18 then return "下午 " end
    return "夜晚 "
end

local function current_time()
    local mask, prefix, order = "111000000", false, nil
    if ime.datetime_options then mask, prefix, order = ime.datetime_options() end
    local t = os.date("*t", os.time())
    local h, m, s = t.hour, t.min, t.sec
    local short = (h + 11) % 12 + 1
    local ampm = h < 12 and "AM" or "PM"
    local label = prefix and period(h) or ""
    local hour = prefix and short or h
    local hh = label .. (prefix and tostring(short) or string.format("%02d", h))
    local values = {}
    local function enabled(i) return mask:sub(i, i) == "1" end
    if enabled(1) then values[1] = string.format("%s:%02d", hh, m) end
    if enabled(2) then values[2] = label .. get_chinese_time(hour, m, false) end
    if enabled(3) then values[3] = label .. get_chinese_time(hour, m, true) end
    if enabled(4) then values[4] = string.format("%d:%02d %s", short, m, ampm) end
    if enabled(5) then values[5] = string.format("%d:%02d:%02d %s", short, m, s, ampm) end
    if enabled(6) then values[6] = string.format("%s:%02d:%02d", hh, m, s) end
    if enabled(7) then values[7] = string.format("%s点%02d分", hh, m) end
    if enabled(8) then values[8] = string.format("%s点%02d分%02d秒", hh, m, s) end
    if enabled(9) then values[9] = string.format("%s时%02d分%02d秒", hh, m, s) end
    -- Mask positions stay fixed. Keep the first occurrence in the user's order.
    local result, seen = {}, {}
    order = order or "012345678"
    for i = 1, #order do
        local value = values[tonumber(order:sub(i, i), 16) + 1]
        if value and not seen[value] then
            seen[value] = true
            result[#result + 1] = value
        end
    end
    return result
end

local function decimal(value)
    for i = 1, #value do
        local byte = value:byte(i)
        if byte < 48 or byte > 57 then error("Invalid number") end
    end
    return tonumber(value)
end

function pinyin_get_time(input)
    if not is_pinyin_input_method() then
        return nil
    end

    if #input == 0 then return current_time() end
    local split = input:find(":", 1, true)
    if not split then return nil end
    local hour = decimal(input:sub(1, split - 1))
    local minute = decimal(input:sub(split + 1))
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
