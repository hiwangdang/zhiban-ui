#include "apps.h"
#include "elder_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *q;
    const char *opts[4];
    int ans;
    const char *tip;
} BrainQuiz;

/* Tab 0: 成语接龙 (每题给出前一个成语与末字，选出能接上的下一句) */
static const BrainQuiz g_idioms[12] = {
    {"一心一意 → (接「意」字)", {"意气风发", "万事如意", "心想事成", "风和日丽"}, 0, "意气风发：形容精神振奋，意气昂扬"},
    {"意气风发 → (接「发」字)", {"欣欣向荣", "发奋图强", "顺风顺水", "龙马精神"}, 1, "发奋图强：振作起来，努力求强"},
    {"春暖花开 → (接「开」字)", {"花好月圆", "笑逐颜开", "开门见山", "喜上眉梢"}, 2, "开门见山：说话直截了当，不绕弯子"},
    {"山清水秀 → (接「秀」字)", {"秀外慧中", "青山绿水", "美不胜收", "鸟语花香"}, 0, "秀外慧中：外表清秀，内心聪明贤惠"},
    {"喜气洋洋 → (接「洋」字)", {"洋洋得意", "欢天喜地", "皆大欢喜", "兴高采烈"}, 0, "洋洋得意：形容非常开心自得"},
    {"家喻户晓 → (接「晓」字)", {"知书达理", "晓以大义", "家和万事兴", "名扬四海"}, 1, "晓以大义：把道理清清楚楚讲明白"},
    {"长命百岁 → (接「岁」字)", {"寿比南山", "年年有余", "福如东海", "岁寒三友"}, 3, "岁寒三友：松、竹、梅，寓意坚毅长寿"},
    {"老当益壮 → (接「壮」字)", {"健步如飞", "壮志凌云", "生龙活虎", "精神饱满"}, 1, "壮志凌云：抱负远大，精神抖擞"},
    {"水落石出 → (接「出」字)", {"出类拔萃", "高山流水", "落叶归根", "风调雨顺"}, 0, "出类拔萃：才能出众，超出众人"},
    {"顺理成章 → (接「章」字)", {"水到渠成", "章法井然", "理直气壮", "画龙点睛"}, 1, "章法井然：办事有条不紊，规整有度"},
    {"万紫千红 → (接「红」字)", {"满园春色", "绿树成荫", "红光满面", "春意盎然"}, 2, "红光满面：脸色红润，身体健康气色好"},
    {"合家欢乐 → (接「乐」字)", {"幸福美满", "其乐融融", "乐善好施", "团团圆圆"}, 2, "乐善好施：喜欢做好事，大方助人"},
};

/* Tab 1: 银发养生常识问答 */
static const BrainQuiz g_health_q[10] = {
    {"早上醒来后，下面哪种起床方式最安全？", {"猛地一下坐起", "睁眼躺半分钟再慢起", "立刻跑去开窗", "憋气用力起身"}, 1, "早起血压波动大，先醒神静躺半分钟、在床边坐一分钟最稳妥。"},
    {"每天吃食盐，成年人健康建议不超过多少克？", {"约 5 克（一啤酒瓶盖）", "越多越有劲", "20 克左右", "完全不吃盐"}, 0, "清淡低盐饮食有助控制血压，每天约 5 克（一小平匙）最合适。"},
    {"下面哪种情况需要马上联系家人或就医？", {"血压连续高于180/110伴头晕", "散步微出汗", "饭后略困", "多喝了一杯水"}, 0, "高血压伴明显头晕头痛属于危险信号，要坐下休息并尽快就医。"},
    {"中老年人补充钙质，除了喝牛奶还可以怎么做好？", {"天天卧床不动", "晒清晨温和太阳+吃豆制品", "多喝浓茶", "只吃油炸食物"}, 1, "上午温和晒太阳促进维生素D合成，配合豆腐牛奶更易吸收钙。"},
    {"哪种饮水习惯对中老年人更健康？", {"一次猛灌两大瓶冰水", "只喝浓咖啡", "少量多次喝温开水", "口干渴极了再喝"}, 2, "少量多次喝温开水，既润滑血管又不会加重心脏负担。"},
    {"吃降压药时如果觉得今天血压正常了，应该怎么办？", {"自己马上停药", "减成四分之一", "遵医嘱按时服用不擅自停药", "换成保健品"}, 2, "血压平稳正是药物在起作用，突然停药容易引起血压反跳波动。"},
    {"下面哪种水果适合血糖偏高的朋友少量加餐？", {"榴莲和荔枝", "黄瓜、番茄、少量柚子", "天天喝甜果汁", "蜜枣葡萄干"}, 1, "升糖指数低的番茄、黄瓜、柚子等更适合两餐之间少量食用。"},
    {"睡前做哪件事最有助于晚上安稳睡眠？", {"看紧张刺激新闻", "喝一大杯浓茶", "温水泡脚并听舒缓轻音乐", "剧烈跑步"}, 2, "睡前40℃温水泡脚十分钟、保持心情平和，最有助深睡眠。"},
    {"听到有人打电话说“您医保卡涉案被停用”，正确做法是？", {"按要求转到安全账户", "报出银行卡和验证码", "直接挂断，联系子女或查官方电话", "按语音键转人工转账"}, 2, "公检法绝不通过电话要求转账！直接挂断并问家人最稳妥。"},
    {"晴天出门锻炼，什么时间段和方式更适合银发族？", {"正午烈日暴走两小时", "饭后半小时温和散步/太极", "空腹冬夜凌晨猛跑", "雨雪天爬高坡"}, 1, "饭后半小时缓步走或打太极，微汗不喘气，既护膝又助消化。"},
};

/* Tab 2: 经典老歌与戏曲名段接唱 */
static const BrainQuiz g_songs[10] = {
    {"《我的祖国》：一条大河波浪宽，下一句是？", {"风吹稻花香两岸", "百花盛开满人间", "红日升起照东方", "青山绿水好风光"}, 0, "一条大河波浪宽，风吹稻花香两岸——郭兰英经典名曲！"},
    {"豫剧《花木兰》：刘大哥讲话理太偏，下一句是？", {"女子怎样不如男", "谁说女子享清闲", "今天我要上战场", "木兰替父把军参"}, 1, "谁说女子享清闲！男子打仗到边关，女子纺织在家园！"},
    {"黄梅戏《天仙配》：树上的鸟儿成双对，下一句是？", {"夫妻双双把家还", "从今再不受那奴役苦", "绿水青山带笑颜", "你耕田来我织布"}, 2, "绿水青山带笑颜，随手就是经典黄梅调！"},
    {"民歌《茉莉花》：好一朵美丽的茉莉花，芬芳美丽满枝桠，又香又白...", {"人人都来摘", "人人夸", "真好看", "满园香"}, 1, "又香又白人人夸，百听不厌的江苏民歌！"},
    {"《东方红》之后常见老歌《南泥湾》：花篮的花儿香，听我来唱一唱...", {"唱一呀唱", "来了一群好八路", "陕北的好地方", "遍地是牛羊"}, 0, "听我来唱一唱，唱一呀唱，来到了南泥湾！"},
    {"《难忘今宵》：难忘今宵，难忘今宵，无论天涯与海角，下一句是？", {"神州万里同怀抱", "共祝愿祖国好", "春风吹遍神州地", "明朝更比今朝好"}, 0, "神州万里同怀抱，共祝愿祖国好！"},
    {"《但愿人长久》：但愿人长久，千里共...", {"明月", "婵娟", "家园", "团圆"}, 1, "但愿人长久，千里共婵娟，苏轼中秋佳句！"},
    {"越剧《红楼梦》名段：天上掉下个林妹妹，似一朵轻云...", {"飘眼前", "刚出岫", "落凡尘", "入梦来"}, 1, "似一朵轻云刚出岫，经典越剧徐玉兰老师唱腔！"},
    {"《歌唱祖国》：五星红旗迎风飘扬，胜利歌声...", {"满山岗", "响四方", "多么响亮", "传万代"}, 2, "胜利歌声多么响亮，歌唱我们亲爱的祖国！"},
    {"《甜蜜蜜》：甜蜜蜜，你笑得甜蜜蜜，好像花儿开在...", {"春天里", "春风里", "阳光里", "心坎里"}, 1, "好像花儿开在春风里，邓丽君经典旋律！"},
};

static int g_tab = 0;   /* 0=成语接龙, 1=养生问答, 2=老歌接唱 */
static int g_idx[3] = {0, 0, 0};
static int g_picked = -1;
static int g_score = 0;

static const BrainQuiz *cur_list_and_len(int *out_len) {
    if (g_tab == 0) { *out_len = 12; return g_idioms; }
    if (g_tab == 1) { *out_len = 10; return g_health_q; }
    *out_len = 10;
    return g_songs;
}

void elder_brain_init(void) {}
void elder_brain_shutdown(void) {}

void elder_brain_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type != TOUCH_TAP) return;
    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    int w = gfx_width(), h = gfx_height();
    int tw = (w - 64) / 3;
    for (int i = 0; i < 3; i++) {
        Rect tr = {20 + i * (tw + 12), TOPBAR_H + 8, tw, 46};
        if (rect_contains(tr, ev->x, ev->y)) {
            g_tab = i;
            g_picked = -1;
            st->need_redraw = 1;
            return;
        }
    }

    int len = 0;
    const BrainQuiz *qs = cur_list_and_len(&len);
    const BrainQuiz *q = &qs[g_idx[g_tab] % len];

    int y0 = TOPBAR_H + 66;
    int bw = (w - 56) / 2, bh = 74;
    for (int i = 0; i < 4; i++) {
        Rect br = {20 + (i % 2) * (bw + 16), y0 + 106 + (i / 2) * (bh + 12), bw, bh};
        if (rect_contains(br, ev->x, ev->y)) {
            if (g_picked < 0) {
                g_picked = i;
                if (i == q->ans) {
                    g_score += 10;
                    elder_speak_text("答对啦，真厉害！");
                } else {
                    char msg[200];
                    snprintf(msg, sizeof(msg), "正确答案是：%s。%s", q->opts[q->ans], q->tip);
                    elder_speak_text(msg);
                }
                elder_record_activity("玩健脑益智题");
                st->need_redraw = 1;
            }
            return;
        }
    }

    Rect b_read = {20, h - 68, 220, 52};
    Rect b_next = {w - 240, h - 68, 220, 52};
    if (rect_contains(b_read, ev->x, ev->y)) {
        elder_speak_text(q->q);
        return;
    }
    if (rect_contains(b_next, ev->x, ev->y)) {
        g_idx[g_tab] = (g_idx[g_tab] + 1) % len;
        g_picked = -1;
        st->need_redraw = 1;
        return;
    }
}

void elder_brain_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, "银发健脑益智小游戏", 1);

    int w = gfx_width(), h = gfx_height();
    static const char *tnames[3] = {"成语接龙", "养生知识", "经典老歌戏曲"};
    int tw = (w - 64) / 3;
    for (int i = 0; i < 3; i++) {
        Rect tr = {20 + i * (tw + 12), TOPBAR_H + 8, tw, 46};
        ui_btn(tr, tnames[i], g_tab == i ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 19);
    }

    int len = 0;
    const BrainQuiz *qs = cur_list_and_len(&len);
    int idx = g_idx[g_tab] % len;
    const BrainQuiz *q = &qs[idx];

    int y0 = TOPBAR_H + 66;
    Rect qcard = {20, y0, w - 40, 94};
    ui_card(qcard, 0);
    gfx_draw_text_page((Rect){qcard.x + 18, qcard.y + 14, qcard.w - 36, qcard.h - 24},
                       q->q, (int)strlen(q->q), 0, 24, 8, UI->ink);

    int bw = (w - 56) / 2, bh = 74;
    for (int i = 0; i < 4; i++) {
        Rect br = {20 + (i % 2) * (bw + 16), y0 + 106 + (i / 2) * (bh + 12), bw, bh};
        ui_card(br, 0);
        if (g_picked >= 0) {
            if (i == q->ans) {
                gfx_fill_round_rect(br.x, br.y, br.w, br.h, UI_R_CARD, UI->ok);
                gfx_draw_text_centered(br, q->opts[i], 24, UI->on_accent);
                continue;
            } else if (i == g_picked) {
                gfx_fill_round_rect(br.x, br.y, br.w, br.h, UI_R_CARD, UI->danger);
                gfx_draw_text_centered(br, q->opts[i], 24, UI->on_accent);
                continue;
            }
        }
        gfx_draw_text_centered(br, q->opts[i], 24, UI->ink);
    }

    if (g_picked >= 0) {
        gfx_draw_text(20, h - 104, q->tip, 17, UI->accent);
    }

    ui_btn((Rect){20, h - 68, 220, 52}, "读出题目", UI_BTN_GHOST, 0, 19);
    char sc[48];
    snprintf(sc, sizeof(sc), "第 %d/%d 题 · 总分 %d", idx + 1, len, g_score);
    gfx_draw_text_centered((Rect){250, h - 68, w - 500, 52}, sc, 20, UI->muted);
    ui_btn((Rect){w - 240, h - 68, 220, 52}, "下一题 →", UI_BTN_PRIMARY, 0, 20);
}
