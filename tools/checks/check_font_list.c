/* Public font_list.h unit checks: catalog filtering, ordering, and annotation font interning. */
#include "ui/font_list.h"
#include "core/lang.h"

static int checks, failures;

static void check(bool ok, const char *message)
{
    checks++;
    if (!ok) {
        DWORD n;
        failures++;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "FAIL: ", 6, &n, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), message, (DWORD)lstrlenA(message), &n, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2, &n, NULL);
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, WCHAR *cmd, int show)
{
    (void)inst; (void)prev; (void)cmd; (void)show;
    lang_choose(LG_ZH_CN);

    WCHAR clean[LF_FACESIZE];
    check(font_face_sanitize(L"  Segoe UI  ", clean) && !lstrcmpW(clean, L"Segoe UI"),
          "font_face_sanitize did not trim valid face");
    check(!font_face_sanitize(L"@Microsoft YaHei", clean) && !font_face_sanitize(L"Bad\nFace", clean) &&
              !font_face_sanitize(L"   ", clean),
          "font_face_sanitize accepted invalid face");

    static const WCHAR *const kProbeFaces[] = {
        L"Segoe UI", L"Consolas", L"KaiTi", L"SimHei", L"Microsoft YaHei",
        L"Microsoft YaHei UI", L"MicaMissingFontXYZ", L"Segoe UI Symbol",
    };
    font_list_invalidate();
    bool before_cat[COUNTOF(kProbeFaces)];
    for (int i = 0; i < COUNTOF(kProbeFaces); i++)
        before_cat[i] = font_list_installed(kProbeFaces[i]);

    int cat_n = 0;
    const FontEntry *cat = font_list_get(&cat_n);
    check(cat != NULL && cat_n > 0, "font_list_get returned empty font catalog");
    for (int i = 0; i < COUNTOF(kProbeFaces); i++)
        check(font_list_installed(kProbeFaces[i]) == before_cat[i],
              "font_list_installed parity broke after font_list_get (cross-locale alias regression)");
    check(!before_cat[6] && !before_cat[7], "Missing or denied font reported as installed");

    for (int i = 0; i < cat_n; i++)
        check(cat[i].face[0] != L'@' && lstrcmpiW(cat[i].face, L"Marlett") != 0 &&
                  lstrcmpiW(cat[i].face, L"Webdings") != 0 && lstrcmpiW(cat[i].face, L"Segoe UI Symbol") != 0,
              "font_list_get included a vertical or denied icon/symbol font");

    int rec_cnt = 0, ord_buf[64];
    int ord_n = font_list_order(true, 2, ord_buf, COUNTOF(ord_buf), &rec_cnt);
    check(ord_n > 0 && rec_cnt > 0 && rec_cnt <= ord_n, "font_list_order(UI) returned no recommended fonts");
    int script_rec = -1;
    int script_n = font_list_order(false, 1, ord_buf, COUNTOF(ord_buf), &script_rec);
    check(script_rec == 0 && script_n >= 0, "font_list_order(script) must report rec_count == 0");

    if (cat && ord_n > 0) {
        uint16_t id0 = annot_font_intern(L"");
        uint16_t id1 = annot_font_intern(cat[ord_buf[0]].face);
        uint16_t id2 = annot_font_intern(cat[ord_buf[0]].face);
        uint16_t id_missing = annot_font_intern(L"MicaMissingFontXYZ");
        check(id0 == 0 && id1 > 0 && id1 == id2 && !lstrcmpiW(annot_font_name(id1), cat[ord_buf[0]].face) &&
                  !lstrcmpiW(annot_font_resolve(id1), cat[ord_buf[0]].face) &&
                  !lstrcmpW(annot_font_resolve(id_missing), ui_font_face()),
              "Annotation font intern/resolve contract failed");
    }

    char result[96];
    DWORD n;
    int length = wsprintfA(result, "%d checks, %d failures\r\n", checks, failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), result, length, &n, NULL);
    return failures ? 1 : 0;
}
