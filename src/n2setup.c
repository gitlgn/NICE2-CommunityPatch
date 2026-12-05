/*
 * N2CDA: adds a "Mod-Einstellungen" group to the original setup dialog of N2_Setup.exe.
 * USER32!DialogBoxParamA in the exe's IAT is redirected; our dialog proc wraps the original:
 *   WM_INITDIALOG  original first, then enlarge the window, move OK/Abbrechen/Spielen/Benchmark
 *                  down and create the group with its controls (values from N2CDA.ini)
 *   OK / Spielen   write the values to N2CDA.ini, then let the original proceed
 * Strings are cp1252 (dialog is ANSI).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

void n2_log(const char *fmt, ...);
const char *n2_ini_path(void);

#define GROUP_DU 82                 /* extra dialog height in dialog units */
#define ID_BASE  4200

static DLGPROC g_orig_proc;
static HWND g_combo[5], g_wide;
static int g_en;                    /* English setup (BN_Setup.exe): English labels */

/* German text -> English text, used when g_en */
static const char *const k_en[][2] = {
    { "Mod-Einstellungen (N2CDA)", "Mod settings (N2CDA)" },
    { "Breitbild (mehr Sicht zur Seite statt Zoom)", "Widescreen (wider view instead of zoom)" },
    { "Landschaft-Details:", "Scenery detail:" },
    { "Gegner-Sichtweite:", "Opponent distance:" },
    { "Sichtweite-Regler:", "View dist. slider:" },
    { "HUD-Gr\xF6\xDF" "e:", "HUD size:" },
    { "Musik-Lautst\xE4rke:", "Music volume:" },
    { "Mittel", "Medium" }, { "Hoch", "High" }, { "Sehr hoch", "Very high" },
    { "Weit", "Far" }, { "Sehr weit", "Very far" }, { "Maximal", "Maximum" },
    { "Automatisch", "Automatic" },
};

static const char *tr(const char *s)
{
    int i;
    if (g_en)
        for (i = 0; i < (int)(sizeof k_en / sizeof k_en[0]); i++)
            if (!strcmp(s, k_en[i][0])) return k_en[i][1];
    return s;
}

/* one dropdown per ini key: label, key, default, values, value names */
static const struct {
    const char *label, *key; int def; int n; int val[6]; const char *txt[6];
} k_opt[5] = {
    /* row 1: what is drawn how far; row 2: menu slider + HUD; row 3: music (left) */
    { "Landschaft-Details:", "PolygonBudget", 9000, 4, { 2500, 5000, 9000, 12000 },
      { "Original", "Mittel", "Hoch", "Sehr hoch" } },
    { "Gegner-Sichtweite:", "AutoSichtweite", 2500, 4, { 1000, 2500, 4000, 6000 },
      { "Original", "Weit", "Sehr weit", "Maximal" } },
    { "Sichtweite-Regler:", "SichtweiteMax", 300, 4, { 100, 150, 200, 300 },
      { "100 % (Original)", "150 %", "200 %", "300 %" } },
    { "HUD-Gr\xF6\xDF" "e:", "HudScale", 0, 6, { 0, 100, 150, 200, 250, 300 },
      { "Automatisch", "Original (100 %)", "150 %", "200 %", "250 %", "300 %" } },
    { "Musik-Lautst\xE4rke:", "Volume", 800, 5, { 300, 500, 700, 850, 1000 },
      { "30 %", "50 %", "70 %", "85 %", "100 %" } },
};

static RECT du(HWND dlg, int x, int y, int w, int h)
{
    RECT r; r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    MapDialogRect(dlg, &r);
    return r;
}

static HWND mk(HWND dlg, const char *cls, const char *txt, DWORD style, int x, int y, int w, int h, int id)
{
    RECT r = du(dlg, x, y, w, h);
    HWND c = CreateWindowExA(0, cls, txt, WS_CHILD | WS_VISIBLE | style, r.left, r.top,
                             r.right - r.left, r.bottom - r.top, dlg, (HMENU)(INT_PTR)id,
                             GetModuleHandleA(NULL), NULL);
    SendMessageA(c, WM_SETFONT, SendMessageA(dlg, WM_GETFONT, 0, 0), FALSE);
    return c;
}

static void move_down(HWND dlg, int id, int dy)
{
    HWND c = GetDlgItem(dlg, id);
    RECT r;
    POINT p;
    if (!c) return;
    GetWindowRect(c, &r);
    p.x = r.left; p.y = r.top;
    ScreenToClient(dlg, &p);
    SetWindowPos(c, NULL, p.x, p.y + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

static void add_group(HWND dlg)
{
    static const int buttons[] = { 1, 2, 1000, 1006 };
    RECT d = du(dlg, 0, 0, 0, GROUP_DU), wr;
    int i, j, sel, cur, x, y;
    char buf[32];
    const char *ini = n2_ini_path();

    GetWindowRect(dlg, &wr);
    SetWindowPos(dlg, NULL, 0, 0, wr.right - wr.left, wr.bottom - wr.top + d.bottom, SWP_NOMOVE | SWP_NOZORDER);
    for (i = 0; i < 4; i++) move_down(dlg, buttons[i], d.bottom);

    mk(dlg, "BUTTON", tr("Mod-Einstellungen (N2CDA)"), BS_GROUPBOX, 7, 260, 286, GROUP_DU - 4, -1);
    g_wide = mk(dlg, "BUTTON", tr("Breitbild (mehr Sicht zur Seite statt Zoom)"), BS_AUTOCHECKBOX | WS_TABSTOP,
                20, 274, 180, 10, ID_BASE);
    SendMessageA(g_wide, BM_SETCHECK, GetPrivateProfileIntA("N2CDA", "Widescreen", 1, ini) ? BST_CHECKED : BST_UNCHECKED, 0);

    for (i = 0; i < 5; i++) {
        x = i & 1 ? 152 : 15;          /* two columns */
        y = 290 + (i >> 1) * 16;
        mk(dlg, "STATIC", tr(k_opt[i].label),SS_LEFT, x, y + 2, 64, 8, -1);
        g_combo[i] = mk(dlg, "COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, x + 66, y, 70, 90, ID_BASE + 1 + i);
        cur = GetPrivateProfileIntA("N2CDA", k_opt[i].key, k_opt[i].def, ini);
        sel = -1;
        for (j = 0; j < k_opt[i].n; j++) {
            SendMessageA(g_combo[i], CB_ADDSTRING, 0, (LPARAM)tr(k_opt[i].txt[j]));
            SendMessageA(g_combo[i], CB_SETITEMDATA, j, k_opt[i].val[j]);
            if (k_opt[i].val[j] == cur) sel = j;
        }
        if (sel < 0) {   /* hand-edited value from the ini: keep it selectable */
            _snprintf(buf, sizeof buf, g_en ? "Custom value (%d)" : "Eigener Wert (%d)", cur);
            sel = (int)SendMessageA(g_combo[i], CB_ADDSTRING, 0, (LPARAM)buf);
            SendMessageA(g_combo[i], CB_SETITEMDATA, sel, cur);
        }
        SendMessageA(g_combo[i], CB_SETCURSEL, sel, 0);
    }
}

static void save_group(void)
{
    const char *ini = n2_ini_path();
    char buf[16];
    int i, sel;
    WritePrivateProfileStringA("N2CDA", "Widescreen",
        SendMessageA(g_wide, BM_GETCHECK, 0, 0) == BST_CHECKED ? "1" : "0", ini);
    for (i = 0; i < 5; i++) {
        sel = (int)SendMessageA(g_combo[i], CB_GETCURSEL, 0, 0);
        if (sel < 0) continue;
        _snprintf(buf, sizeof buf, "%d", (int)SendMessageA(g_combo[i], CB_GETITEMDATA, sel, 0));
        WritePrivateProfileStringA("N2CDA", k_opt[i].key, buf, ini);
    }
    n2_log("setup: mod settings saved");
}

static INT_PTR CALLBACK hook_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    INT_PTR r;
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == 1006) && g_wide)
        save_group();
    r = g_orig_proc(dlg, msg, wp, lp);
    if (msg == WM_INITDIALOG) add_group(dlg);
    return r;
}

static INT_PTR WINAPI my_DialogBoxParamA(HINSTANCE hi, LPCSTR tmpl, HWND parent, DLGPROC proc, LPARAM lp)
{
    if (proc && !g_orig_proc && (ULONG_PTR)tmpl == 101) {
        g_orig_proc = proc;
        proc = hook_proc;
        n2_log("setup: adding mod settings group to dialog 101");
    }
    return DialogBoxParamA(hi, tmpl, parent, proc, lp);
}

void n2_setup_hook(int english)
{
    BYTE *base = (BYTE *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *imp;
    IMAGE_THUNK_DATA *ft, *ot;
    DWORD old;
    g_en = english;
    if (!dd->VirtualAddress) return;
    for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dd->VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char *)base + imp->Name, "USER32.dll") || !imp->OriginalFirstThunk) continue;
        ft = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        ot = (IMAGE_THUNK_DATA *)(base + imp->OriginalFirstThunk);
        for (; ot->u1.AddressOfData; ot++, ft++) {
            if (IMAGE_SNAP_BY_ORDINAL(ot->u1.Ordinal)) continue;
            if (strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(base + ot->u1.AddressOfData))->Name, "DialogBoxParamA")) continue;
            if (VirtualProtect(&ft->u1.Function, 4, PAGE_READWRITE, &old)) {
                ft->u1.Function = (DWORD)(ULONG_PTR)my_DialogBoxParamA;
                VirtualProtect(&ft->u1.Function, 4, old, &old);
                n2_log("setup: DialogBoxParamA hooked");
            }
            return;
        }
    }
}
