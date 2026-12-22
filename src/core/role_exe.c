/* The names Mica's processes carry in Task Manager. A process is named after its file, and every helper is
 * Mica.exe with a switch: next to an installed Mica.exe, each lasting kind of helper is therefore started through
 * a hard link of its own (Mica.OCR.exe). A link is the same file under a second name: it takes no room. Where one
 * cannot be made (FAT, a folder that cannot be written to), Mica.exe itself is started. */
#include "core/common.h"

#define MAIN_EXE L"Mica.exe"

static const struct {
    const WCHAR *mode, *name;
} kRoles[] = {
    {L"--shelf", L"Mica.Shelf.exe"},         {L"--settings", L"Mica.Settings.exe"},
    {L"--ocr", L"Mica.OCR.exe"},             {L"--translate", L"Mica.Translate.exe"},
    {L"--record", L"Mica.Record.exe"},       {L"--translate-offline", L"Mica.Translate.exe"},
};

static bool there(const WCHAR *path)
{
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool file_id(const WCHAR *path, BY_HANDLE_FILE_INFORMATION *id)
{
    HANDLE f = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, 0, NULL);
    bool ok = f != INVALID_HANDLE_VALUE && GetFileInformationByHandle(f, id);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    return ok;
}

static bool same_file(const WCHAR *a, const WCHAR *b)
{
    BY_HANDLE_FILE_INFORMATION x, y;
    return file_id(a, &x) && file_id(b, &y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber &&
           x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

/* Is link another name of exe? Made so when it is not: an update leaves the links on the file it replaced. */
static bool link_ready(const WCHAR *link, const WCHAR *exe)
{
    if (same_file(link, exe))
        return true;
    if (there(link) && !DeleteFileW(link)) { /* a helper of the old version still runs from it */
        WCHAR old[MAX_PATH + 24];
        wsprintfW(old, L"%s.%lu.old", link, GetTickCount()); /* the next start deletes Mica.*.old */
        if (!MoveFileExW(link, old, 0))
            return false;
    }
    return CreateHardLinkW(link, exe, NULL) || same_file(link, exe); /* or another process was faster */
}

bool app_exe(WCHAR *exe, int cap)
{
    DWORD n = GetModuleFileNameW(NULL, exe, (DWORD)cap);
    WCHAR *name = n && n < (DWORD)cap ? wcsrchr(exe, L'\\') : NULL;
    if (!name)
        return false;
    name++;
    for (int i = 0; i < COUNTOF(kRoles); i++)
        if (!lstrcmpiW(name, kRoles[i].name)) {
            lstrcpyW(name, MAIN_EXE); /* shorter than any of them */
            break;
        }
    return true;
}

bool helper_exe(const WCHAR *mode, WCHAR *exe, int cap)
{
    if (!app_exe(exe, cap))
        return false;
    WCHAR *name = wcsrchr(exe, L'\\') + 1, link[MAX_PATH];
    int dir = (int)(name - exe);
    if (lstrcmpiW(name, MAIN_EXE) || dir + 24 >= MAX_PATH || dir + 24 >= cap)
        return true;
    memcpy(link, exe, (size_t)dir * sizeof(WCHAR));
    /* A single portable file lies among the user's own files: no others are put next to it. */
    lstrcpyW(link + dir, L"Mica.com");
    if (!there(link))
        return true;
    for (int i = 0; i < COUNTOF(kRoles); i++)
        if (!lstrcmpW(mode, kRoles[i].mode)) {
            lstrcpyW(link + dir, kRoles[i].name);
            if (link_ready(link, exe))
                lstrcpyW(exe, link);
            break;
        }
    return true;
}

const WCHAR *helper_exe_name(int i)
{
    return i < COUNTOF(kRoles) ? kRoles[i].name : NULL;
}
