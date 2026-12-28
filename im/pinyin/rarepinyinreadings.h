/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef FCITX_PINYIN_RAREPINYINREADINGS_H
#define FCITX_PINYIN_RAREPINYINREADINGS_H

#include <string_view>

namespace fcitx {

// Reviewed standalone readings in sc.dict. Include rare senses and readings
// mostly confined to names or fixed expressions (般若, 参差, 句读). A missing
// frequency in PinyinReadingData alone is insufficient, e.g. 曾 as zeng.
// Each row lists only the affected characters for that exact syllable.
struct RarePinyinReading {
    std::string_view syllable;
    std::string_view characters;
};

inline constexpr RarePinyinReading rarePinyinReadings[] = {
    {"a", "腌嗄"}, {"ai", "呆"}, {"an", "广厂"}, {"ang", "仰"},
    {"ao", "艹嚣"}, {"ba", "伯"}, {"bai", "呗擘"}, {"bang", "旁彭"},
    {"bao", "瀑"}, {"bei", "勃"}, {"ben", "夯"}, {"beng", "蚌"},
    {"bi", "佛拂"}, {"bin", "份频"}, {"bo", "般魄簿佛蕃"}, {"ca", "拆"},
    {"can", "掺孱"}, {"cang", "臧"}, {"ce", "栅"}, {"cen", "参參叄叅"},
    {"chan", "单單"}, {"chang", "倘"}, {"chao", "绰剿"}, {"che", "尺"},
    {"chen", "橙沈"}, {"cheng", "铛净抢"}, {"chong", "种涌"},
    {"chu", "助"}, {"chuai", "啜嘬"}, {"chui", "椎"}, {"chuo", "淖"},
    {"ci", "差兹"}, {"cu", "卒趋趣"}, {"cui", "衰隹"}, {"cun", "蹲"},
    {"da", "惮"}, {"dai", "毒"}, {"dan", "石"}, {"de", "底"}, {"diao", "鸟"},
    {"die", "佚"}, {"dou", "读渎"}, {"du", "顿"}, {"dui", "敦追"},
    {"dun", "不"}, {"duo", "驮隋"}, {"fou", "不"}, {"ga", "夹夾呷胳"},
    {"gai", "芥"}, {"gang", "扛"}, {"ge", "合盖"}, {"gong", "红紅"},
    {"gou", "句拘"}, {"gu", "贾"}, {"gua", "括"}, {"guang", "潢"},
    {"guo", "涡"}, {"ha", "虾蝦"}, {"hai", "解"}, {"han", "厂"},
    {"hang", "巷淌"}, {"he", "盖苛"}, {"hen", "哏"}, {"heng", "行"},
    {"hu", "戏戲许"}, {"huai", "划"}, {"hui", "戏堕溃徊"}, {"hun", "棍"},
    {"ji", "其革齐"}, {"jia", "挟颉"}, {"jiang", "虹港"},
    {"jie", "家她價"}, {"ju", "且柜"}, {"jue", "脚嗟"}, {"jun", "龟"},
    {"kai", "岂"}, {"kan", "嵌"}, {"ke", "呵"}, {"ken", "龈"}, {"kou", "佝"},
    {"ku", "挎"}, {"kuai", "会"}, {"kuo", "适栝"}, {"lai", "疠"},
    {"lao", "络乐樂"}, {"le", "肋"}, {"liu", "碌"}, {"lu", "六"},
    {"ma", "么摩"}, {"mei", "谜"}, {"men", "瞒"}, {"meng", "氓蟒"},
    {"mo", "无万冒么貉"}, {"mu", "莫缪"}, {"na", "南内"}, {"nai", "能"},
    {"nao", "桡"}, {"ni", "疑"}, {"niao", "溺"}, {"nie", "摄捻"},
    {"nin", "恁"}, {"nou", "嬬"}, {"nu", "帑呶"}, {"nun", "媆"},
    {"nuo", "难難"}, {"ou", "区區吽"}, {"pa", "钯派"}, {"pai", "迫"},
    {"pan", "番胖拌"}, {"pang", "房"}, {"pei", "妃"}, {"peng", "亨苹"},
    {"pi", "被否副罢罷"}, {"pian", "扁"}, {"ping", "冯"}, {"po", "繁陂"},
    {"pu", "暴"}, {"qi", "稽枝揭伎"}, {"qiang", "将疆"}, {"qie", "砌契"},
    {"qin", "矜"}, {"qing", "亲親"}, {"qiu", "龟"}, {"qu", "戌"},
    {"re", "喏若"}, {"rou", "月"}, {"ru", "女"}, {"sai", "思"},
    {"san", "参參叄叅"}, {"sao", "梢"}, {"shan", "掺摻"}, {"shang", "汤"},
    {"shao", "召鞘"}, {"she", "拾"}, {"shen", "信"}, {"sheng", "乘甸"},
    {"shi", "提泽硕栅"}, {"shu", "朱"}, {"shuang", "泷"},
    {"shui", "说說説"}, {"shuo", "数數"}, {"si", "食"}, {"su", "缩"},
    {"suo", "莎些"}, {"tai", "大"}, {"tan", "宕"}, {"tao", "跳"},
    {"ti", "弟"}, {"tian", "甸"}, {"tie", "怙"}, {"tong", "洞"},
    {"tou", "愉"}, {"tuan", "揣"}, {"tui", "弟"}, {"tun", "褪"},
    {"tuo", "魄"}, {"wa", "凹"}, {"wai", "呙"}, {"wei", "倭遗"},
    {"wen", "蕴"}, {"wu", "亡"}, {"xi", "诶洒"}, {"xian", "掺"},
    {"xiang", "羊"}, {"xiao", "俏姣"}, {"xie", "叶契"}, {"xin", "寻"},
    {"xiu", "臭"}, {"xu", "休邪"}, {"xuan", "县券"}, {"xun", "荤孙"},
    {"ya", "邪"}, {"yan", "厂"}, {"yang", "详"}, {"yao", "约么乐樂陶"},
    {"ye", "邪喝射"}, {"yi", "蛇食射泄蛾"}, {"ying", "景"},
    {"yo", "育"}, {"yu", "谷粥吾邪奥奧汩"}, {"yuan", "宛"},
    {"yue", "说說説兑"}, {"yun", "员員"}, {"za", "咱什"},
    {"ze", "侧側咋"}, {"zeng", "综"}, {"zha", "蜡"},
    {"zhai", "侧側择擇祭齐齊责責豸擿"}, {"zhen", "填"},
    {"zheng", "帧丁"}, {"zhi", "识拓"}, {"zhou", "调"},
    {"zhu", "术属屬宁"}, {"zhua", "挝撾"}, {"zhuai", "转"},
    {"zhui", "揣"}, {"zhun", "屯淳"}, {"zhuo", "缴"}, {"zi", "齐"},
    {"zong", "从從"}, {"zuan", "赚"}, {"zui", "咀"}, {"zuo", "凿"},
};

} // namespace fcitx

#endif
