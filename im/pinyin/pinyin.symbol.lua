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
    if file:match("[^/]+$") == "pinyin.symbol.disabled" then
        enabled = false
        break
    end
end

-- LuaAddon keeps the previous state on reload failure. Report this state's snapshot.
function pinyin_symbol_enabled()
    return enabled and "1" or "0"
end
if not enabled then return end

local function is_pinyin_input_method()
    local name = fcitx.currentInputMethod()
    -- Built-in and custom shuangpin schemes have their own input method IDs.
    return name == "pinyin" or name == "shuangpin" or
           name:sub(1, #"shuangpin-") == "shuangpin-"
end

local _MATH_SYMBOL = {
"＋",
"－",
"＜",
"＝",
"＞",
"±",
"×",
"÷",
"∈",
"∏",
"∑",
"∕",
"√",
"∝",
"∞",
"∟",
"∠",
"∣",
"∥",
"∧",
"∨",
"∩",
"∪",
"∫",
"∮",
"∴",
"∵",
"∶",
"∷",
"∽",
"≈",
"≌",
"≒",
"≠",
"≡",
"≤",
"≥",
"≦",
"≧",
"≮",
"≯",
"⊕",
"⊙",
"⊥",
"⊿",
}

local _ROMAN_NUMBER = {
"ⅰ",
"ⅱ",
"ⅲ",
"ⅳ",
"ⅴ",
"ⅵ",
"ⅶ",
"ⅷ",
"ⅸ",
"ⅹ",
"ⅰ",
"ⅱ",
"ⅲ",
"ⅳ",
"ⅴ",
"ⅵ",
"ⅶ",
"ⅷ",
"ⅸ",
"ⅹ",
}

local _UPPER_GREEK_LETTER = {
"Α",
"Β",
"Γ",
"Δ",
"Ε",
"Ζ",
"Η",
"Θ",
"Ι",
"Κ",
"Λ",
"Μ",
"Ν",
"Ξ",
"Ο",
"Π",
"Ρ",
"Σ",
"Τ",
"Υ",
"Φ",
"Χ",
"Ψ",
"Ω",
}

local _LOWER_GREEK_LETTER = {
"α",
"β",
"γ",
"δ",
"ε",
"ζ",
"η",
"θ",
"ι",
"κ",
"λ",
"μ",
"ν",
"ξ",
"ο",
"π",
"ρ",
"σ",
"τ",
"υ",
"φ",
"χ",
"ψ",
"ω",
}

local _UPPER_RUSSIAN_LETTER = {
"А",
"Б",
"В",
"Г",
"Д",
"Е",
"Ж",
"З",
"И",
"Й",
"К",
"Л",
"М",
"Н",
"О",
"П",
"Р",
"С",
"Т",
"У",
"Ф",
"Х",
"Ц",
"Ч",
"Ш",
"Щ",
"Ъ",
"Ы",
"Ь",
"Э",
"Ю",
"Я",
"Ё",
}

local _LOWER_RUSSIAN_LETTER = {
"а",
"б",
"в",
"г",
"д",
"е",
"ж",
"з",
"и",
"й",
"к",
"л",
"м",
"н",
"о",
"п",
"р",
"с",
"т",
"у",
"ф",
"х",
"ц",
"ч",
"ш",
"щ",
"ъ",
"ы",
"ь",
"э",
"ю",
"я",
"ё",
}

local _NUMBER_SYMBOL = {
"①",
"②",
"③",
"④",
"⑤",
"⑥",
"⑦",
"⑧",
"⑨",
"⑩",
"⑴",
"⑵",
"⑶",
"⑷",
"⑸",
"⑹",
"⑺",
"⑻",
"⑼",
"⑽",
"⑾",
"⑿",
"⒀",
"⒁",
"⒂",
"⒃",
"⒄",
"⒅",
"⒆",
"⒇",
"⒈",
"⒉",
"⒊",
"⒋",
"⒌",
"⒍",
"⒎",
"⒏",
"⒐",
"⒑",
"⒒",
"⒓",
"⒔",
"⒕",
"⒖",
"⒗",
"⒘",
"⒙",
"⒚",
"⒛",
"㈠",
"㈡",
"㈢",
"㈣",
"㈤",
"㈥",
"㈦",
"㈧",
"㈨",
"㈩",
}

local _CURRENCY_SYMBOL = {
"＄",
"￠",
"￡",
"￥",
"¤",
}

local _ARROW_SYMBOL = {
"←",
"↑",
"→",
"↓",
"↖",
"↗",
"↘",
"↙",
}

function pinyin_get_symbol(input)
    if not is_pinyin_input_method() then
        return nil
    end

    if input == "" then
        return {
            {suggest="sx", help="数学符号"},
            {suggest="lmsz", help="罗马数字"},
            {suggest="dxxl", help="大写希腊"},
            {suggest="xxxl", help="小写希腊"},
            {suggest="dxew", help="大写俄文"},
            {suggest="xxew", help="小写俄文"},
            {suggest="sz", help="数字符号"},
            {suggest="hb", help="货币"},
            {suggest="jt", help="箭头"},
        }
    elseif input == "sx" then
        return _MATH_SYMBOL
    elseif input == "lmsz" then
        return _ROMAN_NUMBER
    elseif input == "dxxl" then
        return _UPPER_GREEK_LETTER
    elseif input == "xxxl" then
        return _LOWER_GREEK_LETTER
    elseif input == "dxew" then
        return _UPPER_RUSSIAN_LETTER
    elseif input == "xxew" then
        return _LOWER_RUSSIAN_LETTER
    elseif input == "sz" then
        return _NUMBER_SYMBOL
    elseif input == "hb" then
        return _CURRENCY_SYMBOL
    elseif input == "jt" then
        return _ARROW_SYMBOL
    end
    return nil
end

ime.register_command("fh", "pinyin_get_symbol", "输入符号", "digit", "")
