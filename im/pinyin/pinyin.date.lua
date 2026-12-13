-- @id pinyin.date
-- @name 日期
-- @version 1.0.0
-- @api 1
--
-- SPDX-FileCopyrightText: 2010 Peng Wu <alexepico@gmail.com>
-- SPDX-FileCopyrightText: 2020 Weng Xuetian <wengxt@gmail.com>
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--
---- encoding: UTF-8
-- On Android the host checks pinyin.date.disabled before loading this file.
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
local _MONTH_TABLE_LEAF = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }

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

local function get_chinese_non_math_num(num)
    local ret = ""
    local digits = tostring(num)
    for i = 1, #digits do
        ret = ret .. _CHINESE_DIGITS[tonumber(digits:sub(i, i))]
    end
    return ret
end

local function _verify_date(month, day)
    if month < 1 or month > 12 or day < 1 or day > _MONTH_TABLE_LEAF[month] then
        error("Invalid date")
    end
end

local function _verify_date_with_year(year, month, day)
    _verify_date(month, day)
    if year < 1 or year > 9999 then
        error("Invalid year")
    end
    if month == 2 and day == 29 then
        if year % 400 ~= 0 and year % 100 == 0 then
            error("Invalid lunar day")
        end
        if year % 4 ~= 0 then
            error("Invalid lunar day")
        end
    end
end

local function get_chinese_date(y, m, d, full)
    if full then
        return get_chinese_non_math_num(y) .. "年" ..
               get_chinese_math_num(m) .. "月" ..
               get_chinese_math_num(d) .. "日"
    else
        return y .. "年" .. m .. "月" .. d .. "日"
    end
end

local function normalize_date(y, m, d)
    return string.format("%d-%02d-%02d", y, m, d)
end

local months = {"January", "February", "March", "April", "May", "June",
                "July", "August", "September", "October", "November", "December"}
local suffixes = {"st", "nd", "rd"}

local function current_date()
    local mask, _, order = "111000000000", false, nil
    if ime.datetime_options then mask, _, order = ime.datetime_options() end
    local instant = os.time()
    local t = os.date("*t", instant)
    local y, m, d = t.year, t.month, t.day
    local values = {}
    local function enabled(i) return mask:sub(i, i) == "1" end
    if enabled(1) then values[1] = normalize_date(y, m, d) end
    if enabled(2) then values[2] = get_chinese_date(y, m, d, false) end
    if enabled(3) then values[3] = get_chinese_date(y, m, d, true) end
    if enabled(4) then values[4] = string.format("%04d年%02d月%02d日", y, m, d) end
    if enabled(5) then values[5] = string.format("%04d/%02d/%02d", y, m, d) end
    if enabled(6) then values[6] = string.format("%04d.%02d.%02d", y, m, d) end
    if enabled(7) then
        values[7] = string.format("%04d.%02d.%02d %02d:%02d:%02d", y, m, d, t.hour, t.min, t.sec)
    end
    if enabled(8) or enabled(9) or enabled(10) then
        local suffix = (d < 11 or d > 13) and suffixes[d % 10] or "th"
        local day = string.format("%02d%s", d, suffix)
        local month = months[m]
        if enabled(8) then values[8] = month:sub(1, 3) .. " " .. day .. ", " .. y end
        if enabled(9) then values[9] = day .. " " .. month .. ", " .. y end
        if enabled(10) then values[10] = month .. " " .. day .. ", " .. y end
    end
    if enabled(11) then
        local zone = os.date("%z", instant)
        if zone == "+0000" or zone == "-0000" then
            zone = "Z"
        else
            zone = zone:sub(1, 3) .. ":" .. zone:sub(4)
        end
        values[11] = string.format("%04d-%02d-%02dT%02d:%02d:%02d%s", y, m, d, t.hour, t.min, t.sec, zone)
    end
    if enabled(12) then
        values[12] = string.format("%04d年%02d月%02d日 %02d点%02d分%02d秒", y, m, d, t.hour, t.min, t.sec)
    end
    -- Mask positions stay fixed. Keep the first occurrence in the user's order.
    local result, seen = {}, {}
    order = order or "0123456789ab"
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

function pinyin_get_date(input)
    if not is_pinyin_input_method() then
        return nil
    end

    if #input == 0 then return current_date() end
    local first = input:find("-", 1, true)
    local second = first and input:find("-", first + 1, true)
    if not second then return nil end
    local year = decimal(input:sub(1, first - 1))
    local month = decimal(input:sub(first + 1, second - 1))
    local day = decimal(input:sub(second + 1))
    _verify_date_with_year(year, month, day)
    return {
        normalize_date(year, month, day),
        get_chinese_date(year, month, day, false),
        get_chinese_date(year, month, day, true),
    }
end

function pinyin_get_today()
    return pinyin_get_date("")
end

ime.register_command("rq", "pinyin_get_date", "输入日期", "alpha", "输入可选日期，例如2013-01-01")
ime.register_trigger("pinyin_get_today", "显示日期", {}, {'日期'})
