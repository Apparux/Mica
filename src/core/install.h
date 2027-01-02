/* Where the installer puts things, shared by the installer and the uninstaller.
 * Per-user, no admin rights: the Start menu shortcut and the HKCU uninstall key record
 * where Mica was installed, and the installer reads them to find an installation. */
#pragma once
#include "core/lang.h"

#define INSTALL_DIR L"%LOCALAPPDATA%\\Programs\\Mica" /* unless another folder is chosen */
#define MENU_FOLDER L"Mica"                  /* under the user's Start menu Programs */
#define MENU_APP_LNK L"Mica.lnk"
#define STARTUP_LNK L"Mica.lnk"              /* under the user's Startup folder (same as the preferences) */

#ifdef MICA_ARP_TEST_KEY
#define UNINSTALL_REG_KEY L"Software\\MicaCheckArpTemp"
#else
#define UNINSTALL_REG_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Mica"
#endif
#define INSTALL_PUBLISHER   L"dark-hxx"
#define INSTALL_URL_ABOUT   L"https://github.com/dark-hxx/Mica"
#define INSTALL_URL_HELP    L"https://github.com/dark-hxx/Mica/issues"
#define INSTALL_URL_UPDATES L"https://github.com/dark-hxx/Mica/releases"

/* The uninstaller's shortcut in MENU_FOLDER is named in the installer's language
 * ("Uninstall Mica.lnk", "卸载 Mica.lnk"). The installer writes the one of its
 * language and removes the others; the uninstaller removes them all. */
#define UNINSTALL_LNK_MAX 64
static inline void uninstall_lnk(int lang, WCHAR *out)
{
    lstrcpynW(out, lang_text(lang, S_UNINST_TITLE), UNINSTALL_LNK_MAX - 4);
    lstrcatW(out, L".lnk");
}

bool install_arp_write(const WCHAR *dir, const WCHAR *exe, DWORD size_kb);
bool install_arp_dir(WCHAR *dir);
void install_arp_remove(void);

/* setup.c: program file i (0 Mica.exe, 1 Mica.com) unpacked, for the caller to mem_free; NULL on failure */
uint8_t *setup_file(int i, DWORD *size);

#define UNINSTALL_CLASS L"Mica.uninstall"
enum { UNINST_ST_CONFIRM = 0, UNINST_ST_BUSY = 1, UNINST_ST_DONE = 2 };

int uninstall_main(bool silent); /* `Mica.exe --uninstall [/S]` */
bool uninstall_ui_run(int theme, const WCHAR *dir, void (*on_uninstall)(void *ctx), void *ctx);
#ifdef PREF_TEST
void uninstall_ui_test_probe(int *state, int *focus, bool *keys, RECT *card, RECT btn[2]);
#endif
