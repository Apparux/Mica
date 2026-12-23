/* Settings (Mica.ini next to the exe) and hotkey text <-> key codes. */
#pragma once
#include "core/common.h"
#include "core/annotation_tools.h"

/* OCR hotkeys require the optional module; translation window/clipboard keys do not. */
enum { HK_CAPTURE = 1, HK_COPY, HK_QUICK, HK_DELAY, HK_PIN, HK_TOGGLE, HK_PIN_THROUGH, HK_PICK, HK_RECORD, HK_OCR, HK_OCRCOPY, HK_TRANSLATE, HK_TRANSLATE_CLIP, HK_TRANSLATE_CAPTURE, HK_SHELF_TOGGLE, HK_SHELF_ADD, HK_COUNT };
enum { THEME_AUTO, THEME_LIGHT, THEME_DARK }; /* the capture's bars: as Windows is set, or always one */
enum { REC_FMT_MP4 = 0, REC_FMT_GIF = 1 };
enum { REC_AUD_OFF = 0, REC_AUD_SYS = 1, REC_AUD_MIC = 2, REC_AUD_BOTH = 3 };
/* the file names to choose from; at most so many characters of a program's name in front of one; room for the
 * longest, the program's name and its "_" included, with its 0 */
enum { NAME_COUNT = 7, APP_CAP = 40, NAME_CAP = APP_CAP + 1 + 32 };

enum {
    TB_ACT_PIN,
    TB_ACT_SAVE,
    TB_ACT_TRANSLATE,
    TB_ACT_OCR,
    TB_ACT_OCRCOPY,
    TB_ACT_LONG,
    TB_ACT_REC,
    TB_ACT_GIF,
    TB_ACT_PRIVACY,
    TB_ACT_BEAUTIFY,
    TB_ACT_COUNT
};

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

typedef struct {
    uint8_t mod; /* MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN */
    uint8_t vk;  /* Win32 virtual-key code; 0 = none */
} TbKey;

typedef struct {
    TbKey tool[T_COUNT];              /* resolved T_RECT..T_LAST */
    TbKey action[TB_ACT_COUNT];       /* resolved TB_ACT_* */
    unsigned tool_auto;               /* bit 1 << tool ID: currently using dynamic Ctrl+1..9 */
} ToolbarKeys;

typedef struct {
    uint8_t order[T_LAST];            /* includes disabled tools, so enabling restores their position */
    unsigned enabled;                 /* bit 1 << tool ID */
    unsigned folded;                  /* bit 1 << tool ID: shown in More menu when fold is on */
    uint8_t action_order[TB_ACT_COUNT];
    unsigned action_enabled;          /* bit 1 << TB_ACT_* */
    unsigned action_folded;           /* bit 1 << TB_ACT_*: shown in More menu when fold is on */
    bool fold;                        /* fold overflow tools and secondary actions into the more menu */
    TbKey tool_key[T_COUNT];          /* custom shortcuts for T_RECT..T_LAST when tool_key_custom bit set */
    unsigned tool_key_custom;         /* bit 1 << tool ID: customized (vk 0 = explicitly cleared) */
    TbKey action_key[TB_ACT_COUNT];   /* shortcuts for TB_ACT_* */
    unsigned action_key_custom;       /* bit 1 << TB_ACT_*: differs from default */
} ToolbarLayout;

enum { ANNO_SZ_STROKE, ANNO_SZ_MARKER, ANNO_SZ_MOSAIC, ANNO_SZ_TEXT, ANNO_SZ_NUMBER, ANNO_SZ_LENS, ANNO_SZ_COUNT };
enum { ANNO_PALETTE_MIN = 1, ANNO_PALETTE_DEF = 8, ANNO_PALETTE_MARKER_DEF = 6, ANNO_PALETTE_MAX = 12 };
enum { ANNO_REEDIT_ON = 0, ANNO_REEDIT_OFF = 1, ANNO_REEDIT_NEVER = 2, ANNO_REEDIT_TEXT_ONLY = 3, ANNO_REEDIT_COUNT = 4 };
enum { ANNO_QUICK_ON = 0, ANNO_QUICK_OFF = 1, ANNO_QUICK_COUNT = 2 };
enum { ANNO_CUR_CROSS_DOT = 0, ANNO_CUR_CROSS = 1, ANNO_CUR_DOT = 2, ANNO_CUR_COUNT = 3 };

typedef struct {
    bool same_color;                            /* share one color across common tools */
    int reedit;                                 /* ANNO_REEDIT_* */
    int quick_mark;                             /* ANNO_QUICK_* */
    int pen_cursor;                             /* ANNO_CUR_* */
    bool capture_remember_tool;                 /* restore last tool when entering capture edit */
    bool clip_selection;                        /* restrict annotations inside selection bounds */
    int palette_count;                          /* ANNO_PALETTE_MIN..ANNO_PALETTE_MAX */
    uint32_t palette[ANNO_PALETTE_MAX];         /* common palette, 0xRRGGBB */
    int marker_palette_count;                   /* ANNO_PALETTE_MIN..ANNO_PALETTE_MAX */
    uint32_t marker_palette[ANNO_PALETTE_MAX];  /* highlighter palette, 0xRRGGBB */
} AnnoPrefs;

typedef struct {
    int size[ANNO_SZ_COUNT]; /* logical px (lens: zoom factor 2..6) */
    int color_idx;           /* 0..palette_count-1, or -1 for custom_color */
    uint32_t custom_color;   /* 0xRRGGBB */
    int fill;                /* 0 outline, 1 solid, 2 gradient */
    int stroke;              /* STROKE_DASHED | STROKE_GRADIENT | (head << STROKE_HEAD_SHIFT) */
    int mosaic;              /* 0 pixelate, 1 blur, 2 brush */
    int marker;              /* MARKER_SMART, MARKER_LINE, MARKER_AREA */
    bool highlight;          /* false spotlight, true area highlighter */
    int number_style;        /* NUM_STYLE_PLAIN, NUM_STYLE_OUTLINE, NUM_STYLE_CARD */
    int text_style;          /* TEXT_BOLD | TEXT_ITALIC | TEXT_UNDERLINE */
    int number_text_color;   /* -1: follow circle color, else 0x000000..0xFFFFFF */
    WCHAR text_font[LF_FACESIZE]; /* annotation text/callout font; empty = follow ui_font */
    uint32_t tool_color[T_COUNT]; /* per-tool 0xRRGGBB memory when !same_color */
    unsigned tool_color_set;      /* bit 1 << tool ID: tool_color[tool] explicitly set */
    uint32_t marker_color;        /* independent color for T_MARKER / T_HIGHLIGHT, 0xRRGGBB */
    int last_tool;                /* capture remembered tool (T_NONE or T_RECT..T_LAST) */
} AnnoStyle;

typedef struct {
    UINT mod[HK_COUNT], vk[HK_COUNT]; /* index HK_*; vk 0 = no hotkey */
    bool gdi;                         /* GDI capture instead of DXGI */
    bool tray;                        /* show the notification-area icon */
    bool pin_top;                     /* every pin stays above other windows */
    bool pin_frame;                   /* show drop shadow and border on pinned windows */
    bool pin_live_text;               /* select recognized text directly on pins */
    bool pin_text;                    /* a clipboard that holds text and no picture can be pinned too */
    bool shelf_enabled;               /* top-edge pin shelf helper enabled */
    bool shelf_auto_capture;          /* automatically add copied/saved captures to the shelf */
    int shelf_max_items;              /* LRU capacity of the shelf (5..100, default 24) */
    bool auto_update;                 /* look for a newer release after start-up, then periodically */
    bool auto_install;                /* silently download and install when idle */
    WCHAR skip_update[32];            /* release tag dismissed by the user */
    bool exit_ask;                    /* ask before a capture with a selection is left (Esc, the close button) */
    bool capture_live_text;           /* select recognized text directly in capture selection */
    bool qr_detect;                   /* silent QR code detection in capture selection and pins (Mica.ini) */
    bool cli_capture;                 /* allow headless CLI capture (--full/--window/--rect) */
    bool also_save;                   /* a capture that is copied or pinned goes into a file as well */
    bool color_hex;                    /* a picked color is copied as #RRGGBB (else R, G, B) */
    bool block_fullscreen;            /* no hotkeys while the window in front fills its screen */
    uint32_t cross_color;             /* edge ruler crosshair and coordinate box, 0xRRGGBB */
    int theme;                        /* THEME_* */
    WCHAR ui_font[LF_FACESIZE];       /* app UI font face; empty = follow language default T(FONT) */
    ToolbarLayout toolbar;
    AnnoPrefs anno_prefs;
    AnnoStyle anno;
    int detect;                       /* DETECT_* (ov_layout.inc) */
    int capture_delay;                /* delayed screenshot countdown in seconds (1..60, default 3) */
    bool ocr_small;
    int privacy_whole_line;           /* 0: sensitive values only, 1: their whole OCR line */
    int name;                         /* which of the NAME_COUNT file names (name_format) */
    bool app_name;                    /* the program whose window was captured goes in front of the file's name */
    int app_title;                    /* and by what: 0 the program's name, 1 the window's title */
    bool open_capture;                /* Mica opened by hand starts a capture, and quits when it is done */
    bool open_capture_hotkeys;        /* keep silent background hotkey listener (no tray icon) when open_capture is enabled */
    bool debug_log;                   /* write diagnostic log to Mica.log next to the INI file */
    WCHAR save_dir[MAX_PATH];         /* default save location; empty: config_default_dir */
    WCHAR rec_dir[MAX_PATH];          /* where recordings go; empty: save_dir, then config_default_dir */
    int rec_fps;                      /* MP4 frame rate: 15, 30, 60 */
    int rec_gif_fps;                  /* GIF frame rate: 10, 15 */
    int rec_countdown;                /* 0 or 3 seconds */
    bool rec_cursor;                  /* capture mouse pointer */
    bool rec_click_fx;                /* mouse click ripple highlight */
    int rec_audio;                    /* REC_AUD_* */
    BeautifyPrefs beautify;
    WCHAR last_dir[MAX_PATH];         /* the folder of the file last saved through the save dialog */
    WCHAR block_apps[256];            /* no hotkeys while a program of these is in front: file names, | between them */
    WCHAR hk_warned[512];             /* key combinations the start-up notice already named as taken, commas between them */
} Config;

void config_defaults(Config *c);             /* Snipaste-compatible: F1 / F3 / Shift+F3; Shift+F1 quick; for text F4 / Shift+F4 */
void config_anno_palette_defaults(AnnoPrefs *p);
bool config_load(Config *c);                 /* defaults + Mica.ini if present */
bool config_save(const Config *c);
void config_set_pin_top(bool on);            /* that one setting, changed from a pin's menu: into the file */
void config_set_pin_live_text(bool on);
void config_set_pin_frame(bool on);          /* and pin shadow/border, changed from a pin's menu */
void config_set_exit_ask(bool on);           /* and that one, from the question itself */
void config_set_last_dir(const WCHAR *dir);  /* and the save dialog's folder, after it closed */
void config_set_color_hex(bool on);          /* and the picker's HEX / RGB, from the picker */
void config_set_rec(int fps_mp4, int fps_gif, int countdown, bool cursor, bool click_fx, int audio);
void config_set_anno_style(const AnnoStyle *a);
void config_set_skip_update(const WCHAR *tag);
/* keys: by HK_*, the text of each hotkey that did not register, else empty. Leaves only those the user was not
 * told of before and remembers them in the file; false when there are none. */
bool config_hotkeys_to_warn(WCHAR keys[HK_COUNT][40]);
void config_path(WCHAR *out, int cap);
void config_log_path(WCHAR *out, int cap);
/* Where captures (record: recordings) go when the settings name no folder: Downloads\Mica\Screenshots or
 * \Recordings, made when make is set. dir: MAX_PATH characters; false (and empty) when Downloads is not known. */
bool config_default_dir(bool record, bool make, WCHAR *dir);
/* The name of a file made at that time, without its ending. app: a program's file name or a window's title to put in
 * front of it with a "_", or NULL; as name_app makes it. out: NAME_CAP characters; returns its length. */
int name_format(int name, const SYSTEMTIME *t, const WCHAR *app, WCHAR *out);
/* That text as it goes into a file's name: a final ".exe" and what a file name cannot hold left out, a run of white
 * space made one space, no spaces or dots at either end, at most APP_CAP characters. out: APP_CAP characters, not
 * ended with a 0; returns its length, 0 when nothing is left (or app is NULL). */
int name_app(const WCHAR *app, WCHAR *out);

bool hotkey_parse(const WCHAR *s, UINT *mod, UINT *vk); /* "Ctrl+Alt+A", "F1", "none" */
void hotkey_format(UINT mod, UINT vk, WCHAR *out);      /* out: >= 40 chars; "none" if vk == 0 */
TbKey toolbar_action_default_key(int act);
void toolbar_resolve_keys(const ToolbarLayout *layout, ToolbarKeys *out);
uint64_t toolbar_pack_key(bool actions, int item, bool custom, TbKey key);
bool toolbar_unpack_key(ToolbarLayout *layout, uint64_t packed);

static inline bool beautify_parse_preset(const WCHAR *s, int *out)
{
    static const WCHAR *const kNames[BEAUTIFY_BG_COUNT] = {
        L"transparent", L"white", L"slate", L"ocean", L"emerald",
        L"sunset",      L"violet", L"dawn",  L"aurora", L"mist",
    };
    if (!s || !*s)
        return false;
    for (int i = 0; i < BEAUTIFY_BG_COUNT; i++) {
        if (arg_eq(s, kNames[i])) {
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
        L"none", L"glass", L"macos", L"browser", L"stack", L"mbp_black", L"mbp_silver",
    };
    if (!s || !*s)
        return false;
    for (int i = 0; i < BEAUTIFY_FRAME_COUNT; i++) {
        if (arg_eq(s, kNames[i])) {
            if (out)
                *out = i;
            return true;
        }
    }
    if (arg_eq(s, L"mbp-black")) {
        if (out)
            *out = BEAUTIFY_FRAME_MBP_BLACK;
        return true;
    }
    if (arg_eq(s, L"mbp-silver")) {
        if (out)
            *out = BEAUTIFY_FRAME_MBP_SILVER;
        return true;
    }
    return false;
}

static inline bool beautify_parse_padding(const WCHAR *s, int *out)
{
    static const WCHAR *const kNames[BEAUTIFY_PAD_COUNT] = {L"compact", L"standard", L"wide"};
    if (!s || !*s)
        return false;
    for (int i = 0; i < BEAUTIFY_PAD_COUNT; i++) {
        if (arg_eq(s, kNames[i])) {
            if (out)
                *out = i;
            return true;
        }
    }
    return false;
}
