/* Capture overlay toolbar layout snapshot, resolved shortcuts, and tooltip formatting. */
#include "overlay/overlay.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "overlay/ov_layout.inc"

/* Snapshot once per capture. A settings reload cannot change which button is
 * under a pressed mouse or disable a tool halfway through drawing an annotation. */
int tb_order[TB_ITEMS], tb_count;
unsigned tb_enabled;
int tb_more_tools[T_LAST], tb_more_tools_count;
int tb_more_actions[TB_ACT_COUNT + 1], tb_more_actions_count;
uint32_t tb_tip_gen;

static ToolbarKeys tb_keys;
static WCHAR tb_tool_tips[T_COUNT][96];
static WCHAR tb_act_tips[TB_ACT_COUNT][96];
static const int kTbActionBtn[TB_ACT_COUNT] = {
    [TB_ACT_PIN] = B_PIN,       [TB_ACT_SAVE] = B_SAVE,   [TB_ACT_TRANSLATE] = B_TRANSLATE,
    [TB_ACT_OCR] = B_OCR,       [TB_ACT_OCRCOPY] = B_OCRCOPY, [TB_ACT_LONG] = B_LONG,
    [TB_ACT_REC] = B_REC,       [TB_ACT_GIF] = B_GIF,       [TB_ACT_PRIVACY] = B_PRIVACY,
    [TB_ACT_BEAUTIFY] = B_BEAUTIFY, [TB_ACT_CLOSE] = B_CLOSE, [TB_ACT_COPY] = B_OK,
};
extern uint32_t ovp_scale_key;
extern uint8_t ov_picture, ov_replaying;

/* What a given picture has no use for: it is a pin already and keeps its size. */
#define TB_PICTURE_OFF (1u << TB_ACT_PIN | 1u << TB_ACT_OCRCOPY | 1u << TB_ACT_LONG | 1u << TB_ACT_REC | \
                        1u << TB_ACT_GIF | 1u << TB_ACT_BEAUTIFY)

static void format_tb_tip(WCHAR *dst, int cap, const WCHAR *raw, TbKey key, const WCHAR *extra_sc)
{
    dst[0] = 0;
    if (!raw || cap <= 1)
        return;
    const WCHAR *gap = wcsstr(raw, L"  ");
    int nlen = gap ? (int)(gap - raw) : lstrlenW(raw);
    if (nlen >= cap)
        nlen = cap - 1;
    memcpy(dst, raw, (size_t)nlen * sizeof(WCHAR));
    dst[nlen] = 0;

    WCHAR kbuf[40] = {0};
    if (key.vk)
        hotkey_format(key.mod, key.vk, kbuf);
    bool has_k = kbuf[0] != 0;
    bool has_ex = extra_sc && extra_sc[0] && (!has_k || lstrcmpiW(kbuf, extra_sc) != 0);
    if (!has_k && !has_ex)
        return;
    int pos = nlen;
    if (pos + 2 < cap) {
        dst[pos++] = L' ';
        dst[pos++] = L' ';
        dst[pos] = 0;
    }
    if (has_k) {
        lstrcpynW(dst + pos, kbuf, cap - pos);
        pos = lstrlenW(dst);
    }
    if (has_ex) {
        if (has_k && pos + 3 < cap) {
            dst[pos++] = L' ';
            dst[pos++] = L'/';
            dst[pos++] = L' ';
            dst[pos] = 0;
        }
        lstrcpynW(dst + pos, extra_sc, cap - pos);
    }
}

const WCHAR *ov_toolbar_tip(int id)
{
    if (id >= T_RECT && id <= T_LAST)
        return tb_tool_tips[id][0] ? tb_tool_tips[id] : g_tr[S_TIP_TOOL1 + id - T_RECT];
    if (id == B_OK && ov_picture)
        return T(PIN_EDIT_DONE);
    if (id >= B_UNDO && id <= B_LAST) {
        for (int act = 0; act < TB_ACT_COUNT; act++)
            if (kTbActionBtn[act] == id)
                return tb_act_tips[act][0] ? tb_act_tips[act] : g_tr[S_TIP_UNDO + (id - B_UNDO)];
        return g_tr[S_TIP_UNDO + (id - B_UNDO)];
    }
    return L"";
}

int ov_toolbar_hotkey(UINT vk, UINT mods)
{
    if (!vk || vk > 0xFFu)
        return 0;
    mods &= MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN;
    for (int tool = T_RECT; tool <= T_LAST; tool++) {
        if (!(tb_enabled & (1u << tool)))
            continue;
        if (tb_keys.tool[tool].vk == vk && tb_keys.tool[tool].mod == mods)
            return tool;
    }
    for (int act = 0; act < TB_ACT_COUNT; act++) {
        if (toolbar_action_key_readonly(act))
            continue;
        if (tb_keys.action[act].vk == vk && tb_keys.action[act].mod == mods)
            return kTbActionBtn[act];
    }
    return 0;
}

void ov_toolbar_begin(void)
{
    _Static_assert(T_LAST + 1 + 2 + 1 + TB_ACT_COUNT <= TB_ITEMS, "toolbar capacity");
    const WCHAR *pin_extra = NULL;
    const ToolbarLayout *tb = ov_host_toolbar(&pin_extra);
    tb_count = 0;
    tb_more_tools_count = 0;
    tb_more_actions_count = 0;
    tb_enabled = tb->enabled;
    unsigned actions = tb->action_enabled;
    unsigned action_folded = tb->action_folded;
    if (ov_picture) {
        actions = (actions & ~TB_PICTURE_OFF) | (1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY);
        action_folded &= ~((1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY));
    }
    if (ov_replaying) /* these need what is on the screen now */
        actions &= ~(1u << TB_ACT_LONG | 1u << TB_ACT_REC | 1u << TB_ACT_GIF);
    toolbar_resolve_keys(tb, &tb_keys);
    for (int tool = T_RECT; tool <= T_LAST; tool++)
        format_tb_tip(tb_tool_tips[tool], COUNTOF(tb_tool_tips[tool]), g_tr[S_TIP_TOOL1 + tool - T_RECT],
                      tb_keys.tool[tool], NULL);
    for (int act = 0; act < TB_ACT_COUNT; act++) {
        if (toolbar_action_key_readonly(act)) {
            tb_act_tips[act][0] = 0;
            continue;
        }
        format_tb_tip(tb_act_tips[act], COUNTOF(tb_act_tips[act]), g_tr[S_TIP_UNDO + (kTbActionBtn[act] - B_UNDO)],
                      tb_keys.action[act], act == TB_ACT_PIN ? pin_extra : NULL);
    }
    tb_tip_gen++;
    if (tb->fold) {
        for (int i = 0; i < COUNTOF(tb->order); i++) {
            int tool = tb->order[i];
            unsigned bit = 1u << tool;
            if (!(tb_enabled & bit))
                continue;
            if (tb->folded & bit)
                tb_more_tools[tb_more_tools_count++] = tool;
            else
                tb_order[tb_count++] = tool;
        }
        if (tb_count)
            tb_order[tb_count++] = -1;
        tb_order[tb_count++] = B_UNDO;
        tb_order[tb_count++] = -1;
        tb_more_actions[tb_more_actions_count++] = B_REDO;
        int bar_acts[TB_ACT_COUNT], n_ba = 0;
        for (int i = 0; i < TB_ACT_COUNT; i++) {
            int act = tb->action_order[i];
            unsigned bit = 1u << act;
            int id = kTbActionBtn[act];
            if (!(actions & bit))
                continue;
            if (!ocr_there && (id == B_OCR || id == B_OCRCOPY))
                continue;
            if (action_folded & bit)
                tb_more_actions[tb_more_actions_count++] = id;
            else
                bar_acts[n_ba++] = id;
        }
        int more_pos = n_ba;
        while (more_pos > 0 && (bar_acts[more_pos - 1] == B_CLOSE || bar_acts[more_pos - 1] == B_OK))
            more_pos--;
        for (int i = 0; i < more_pos; i++)
            tb_order[tb_count++] = bar_acts[i];
        tb_order[tb_count++] = B_MORE; /* redo remains available even without other folded items */
        for (int i = more_pos; i < n_ba; i++)
            tb_order[tb_count++] = bar_acts[i];
    } else {
        for (int i = 0; i < COUNTOF(tb->order); i++) {
            int tool = tb->order[i];
            if (tb_enabled & (1u << tool))
                tb_order[tb_count++] = tool;
        }
        if (tb_count)
            tb_order[tb_count++] = -1;
        tb_order[tb_count++] = B_UNDO;
        tb_order[tb_count++] = B_REDO;
        int bar_acts[TB_ACT_COUNT], n_ba = 0;
        for (int i = 0; i < TB_ACT_COUNT; i++) {
            int act = tb->action_order[i];
            int id = kTbActionBtn[act];
            if (!(actions & (1u << act)))
                continue;
            if (ocr_there || (id != B_OCR && id != B_OCRCOPY))
                bar_acts[n_ba++] = id;
        }
        if (n_ba > 0) {
            tb_order[tb_count++] = -1;
            for (int i = 0; i < n_ba; i++)
                tb_order[tb_count++] = bar_acts[i];
        }
    }
    ovp_scale_key = ~0u; /* toolbar width is cached with the DPI-scaled metrics */
}
