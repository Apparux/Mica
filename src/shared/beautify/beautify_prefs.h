/* What a user can choose for a beautified picture, and the names used in settings and commands. */
#pragma once
#include "../base.h"

enum {
    BEAUTIFY_BG_TRANSPARENT,
    BEAUTIFY_BG_WHITE,
    BEAUTIFY_BG_SLATE,
    BEAUTIFY_BG_OCEAN,
    BEAUTIFY_BG_EMERALD,
    BEAUTIFY_BG_SUNSET,
    BEAUTIFY_BG_VIOLET,
    BEAUTIFY_BG_DAWN,
    BEAUTIFY_BG_AURORA,
    BEAUTIFY_BG_MIST,
    BEAUTIFY_BG_COUNT
};

enum {
    BEAUTIFY_FRAME_NONE,
    BEAUTIFY_FRAME_GLASS,
    BEAUTIFY_FRAME_MACOS,
    BEAUTIFY_FRAME_BROWSER,
    BEAUTIFY_FRAME_STACK,
    BEAUTIFY_FRAME_MBP_BLACK,
    BEAUTIFY_FRAME_MBP_SILVER,
    BEAUTIFY_FRAME_COUNT
};

enum {
    BEAUTIFY_PAD_COMPACT,
    BEAUTIFY_PAD_STANDARD,
    BEAUTIFY_PAD_WIDE,
    BEAUTIFY_PAD_COUNT
};

typedef struct {
    bool enabled;
    int preset;  /* BEAUTIFY_BG_* */
    int padding; /* BEAUTIFY_PAD_* */
    int frame;   /* BEAUTIFY_FRAME_* */
    bool shadow;
    bool round;
} BeautifyPrefs;

static inline bool beautify_parse_preset(const WCHAR *s, int *out)
{
    static const WCHAR *const kNames[BEAUTIFY_BG_COUNT] = {
        u"transparent", u"white", u"slate", u"ocean", u"emerald",
        u"sunset",      u"violet", u"dawn",  u"aurora", u"mist",
    };
    if (!s || !*s)
        return false;
    for (int i = 0; i < BEAUTIFY_BG_COUNT; i++) {
        if (u16_name_is(s, kNames[i])) {
            if (out)
                *out = i;
            return true;
        }
    }
    return false;
}

static inline bool beautify_parse_frame(const WCHAR *s, int *out)
{
    static const WCHAR *const kNames[BEAUTIFY_FRAME_COUNT] = {
        u"none", u"glass", u"macos", u"browser", u"stack", u"mbp_black", u"mbp_silver",
    };
    if (!s || !*s)
        return false;
    for (int i = 0; i < BEAUTIFY_FRAME_COUNT; i++) {
        if (u16_name_is(s, kNames[i])) {
            if (out)
                *out = i;
            return true;
        }
    }
    if (u16_name_is(s, u"mbp-black")) {
        if (out)
            *out = BEAUTIFY_FRAME_MBP_BLACK;
        return true;
    }
    if (u16_name_is(s, u"mbp-silver")) {
        if (out)
            *out = BEAUTIFY_FRAME_MBP_SILVER;
        return true;
    }
    return false;
}

static inline bool beautify_parse_padding(const WCHAR *s, int *out)
{
    static const WCHAR *const kNames[BEAUTIFY_PAD_COUNT] = {u"compact", u"standard", u"wide"};
    if (!s || !*s)
        return false;
    for (int i = 0; i < BEAUTIFY_PAD_COUNT; i++) {
        if (u16_name_is(s, kNames[i])) {
            if (out)
                *out = i;
            return true;
        }
    }
    return false;
}
