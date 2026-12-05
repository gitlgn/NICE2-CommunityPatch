/*
 * N2CDA - CD-Audio emulation for N.I.C.E. 2 / BreakNeck (Synetic, 1998)
 *
 * The game plays its music as Red Book CD tracks through mciSendCommandA
 * (device type MCI_DEVTYPE_CD_AUDIO, time format MSF). This DLL replaces
 * WINMM.dll in the game's import table (n2_std.exe / n2_arc.exe patched to
 * import "N2CDA.dll"), emulates the cdaudio device and plays
 * Music\TrackNN.(wav|mp3) through the MCI "mpegvideo" device instead.
 * Every other winmm function is forwarded to the system winmm.dll (n2cda.def).
 *
 * N2CDA.ini (next to the exe, optional):
 *   [N2CDA]
 *   MusicDir=Music        ; relative to exe dir or absolute
 *   Volume=800            ; 0..1000
 *   Log=1                 ; writes N2CDA.log
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

#define FAKE_DEVICE_ID 0x4E32
#define MAX_TRACKS 99
#define PREGAP_MS 2000

static char g_dir[MAX_PATH];
static char g_music[MAX_PATH];
static char g_ini[MAX_PATH];
static int g_volume = 800;
static int g_log = 0;
static FILE *g_logf;

static int g_open = 0;
static int g_ntracks = 0;
static char g_file[MAX_TRACKS + 1][MAX_PATH];
static DWORD g_len[MAX_TRACKS + 1];   /* ms */
static DWORD g_start[MAX_TRACKS + 1]; /* ms on the virtual disc */
static DWORD g_timefmt = MCI_FORMAT_MSF;
static int g_cur = 0;          /* current track, 0 = none */
static int g_playing = 0;
static int g_paused = 0;
static DWORD g_play_tick;      /* GetTickCount at playback start */
static DWORD g_play_from;      /* disc ms at playback start */
static DWORD g_play_to;        /* disc ms where playback should stop */
static int g_loaded = 0;       /* track currently opened as alias n2cda */

static SRWLOCK g_loglock = SRWLOCK_INIT;
static DWORD g_t0;

static void logf_(const char *fmt, ...)
{
    va_list ap;
    if (!g_log) return;
    AcquireSRWLockExclusive(&g_loglock);
    if (!g_logf) {
        char p[MAX_PATH];
        char exe[MAX_PATH], *b, *dot;
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        b = strrchr(exe, 0x5c); b = b ? b + 1 : exe;
        dot = strrchr(b, '.'); if (dot) *dot = 0;
        _snprintf(p, sizeof p, "%sN2CDA_%s.log", g_dir, b);
        g_logf = fopen(p, "w");
        if (!g_logf) { g_log = 0; ReleaseSRWLockExclusive(&g_loglock); return; }
    }
    if (!g_t0) g_t0 = GetTickCount();
    fprintf(g_logf, "[%7.2f] ", (GetTickCount() - g_t0) / 1000.0);
    va_start(ap, fmt);
    vfprintf(g_logf, fmt, ap);
    va_end(ap);
    fputc('\n', g_logf);
    fflush(g_logf);
    ReleaseSRWLockExclusive(&g_loglock);
}

void n2_log(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    buf[sizeof buf - 1] = 0;
    logf_("%s", buf);
}

static MCIERROR mcis(const char *fmt, ...)
{
    char cmd[1024], ret[256] = "";
    va_list ap;
    MCIERROR e;
    va_start(ap, fmt);
    _vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    cmd[sizeof cmd - 1] = 0;
    e = mciSendStringA(cmd, ret, sizeof ret, NULL);
    logf_("  mci '%s' -> %lu '%s'", cmd, (unsigned long)e, ret);
    return e;
}

static DWORD mcis_num(const char *fmt, ...)
{
    char cmd[1024], ret[64] = "";
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    cmd[sizeof cmd - 1] = 0;
    if (mciSendStringA(cmd, ret, sizeof ret, NULL)) return 0;
    return (DWORD)strtoul(ret, NULL, 10);
}

static void init_paths(HMODULE self)
{
    char *s;
    char rel[MAX_PATH];
    (void)self;
    GetModuleFileNameA(NULL, g_dir, MAX_PATH); /* exe dir */
    s = strrchr(g_dir, '\\');
    if (s) s[1] = 0;
    _snprintf(g_ini, MAX_PATH, "%sN2CDA.ini", g_dir);
    GetPrivateProfileStringA("N2CDA", "MusicDir", "Music", rel, MAX_PATH, g_ini);
    if (rel[0] && (rel[1] == ':' || (rel[0] == '\\' && rel[1] == '\\')))
        _snprintf(g_music, MAX_PATH, "%s", rel);
    else
        _snprintf(g_music, MAX_PATH, "%s%s", g_dir, rel);
    s = g_music + strlen(g_music);
    if (s > g_music && s[-1] != '\\') { s[0] = '\\'; s[1] = 0; }
    g_volume = GetPrivateProfileIntA("N2CDA", "Volume", 800, g_ini);
    if (g_volume < 0) g_volume = 0;
    if (g_volume > 1000) g_volume = 1000;
    g_log = GetPrivateProfileIntA("N2CDA", "Log", 1, g_ini);
}

const char *n2_exe_dir(void) { return g_dir; }
const char *n2_ini_path(void) { return g_ini; }

static void scan_tracks(void)
{
    static const char *ext[] = { "wav", "mp3", "ogg", "flac" };
    int t, i;
    DWORD pos = PREGAP_MS;
    g_ntracks = 0;
    for (t = 1; t <= MAX_TRACKS; t++) {
        char p[MAX_PATH];
        int found = 0;
        for (i = 0; i < 4 && !found; i++) {
            _snprintf(p, MAX_PATH, "%sTrack%02d.%s", g_music, t, ext[i]);
            if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) found = 1;
        }
        if (!found) break;
        strcpy(g_file[t], p);
        g_len[t] = 0;
        if (!mcis("open \"%s\" type mpegvideo alias n2scan", p)) {
            mcis("set n2scan time format milliseconds");
            g_len[t] = mcis_num("status n2scan length");
            mcis("close n2scan");
        }
        if (g_len[t] == 0) g_len[t] = 180000;
        g_start[t] = pos;
        /* N.I.C.E. 2 keeps only minutes/seconds of the MSF start position
           (dwReturn & 0xffff), so every track has to start on a full second
           plus a 2 s gap like a real disc. */
        pos += (g_len[t] + 999) / 1000 * 1000 + PREGAP_MS;
        g_ntracks = t;
        logf_("track %d: %s  len=%lu ms start=%lu", t, p, (unsigned long)g_len[t], (unsigned long)g_start[t]);
    }
    logf_("%d tracks found in %s", g_ntracks, g_music);
}

/* ---- time format conversion ---- */
static DWORD ms_to_fmt(DWORD ms, int track_rel_track)
{
    DWORD f = (ms % 1000) * 75 / 1000, s = (ms / 1000) % 60, m = ms / 60000;
    switch (g_timefmt) {
    case MCI_FORMAT_MILLISECONDS: return ms;
    case MCI_FORMAT_TMSF: return MCI_MAKE_TMSF(track_rel_track, m, s, f);
    default: return MCI_MAKE_MSF(m, s, f);
    }
}

static DWORD fmt_to_ms(DWORD v)
{
    switch (g_timefmt) {
    case MCI_FORMAT_MILLISECONDS: return v;
    case MCI_FORMAT_TMSF: {
        int t = MCI_TMSF_TRACK(v);
        DWORD off = MCI_TMSF_MINUTE(v) * 60000 + MCI_TMSF_SECOND(v) * 1000 + MCI_TMSF_FRAME(v) * 1000 / 75;
        if (t < 1) t = 1;
        if (t > g_ntracks) t = g_ntracks;
        return (g_ntracks ? g_start[t] : 0) + off;
    }
    default:
        return MCI_MSF_MINUTE(v) * 60000 + MCI_MSF_SECOND(v) * 1000 + MCI_MSF_FRAME(v) * 1000 / 75;
    }
}

static int track_at(DWORD ms)
{
    int t;
    for (t = g_ntracks; t >= 1; t--)
        if (ms + 1000 >= g_start[t]) return t; /* slack for truncated MSF frames */
    return g_ntracks ? 1 : 0;
}

static DWORD disc_end(void)
{
    return g_ntracks ? g_start[g_ntracks] + g_len[g_ntracks] : PREGAP_MS;
}

static DWORD cur_pos_ms(void)
{
    DWORD p;
    if (!g_playing || g_paused) return g_play_from;
    p = g_play_from + (GetTickCount() - g_play_tick);
    if (p >= g_play_to) { g_playing = 0; return g_play_to; }
    return p;
}

int n2_wave_play(const char *path, DWORD off_ms, DWORD end_ms, int volume);
void n2_wave_stop(void);
void n2_wave_pause(int on);
static int g_wavemode = 0;     /* 1 = current track plays through n2wave.c (waveOut) */

static void stop_music(void)
{
    if (g_loaded) {
        { void n2_audio_on_stop(void); n2_audio_on_stop(); }
        if (g_wavemode) n2_wave_stop();
        else {
            mcis("stop n2cda");
            mcis("close n2cda");
        }
        g_loaded = 0;
        g_wavemode = 0;
    }
    g_playing = 0;
    g_paused = 0;
}

static MCIERROR start_play(DWORD from_ms, DWORD to_ms)
{
    int t = track_at(from_ms);
    DWORD off, end_in_track;
    if (!t) return MCIERR_OUTOFRANGE;
    if (from_ms < g_start[t]) from_ms = g_start[t];
    off = from_ms - g_start[t];
    if (off >= g_len[t]) off = 0;
    end_in_track = g_len[t];
    if (to_ms > from_ms && to_ms < g_start[t] + g_len[t]) end_in_track = to_ms - g_start[t];
    stop_music();
    if (n2_wave_play(g_file[t], off, end_in_track, g_volume) == 0) {
        g_loaded = t;
        g_wavemode = 1;
    } else {
        if (mcis("open \"%s\" type mpegvideo alias n2cda", g_file[t])) return MCIERR_HARDWARE;
        g_loaded = t;
        mcis("set n2cda time format milliseconds");
        mcis("setaudio n2cda volume to %d", g_volume);
        if (mcis("play n2cda from %lu to %lu", (unsigned long)off, (unsigned long)end_in_track)) return MCIERR_HARDWARE;
    }
    g_cur = t;
    g_playing = 1;
    g_paused = 0;
    g_play_tick = GetTickCount();
    g_play_from = g_start[t] + off;
    g_play_to = g_start[t] + end_in_track;
    logf_("PLAY track %d from %lu ms to %lu ms", t, (unsigned long)off, (unsigned long)end_in_track);
    { void n2_audio_on_play(void); n2_audio_on_play(); }
    return 0;
}

static void notify(DWORD_PTR cb, DWORD flags, UINT status)
{
    if ((flags & MCI_NOTIFY) && cb)
        PostMessageA((HWND)cb, MM_MCINOTIFY, status, FAKE_DEVICE_ID);
}

static int is_cd_open(DWORD flags, LPMCI_OPEN_PARMSA p)
{
    if (!p || !(flags & MCI_OPEN_TYPE)) return 0;
    if (flags & MCI_OPEN_TYPE_ID)
        return LOWORD((DWORD_PTR)p->lpstrDeviceType) == MCI_DEVTYPE_CD_AUDIO;
    return p->lpstrDeviceType && _stricmp(p->lpstrDeviceType, "cdaudio") == 0;
}

MCIERROR WINAPI N2_mciSendCommandA(MCIDEVICEID id, UINT msg, DWORD_PTR flags, DWORD_PTR param)
{
    if (msg == MCI_OPEN && is_cd_open((DWORD)flags, (LPMCI_OPEN_PARMSA)param)) {
        LPMCI_OPEN_PARMSA p = (LPMCI_OPEN_PARMSA)param;
        logf_("MCI_OPEN cdaudio flags=%08lx", (unsigned long)flags);
        if (!g_open) { scan_tracks(); g_timefmt = MCI_FORMAT_MSF; }
        g_open = 1;
        p->wDeviceID = FAKE_DEVICE_ID;
        notify(p->dwCallback, (DWORD)flags, MCI_NOTIFY_SUCCESSFUL);
        return 0;
    }
    if (id != FAKE_DEVICE_ID || !g_open)
        return mciSendCommandA(id, msg, flags, param);

    switch (msg) {
    case MCI_CLOSE:
        logf_("MCI_CLOSE");
        stop_music();
        g_open = 0;
        return 0;
    case MCI_SET: {
        LPMCI_SET_PARMS p = (LPMCI_SET_PARMS)param;
        if ((flags & MCI_SET_TIME_FORMAT) && p) g_timefmt = p->dwTimeFormat;
        logf_("MCI_SET flags=%08lx fmt=%lu", (unsigned long)flags, (unsigned long)g_timefmt);
        if (flags & MCI_SET_DOOR_OPEN) stop_music();
        return 0;
    }
    case MCI_STATUS: {
        LPMCI_STATUS_PARMS p = (LPMCI_STATUS_PARMS)param;
        int t = (flags & MCI_TRACK) ? (int)p->dwTrack : 0;
        DWORD_PTR r = 0;
        if (!p) return MCIERR_NULL_PARAMETER_BLOCK;
        if (t && (t < 1 || t > g_ntracks)) { logf_("MCI_STATUS bad track %d", t); return MCIERR_OUTOFRANGE; }
        switch (p->dwItem) {
        case MCI_STATUS_NUMBER_OF_TRACKS: r = g_ntracks; break;
        case MCI_STATUS_LENGTH:
            r = t ? ms_to_fmt(g_len[t], t) : ms_to_fmt(disc_end(), 1);
            if (g_timefmt == MCI_FORMAT_TMSF) r = t ? MCI_MAKE_MSF(g_len[t] / 60000, (g_len[t] / 1000) % 60, (g_len[t] % 1000) * 75 / 1000) : r;
            break;
        case MCI_STATUS_POSITION:
            if (t) r = (g_timefmt == MCI_FORMAT_TMSF) ? MCI_MAKE_TMSF(t, 0, 0, 0) : ms_to_fmt(g_start[t], t);
            else if (flags & MCI_STATUS_START) r = ms_to_fmt(g_ntracks ? g_start[1] : 0, 1);
            else {
                DWORD ms = cur_pos_ms();
                int ct = track_at(ms);
                r = (g_timefmt == MCI_FORMAT_TMSF && ct) ? ms_to_fmt(ms - g_start[ct], ct) : ms_to_fmt(ms, ct);
            }
            break;
        case MCI_STATUS_MODE:
            cur_pos_ms();
            r = g_paused ? MCI_MODE_PAUSE : (g_playing ? MCI_MODE_PLAY : MCI_MODE_STOP);
            break;
        case MCI_STATUS_MEDIA_PRESENT: r = g_ntracks > 0; break;
        case MCI_STATUS_READY: r = TRUE; break;
        case MCI_STATUS_TIME_FORMAT: r = g_timefmt; break;
        case MCI_STATUS_CURRENT_TRACK: r = g_playing ? track_at(cur_pos_ms()) : (g_cur ? g_cur : 1); break;
        case MCI_CDA_STATUS_TYPE_TRACK: r = MCI_CDA_TRACK_AUDIO; break;
        default:
            logf_("MCI_STATUS unsupported item %lu", (unsigned long)p->dwItem);
            return MCIERR_UNSUPPORTED_FUNCTION;
        }
        p->dwReturn = r;
        logf_("MCI_STATUS item=%lu track=%d flags=%08lx -> %08lx", (unsigned long)p->dwItem, t, (unsigned long)flags, (unsigned long)r);
        return 0;
    }
    case MCI_PLAY: {
        LPMCI_PLAY_PARMS p = (LPMCI_PLAY_PARMS)param;
        DWORD from = (p && (flags & MCI_FROM)) ? fmt_to_ms(p->dwFrom) : cur_pos_ms();
        DWORD to = (p && (flags & MCI_TO)) ? fmt_to_ms(p->dwTo) : disc_end();
        MCIERROR e;
        logf_("MCI_PLAY flags=%08lx from=%08lx(%lu ms) to=%lu ms", (unsigned long)flags,
              p ? (unsigned long)p->dwFrom : 0UL, (unsigned long)from, (unsigned long)to);
        e = start_play(from, to);
        if (!e && p) notify(p->dwCallback, (DWORD)flags, MCI_NOTIFY_SUCCESSFUL);
        return e;
    }
    case MCI_STOP:
        logf_("MCI_STOP");
        g_play_from = cur_pos_ms();
        stop_music();
        return 0;
    case MCI_PAUSE:
        logf_("MCI_PAUSE");
        if (g_playing && !g_paused) {
            g_play_from = cur_pos_ms();
            if (g_wavemode) n2_wave_pause(1); else mcis("pause n2cda");
            g_paused = 1;
        }
        return 0;
    case MCI_RESUME:
        logf_("MCI_RESUME");
        if (g_playing && g_paused) {
            if (g_wavemode) n2_wave_pause(0); else mcis("resume n2cda");
            g_paused = 0;
            g_play_tick = GetTickCount();
        }
        return 0;
    case MCI_SEEK: {
        LPMCI_SEEK_PARMS p = (LPMCI_SEEK_PARMS)param;
        stop_music();
        if (flags & MCI_SEEK_TO_START) g_play_from = g_ntracks ? g_start[1] : 0;
        else if (flags & MCI_SEEK_TO_END) g_play_from = disc_end();
        else if (p && (flags & MCI_TO)) g_play_from = fmt_to_ms(p->dwTo);
        logf_("MCI_SEEK -> %lu ms", (unsigned long)g_play_from);
        return 0;
    }
    case MCI_INFO: {
        LPMCI_INFO_PARMSA p = (LPMCI_INFO_PARMSA)param;
        if (p && p->lpstrReturn && p->dwRetSize) {
            lstrcpynA(p->lpstrReturn, "N2CDA CD-Audio Emulation", p->dwRetSize);
        }
        logf_("MCI_INFO flags=%08lx", (unsigned long)flags);
        return 0;
    }
    case MCI_GETDEVCAPS: {
        LPMCI_GETDEVCAPS_PARMS p = (LPMCI_GETDEVCAPS_PARMS)param;
        if (p) p->dwReturn = (p->dwItem == MCI_GETDEVCAPS_DEVICE_TYPE) ? MCI_DEVTYPE_CD_AUDIO
                           : (p->dwItem == MCI_GETDEVCAPS_CAN_PLAY || p->dwItem == MCI_GETDEVCAPS_HAS_AUDIO) ? TRUE : FALSE;
        return 0;
    }
    default:
        logf_("unhandled MCI msg %04x flags=%08lx", msg, (unsigned long)flags);
        return 0;
    }
}

LSTATUS WINAPI N2_RegOpenKeyExA(HKEY k, LPCSTR sub, DWORD opt, REGSAM sam, PHKEY out);
LSTATUS WINAPI N2_RegQueryValueExA(HKEY k, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD len);
LSTATUS WINAPI N2_RegCloseKey(HKEY k);

/* Log the game's registry view (same process => same UAC virtualization). */
static void log_config(void)
{
    HKEY k;
    char sel[64] = "", path[160];
    DWORD sz = sizeof sel, v, vs;
    static const char *vals[] = { "Xres", "Yres", "Depth", "Device", "Filter", "Flags", "Primary" };
    int i;
    if (!g_log) return;
    {
        HANDLE tok;
        DWORD el = 0, virt = 0, n;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            GetTokenInformation(tok, TokenElevation, &el, sizeof el, &n);
            GetTokenInformation(tok, TokenVirtualizationEnabled, &virt, sizeof virt, &n);
            CloseHandle(tok);
        }
        logf_("process elevated=%lu uac-virtualization=%lu", (unsigned long)el, (unsigned long)virt);
    }
    if (N2_RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\SYNETIC\\HAND\\V2", 0, KEY_ALL_ACCESS, &k) == 0) {
        vs = 4; if (RegQueryValueExA(k, "SichtWeite", NULL, NULL, (BYTE *)&v, &vs) == 0) logf_("reg SichtWeite=%lu", (unsigned long)v);
        vs = 4; if (RegQueryValueExA(k, "BetaOptions", NULL, NULL, (BYTE *)&v, &vs) == 0) logf_("reg BetaOptions=%08lx", (unsigned long)v);
        vs = sizeof path; if (N2_RegQueryValueExA(k, "Source", NULL, NULL, (BYTE *)path, &vs) == 0) logf_("reg Source/Destination -> '%s'", path);
        N2_RegCloseKey(k);
    }
    if (N2_RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\SYNETIC\\HAND\\V2\\Setup", 0, KEY_ALL_ACCESS, &k) == 0) {
        RegQueryValueExA(k, "ConfigSelected", NULL, NULL, (BYTE *)sel, &sz);
        RegCloseKey(k);
    }
    logf_("reg ConfigSelected='%s'", sel);
    _snprintf(path, sizeof path, "Software\\SYNETIC\\HAND\\V2\\Setup\\%s", sel);
    if (N2_RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_ALL_ACCESS, &k) == 0) {
        for (i = 0; i < 7; i++) {
            vs = 4; v = 0xffffffff;
            RegQueryValueExA(k, vals[i], NULL, NULL, (BYTE *)&v, &vs);
            logf_("reg   %s=%lu", vals[i], (unsigned long)v);
        }
        RegCloseKey(k);
    } else logf_("reg config key missing");
    if (N2_RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\SYNETIC\\HAND\\V2\\Setup\\Direct3D (dgVoodoo)", 0, KEY_ALL_ACCESS, &k) == 0) {
        vs = 4; v = 0xffffffff; RegQueryValueExA(k, "Xres", NULL, NULL, (BYTE *)&v, &vs);
        logf_("reg D3D key visible, Xres=%lu", (unsigned long)v); RegCloseKey(k);
    } else logf_("reg D3D key NOT visible");
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        init_paths(h);
        logf_("N2CDA loaded, music dir %s, volume %d", g_music, g_volume);
        log_config();
        { void n2_diag_init(void); void n2_apply_patches(void); n2_diag_init(); n2_apply_patches(); }
        {   /* setup tool: German N2_Setup.exe / English BN_Setup.exe */
            char e[MAX_PATH], *b; void n2_setup_hook(int english);
            GetModuleFileNameA(NULL, e, MAX_PATH); b = strrchr(e, 0x5c); b = b ? b + 1 : e;
            if (!_stricmp(b, "n2_setup.exe")) n2_setup_hook(0);
            else if (!_stricmp(b, "bn_setup.exe")) n2_setup_hook(1);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_logf) fclose(g_logf);
    }
    return TRUE;
}
