-- @id pinyin.timestamp
-- @name 时间戳
-- @version 1.0.0
-- @api 1
-- SPDX-License-Identifier: GPL-2.0-or-later
-- On Android the host checks pinyin.timestamp.disabled before loading this file.

local fcitx = fcitx or require("fcitx")

function pinyin_get_timestamp()
    local name = fcitx.currentInputMethod()
    if name == "pinyin" or name == "shuangpin" or name:sub(1, #"shuangpin-") == "shuangpin-" then
        return tostring(os.time())
    end
end

ime.register_trigger("pinyin_get_timestamp", "显示时间戳", {}, {"时间戳"})
