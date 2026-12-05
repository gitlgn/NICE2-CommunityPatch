/*
 * Registry redirect for N.I.C.E. 2: HKLM\Software\SYNETIC\...  ->  HKCU\<RegistryKey>\...
 * The game, its launcher and setup tool keep their settings under HKLM, which needs admin
 * rights on modern Windows. The patched exes import these Reg* functions from N2CDA.dll
 * instead of ADVAPI32.dll; everything not below Software\SYNETIC is passed through.
 *
 * N2CDA.ini [N2CDA] RegistryKey (default Software\SYNETIC) lets several installs (e.g. English
 * and German) keep separate settings. On first use the tree is copied once: from
 * HKCU\Software\SYNETIC if that exists and differs from RegistryKey, else from HKLM.
 *
 * The values "Source" and "Destination" in ...\HAND\V2 are install paths (the game reads data
 * and starts n2_setup.exe from there); they are always answered with this install's folder.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

void n2_log(const char *fmt, ...);
const char *n2_exe_dir(void);   /* with trailing backslash */
const char *n2_ini_path(void);

static char g_root[200];
static HKEY g_v2[32];           /* open handles of ...\HAND\V2 */

static const char *root(void)
{
    if (!g_root[0]) {
        GetPrivateProfileStringA("N2CDA", "RegistryKey", "Software\\SYNETIC", g_root, sizeof g_root, n2_ini_path());
        if (!g_root[0]) lstrcpyA(g_root, "Software\\SYNETIC");
    }
    return g_root;
}

/* returns the part after "Software\SYNETIC" (may be ""), or NULL if not a SYNETIC path */
static LPCSTR synetic_rest(HKEY k, LPCSTR sub)
{
    if (k != HKEY_LOCAL_MACHINE || !sub) return NULL;
    while (*sub == '\\') sub++;
    if (_strnicmp(sub, "Software\\SYNETIC", 16) == 0 && (sub[16] == 0 || sub[16] == '\\')) return sub + 16;
    return NULL;
}

static int is_v2(LPCSTR rest)
{
    return _stricmp(rest, "\\HAND\\V2") == 0 || _stricmp(rest, "\\HAND\\V2\\") == 0;
}

static void track(HKEY h, int on)
{
    int i;
    for (i = 0; i < 32; i++) {
        if (on && !g_v2[i]) { g_v2[i] = h; return; }
        if (!on && g_v2[i] == h) { g_v2[i] = NULL; return; }
    }
}

static int tracked(HKEY h)
{
    int i;
    for (i = 0; i < 32; i++) if (h && g_v2[i] == h) return 1;
    return 0;
}

static void copy_tree(HKEY src, HKEY dst)
{
    char name[256];
    BYTE data[4096];
    DWORD i, nl, dl, type;
    for (i = 0;; i++) {
        nl = sizeof name; dl = sizeof data;
        if (RegEnumValueA(src, i, name, &nl, NULL, &type, data, &dl) != 0) break;
        RegSetValueExA(dst, name, 0, type, data, dl);
    }
    for (i = 0;; i++) {
        HKEY s, d;
        nl = sizeof name;
        if (RegEnumKeyExA(src, i, name, &nl, NULL, NULL, NULL, NULL) != 0) break;
        if (RegOpenKeyExA(src, name, 0, KEY_READ, &s) == 0) {
            if (RegCreateKeyExA(dst, name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &d, NULL) == 0) {
                copy_tree(s, d);
                RegCloseKey(d);
            }
            RegCloseKey(s);
        }
    }
}

static void migrate_once(void)
{
    static int done = 0;
    HKEY src, dst;
    DWORD disp;
    const char *from = "HKLM";
    if (done) return;
    done = 1;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, root(), 0, KEY_READ, &dst) == 0) {
        RegCloseKey(dst);
        return; /* already there */
    }
    if (_stricmp(root(), "Software\\SYNETIC") != 0 &&
        RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\SYNETIC", 0, KEY_READ, &src) == 0) {
        from = "HKCU\\Software\\SYNETIC";
    } else if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\SYNETIC", 0, KEY_READ, &src) != 0) {
        return;
    }
    if (RegCreateKeyExA(HKEY_CURRENT_USER, root(), 0, NULL, 0, KEY_ALL_ACCESS, NULL, &dst, &disp) == 0) {
        copy_tree(src, dst);
        n2_log("registry: copied %s to HKCU\\%s", from, root());
        RegCloseKey(dst);
    }
    RegCloseKey(src);
}

static void map_sub(LPCSTR rest, char *out, int n)
{
    _snprintf(out, n, "%s%s", root(), rest);
    out[n - 1] = 0;
}

LSTATUS WINAPI N2_RegOpenKeyExA(HKEY k, LPCSTR sub, DWORD opt, REGSAM sam, PHKEY out)
{
    LPCSTR rest = synetic_rest(k, sub);
    LSTATUS r;
    char p[512];
    if (!rest) return RegOpenKeyExA(k, sub, opt, sam, out);
    migrate_once();
    map_sub(rest, p, sizeof p);
    r = RegOpenKeyExA(HKEY_CURRENT_USER, p, opt, sam, out);
    if (r == 0 && is_v2(rest)) track(*out, 1);
    return r;
}

LSTATUS WINAPI N2_RegCreateKeyExA(HKEY k, LPCSTR sub, DWORD res, LPSTR cls, DWORD opt, REGSAM sam,
                                  const LPSECURITY_ATTRIBUTES sa, PHKEY out, LPDWORD disp)
{
    LPCSTR rest = synetic_rest(k, sub);
    LSTATUS r;
    char p[512];
    if (!rest) return RegCreateKeyExA(k, sub, res, cls, opt, sam, sa, out, disp);
    migrate_once();
    map_sub(rest, p, sizeof p);
    r = RegCreateKeyExA(HKEY_CURRENT_USER, p, res, cls, opt, sam, sa, out, disp);
    if (r == 0 && is_v2(rest)) track(*out, 1);
    return r;
}

LSTATUS WINAPI N2_RegQueryValueExA(HKEY k, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD len)
{
    if (tracked(k) && name && (_stricmp(name, "Source") == 0 || _stricmp(name, "Destination") == 0)) {
        const char *dir = n2_exe_dir();
        DWORD need = (DWORD)strlen(dir) + 1;
        if (type) *type = REG_SZ;
        if (!len) return data ? ERROR_INVALID_PARAMETER : 0;
        if (!data) { *len = need; return 0; }
        if (*len < need) { *len = need; return ERROR_MORE_DATA; }
        memcpy(data, dir, need);
        *len = need;
        return 0;
    }
    return RegQueryValueExA(k, name, res, type, data, len);
}

LSTATUS WINAPI N2_RegCloseKey(HKEY k)
{
    track(k, 0);
    return RegCloseKey(k);
}
