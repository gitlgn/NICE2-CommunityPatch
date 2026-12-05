/*
 * Runtime patches for the N.I.C.E. 2 executables (applied by N2CDA.dll at load time).
 *
 * View distance slider: the options menu clamps every slider to 0..100 (step 5).
 * The engine itself takes larger values for "SichtWeite" (100 = 2x, 250 = 5x base distance).
 * The increment handler starts with
 *     8D 04 BF            lea eax,[edi+edi*4]      ; edi = slider index
 *     B9 64 00 00 00      mov ecx,100              ; upper bound for all sliders
 *     8D 04 80            lea eax,[eax+eax*4]
 *     66 83 04 45 ...     add word [eax*2+table],5
 * Slider index 2 is the view distance. The "mov ecx,100" is replaced by a call to
 * view_clamp(), which returns 100 for other sliders and SichtweiteMax (N2CDA.ini) for index 2.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <string.h>

void n2_log(const char *fmt, ...);
const char *n2_ini_path(void);

static DWORD g_view_max = 300;

static __declspec(naked) void view_clamp(void)
{
    __asm {
        mov ecx, 100
        cmp edi, 2
        jne done
        mov ecx, g_view_max
    done:
        ret
    }
}

static BYTE *find(BYTE *lo, DWORD len, const BYTE *sig, DWORD n)
{
    DWORD i;
    for (i = 0; i + n <= len; i++)
        if (lo[i] == sig[0] && memcmp(lo + i, sig, n) == 0) return lo + i;
    return NULL;
}

/*
 * Widescreen (Hor+): every camera setup stores a focal length derived from the render width
 * ("fstp dword ptr [CAM]"), so wider modes only zoom in (Hor-). Each of these stores is
 * replaced by "call focal_store; nop": if the current mode is wider than 4:3 the value is
 * scaled by (4*H)/(3*W) first, i.e. the focal length of a 4:3 view with the same height.
 * Addresses per German GOG executable (patch 1.0.4), identified by PE timestamp; the number
 * of stores found must match, otherwise nothing is patched.
 */
static DWORD *g_pw, *g_ph, *g_pcam;
static DWORD g_num, g_den;

/*
 * Object culling: every 3D object draw variant (5 per exe) skips objects whose bounding sphere
 * lies outside a fixed 4:3 view: |x| - r <= z*5.0/f + 5.0 and |y| - r <= z*3.75/f + 3.75.
 * With Hor+ small objects near the screen edges (e.g. wheels of cars next to you) vanished
 * while the car body was still drawn. The two constants 5.0 / -5.0 are used by nothing else
 * (5 references each), so they are rewritten for the current aspect ratio: 3.75 * W/H, at
 * least the mirror's 153:58. This only makes the test more generous, never hides anything.
 */
static float *g_cull;

static void cull_update(void)
{
    float a = 4.0f / 3.0f;
    if (*g_ph) a = (float)*g_pw / (float)*g_ph;
    if (a < 153.0f / 58.0f) a = 153.0f / 58.0f;
    g_cull[0] = 3.75f * a;
    g_cull[1] = -3.75f * a;
}

static void patch_cull(BYTE *lo, DWORD len)
{
    DWORD i, j, a, found = 0, cand = 0, old;
    for (i = 0; i + 30 <= len; i++) {
        if (lo[i] != 0xD8 || lo[i + 1] != 0x0D) continue;          /* fmul dword ptr [a] */
        a = *(DWORD *)(lo + i + 2);
        for (j = i + 6; j < i + 30; j++)
            if (lo[j] == 0xD8 && lo[j + 1] == 0x25 && *(DWORD *)(lo + j + 2) == a + 4) break;  /* fsub [a+4] */
        if (j == i + 30) continue;
        if (IsBadReadPtr((void *)a, 8) || ((float *)a)[0] != 5.0f || ((float *)a)[1] != -5.0f) continue;
        if (cand && cand != a) { n2_log("patch: object culling ambiguous, skipped"); return; }
        cand = a; found++;
    }
    if (found != 5) { if (found) n2_log("patch: object culling sites %lu (expected 5), skipped", found); return; }
    if (!VirtualProtect((void *)cand, 8, PAGE_READWRITE, &old)) return;
    g_cull = (float *)cand;
    cull_update();
    n2_log("patch: object culling widened for Hor+ (constants at %08lx, 5 sites)", cand);
}

static __declspec(naked) void focal_store(void)
{
    __asm {
        pushfd
        push eax
        push ecx
        push edx
        mov ecx, g_ph
        mov eax, [ecx]
        shl eax, 2              ; 4*H
        mov ecx, g_pw
        mov edx, [ecx]
        lea edx, [edx + edx*2]  ; 3*W
        test edx, edx
        jz store
        cmp eax, edx
        jae store               ; 4:3 or narrower: unchanged
        mov g_num, eax
        mov g_den, edx
        fimul dword ptr g_num
        fidiv dword ptr g_den
    store:
        mov ecx, g_pcam
        fstp dword ptr [ecx]
        cmp g_cull, 0
        je done
        call cull_update
    done:
        pop edx
        pop ecx
        pop eax
        popfd
        ret
    }
}

static const struct { DWORD ts, w, h, cam, n; const char *name; } k_wide[] = {
    { 0x3b137c56, 0x5fccb4, 0x5fcec4, 0x5a5550, 13, "n2_std (DE)" },
    { 0x3b137b62, 0x4e1a94, 0x4e1ca4, 0x485770, 18, "n2_arc (DE)" },
    { 0x3b137bd7, 0x4d5c2c, 0x4d5e3c, 0x47e4c8, 18, "n2_lite (DE)" },
    { 0x3729b352, 0x5cc824, 0x5cca34, 0x5750c0, 14, "n2_netz (DE)" },
    { 0x3b137a73, 0x4d4b1c, 0x4d4d2c, 0x47d3b8, 18, "n2l_netz (DE)" },
    { 0x3b137c4b, 0x5fcc74, 0x5fce84, 0x5a5510, 13, "n2_std (EN)" },
    { 0x3b1f8318, 0x4e1a74, 0x4e1c84, 0x485750, 18, "n2_arc (EN)" },
};

static void patch_widescreen(BYTE *base, IMAGE_NT_HEADERS *nt, IMAGE_SECTION_HEADER *s)
{
    BYTE *lo = base + s->VirtualAddress, *p;
    DWORD len = s->Misc.VirtualSize, i, k, found = 0, old;
    BYTE sig[6];
    BYTE *hits[32];
    if (!GetPrivateProfileIntA("N2CDA", "Widescreen", 1, n2_ini_path())) { n2_log("patch: widescreen off (Widescreen=0)"); return; }
    for (k = 0; k < sizeof k_wide / sizeof k_wide[0]; k++)
        if (k_wide[k].ts == nt->FileHeader.TimeDateStamp) break;
    if (k == sizeof k_wide / sizeof k_wide[0]) return;   /* unknown exe: leave alone */
    sig[0] = 0xD9; sig[1] = 0x1D; *(DWORD *)(sig + 2) = k_wide[k].cam;
    for (i = 0; i + 6 <= len; i++)
        if (lo[i] == 0xD9 && memcmp(lo + i, sig, 6) == 0) { if (found < 32) hits[found] = lo + i; found++; }
    if (found != k_wide[k].n) { n2_log("patch: widescreen skipped, %s has %lu camera stores (expected %lu)", k_wide[k].name, found, k_wide[k].n); return; }
    g_pw = (DWORD *)k_wide[k].w; g_ph = (DWORD *)k_wide[k].h; g_pcam = (DWORD *)k_wide[k].cam;
    for (i = 0; i < found; i++) {
        p = hits[i];
        if (!VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old)) continue;
        p[0] = 0xE8;
        *(DWORD *)(p + 1) = (DWORD)((BYTE *)focal_store - (p + 5));
        p[5] = 0x90;
        VirtualProtect(p, 6, old, &old);
    }
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
    n2_log("patch: widescreen Hor+ for %s, %lu camera stores", k_wide[k].name, found);
    patch_cull(lo, len);
}

/*
 * Polygon buffer: every frame the renderer collects at most 4000 polygons (scenery, cars,
 * effects together). Per polygon there is
 *   - a 300-byte record in a heap block (allocated twice with push 0x1251d8 = 4002*300),
 *   - a 12-byte sort key in a static array B (4002 entries),
 *   - an 8-byte bucket-sort link in a static array A (4002 entries, 16-bit signed indices),
 * and the counter is compared against 4000 (cmp r32/eax/[counter], 4000) before each add.
 * The patch moves A and B into own memory, enlarges the heap block and raises all limits.
 * Every pattern count must match the analysed executable, otherwise nothing is touched.
 */
static const struct {
    DWORD ts, counter, a, b; int n_cmp_r, n_cmp_eax, n_cmp_m, n_a0, n_a2, n_a4, n_b0, n_b8; const char *name;
} k_poly[] = {
    { 0x3b137c56, 0x5a54e8, 0x5a55c8, 0x5ad2f8, 5, 29, 4, 2, 2, 1, 26, 1, "n2_std (DE)" },
    { 0x3b137b62, 0x485708, 0x4857e8, 0x48d518, 5, 28, 5, 2, 2, 1, 26, 1, "n2_arc (DE)" },
    { 0x3b137c4b, 0x5a54a8, 0x5a5588, 0x5ad2b8, 5, 29, 4, 2, 2, 1, 26, 1, "n2_std (EN)" },
    { 0x3b1f8318, 0x4856e8, 0x4857c8, 0x48d4f8, 5, 28, 5, 2, 2, 1, 26, 1, "n2_arc (EN)" },
};
static int g_poly_patched = 0;
static volatile DWORD *g_pcounter;  /* polygon counter of this exe (diagnostics) */

static int collect(BYTE *lo, DWORD len, const BYTE *pat, DWORD n, int patoff, BYTE **out, int max)
{   /* finds pat; stores address of the dword at pat+patoff */
    DWORD i; int c = 0;
    for (i = 0; i + n <= len; i++)
        if (lo[i] == pat[0] && memcmp(lo + i, pat, n) == 0) { if (c < max) out[c] = lo + i + patoff; c++; }
    return c;
}

static void put32(BYTE *p, DWORD v)
{
    DWORD old;
    if (VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old)) { *(DWORD *)p = v; VirtualProtect(p, 4, old, &old); }
}

static void patch_polybuf(BYTE *lo, DWORD len, DWORD ts)
{
    BYTE pat[10], *cmps[64], *refs[6][32], *pushes[4], *vcmps[8];
    int k, i, r, nc = 0, cnt[6], np, n, nn, nv;
    DWORD vlim;
    DWORD offs[6] = { 0, 2, 4, 0, 8, 0 }, newa, newb, base;
    BYTE *mema, *memb;
    for (k = 0; k < (int)(sizeof k_poly / sizeof k_poly[0]); k++) if (k_poly[k].ts == ts) break;
    if (k == (int)(sizeof k_poly / sizeof k_poly[0])) return;
    g_pcounter = (volatile DWORD *)k_poly[k].counter;
    n = GetPrivateProfileIntA("N2CDA", "PolygonBuffer", 16000, n2_ini_path());
    if (n <= 4000) { n2_log("patch: polygon buffer unchanged (PolygonBuffer=%d)", n); return; }
    if (n > 30000) n = 30000;       /* sort links are signed 16-bit */
    nn = n + 2;

    /* limits */
    for (r = 0xF8; r <= 0xFF; r++) {
        pat[0] = 0x81; pat[1] = (BYTE)r; *(DWORD *)(pat + 2) = 4000;
        nc += collect(lo, len, pat, 6, 2, cmps + nc, 64 - nc);
        if (nc > 60) goto mismatch;
    }
    i = nc;
    pat[0] = 0x3D; *(DWORD *)(pat + 1) = 4000;
    r = collect(lo, len, pat, 5, 1, cmps + i, 64 - i); nc += r;
    if (i != k_poly[k].n_cmp_r || r != k_poly[k].n_cmp_eax) goto mismatch;
    i = nc;
    pat[0] = 0x81; pat[1] = 0x3D; *(DWORD *)(pat + 2) = k_poly[k].counter; *(DWORD *)(pat + 6) = 4000;
    r = collect(lo, len, pat, 10, 6, cmps + i, 64 - i); nc += r;
    if (r != k_poly[k].n_cmp_m) goto mismatch;
    /* heap size */
    pat[0] = 0x68; *(DWORD *)(pat + 1) = 4002 * 300;
    np = collect(lo, len, pat, 5, 1, pushes, 4);
    if (np != 2) goto mismatch;
    /* transformed-vertex block: 0x46500 = 9000 TL vertices * 32 B, filled without any bounds
       check (counter += vertices per polygon) -> must grow with the polygon buffer */
    pat[0] = 0x68; *(DWORD *)(pat + 1) = 0x46500;
    if (collect(lo, len, pat, 5, 1, pushes + 2, 2) != 2) goto mismatch;
    /* ground/wall renderers (3 quality variants) skip the WHOLE track mesh when the visible
       vertex range exceeds 6000 (= 0x46500 / 48 B, vertex block capacity):
       81 FE|FF 70 17 00 00  cmp esi|edi,6000 / jg return. Raised with the vertex block; vertex
       indices into the block are ushort -> at most 65000. */
    nv = 0;
    for (r = 0xFE; r <= 0xFF; r++) {
        pat[0] = 0x81; pat[1] = (BYTE)r; *(DWORD *)(pat + 2) = 6000;
        nv += collect(lo, len, pat, 6, 2, vcmps + nv, 8 - nv);
    }
    if (nv != 3) goto mismatch;
    /* array references */
    for (i = 0; i < 5; i++) {
        base = i < 3 ? k_poly[k].a : k_poly[k].b;
        *(DWORD *)pat = base + offs[i];
        cnt[i] = collect(lo, len, pat, 4, 0, refs[i], 32);
    }
    if (cnt[0] != k_poly[k].n_a0 || cnt[1] != k_poly[k].n_a2 || cnt[2] != k_poly[k].n_a4 ||
        cnt[3] != k_poly[k].n_b0 || cnt[4] != k_poly[k].n_b8) goto mismatch;

    mema = (BYTE *)VirtualAlloc(NULL, nn * 8, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    memb = (BYTE *)VirtualAlloc(NULL, nn * 12, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mema || !memb) { n2_log("patch: polygon buffer alloc failed"); return; }
    newa = (DWORD)mema; newb = (DWORD)memb;
    for (i = 0; i < nc; i++) put32(cmps[i], (DWORD)n);
    for (i = 0; i < np; i++) put32(pushes[i], (DWORD)nn * 300);
    for (i = 2; i < 4; i++) put32(pushes[i], (DWORD)nn * 8 * 32);   /* 8 vertices per polygon (original ~2.25) */
    vlim = (DWORD)nn * 8 * 32 / 48;
    if (vlim > 65000) vlim = 65000;
    for (i = 0; i < nv; i++) put32(vcmps[i], vlim);
    for (i = 0; i < 5; i++) {
        DWORD nb = (i < 3 ? newa : newb) + offs[i];
        for (r = 0; r < cnt[i]; r++) put32(refs[i][r], nb);
    }
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
    g_poly_patched = n;   /* buffer size */
    n2_log("patch: polygon buffer 4000 -> %d for %s (%d limit checks, A=%p B=%p, vertex block 9000 -> %d, ground vertex limit 6000 -> %lu)", n, k_poly[k].name, nc, mema, memb, nn * 8, vlim);
    return;
mismatch:
    n2_log("patch: polygon buffer patterns do not match %s, skipped", k_poly[k].name);
}

/*
 * Diagnostics only (ini Diag=1): an early, disproven theory for the vanishing ground; never
 * clamped in practice. Kept for the DIAG log line.
 * Visible track range: the renderer picks segments [cur+back .. cur+fwd] (back<=-3, fwd>=3)
 * and wraps both ends once modulo the segment count of the track. With the raised scenery
 * budget the span can exceed a whole lap on short tracks; after wrapping, the range then no
 * longer contains the car and the ground around it disappears. Pattern (all DE exes):
 *     83 F9 FD 7E 05 B9 FD FF FF FF   cmp ecx,-3 / jle / mov ecx,-3
 *     A1 <segcount>                   mov eax,[segcount]      <- replaced by call clamp_span
 * clamp_span loads the segment count and limits fwd-back to count-2 (back shrinks first).
 */
static DWORD *g_segcount;
static volatile LONG g_dfwd, g_dback, g_dlen, g_dclamps, g_dcalls;

static __declspec(naked) void clamp_span(void)
{
    __asm {
        push esi
        push edi
        mov eax, g_segcount
        mov eax, [eax]
        mov g_dfwd, edx
        mov g_dback, ecx
        mov g_dlen, eax
        inc g_dcalls
        mov esi, edx
        sub esi, ecx
        sub esi, eax
        add esi, 2              ; excess = (fwd-back) - (count-2)
        jle done
        inc g_dclamps
        mov edi, -3
        sub edi, ecx            ; room on the back side
        cmp edi, esi
        jle take
        mov edi, esi
    take:
        add ecx, edi
        sub esi, edi
        sub edx, esi
    done:
        pop edi
        pop esi
        ret
    }
}

static void patch_span(BYTE *lo, DWORD len)
{
    static const BYTE sig[] = { 0x83,0xf9,0xfd, 0x7e,0x05, 0xb9,0xfd,0xff,0xff,0xff, 0xa1 };
    BYTE *hit[2], *p;
    DWORD old;
    int n = collect(lo, len, sig, sizeof sig, 10, hit, 2);
    if (n != 1) { if (n) n2_log("patch: track span pattern found %d times, skipped", n); return; }
    p = hit[0];
    g_segcount = *(DWORD **)(p + 1);
    if (VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) {
        p[0] = 0xE8;
        *(DWORD *)(p + 1) = (DWORD)((BYTE *)clamp_span - (p + 5));
        VirtualProtect(p, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        n2_log("patch: visible track span clamped to segment count (at %p, count var %p)", p, g_segcount);
    }
}

/*
 * Memory snapshots (ini Snapshot=1): copies the exe's .data section every 250 ms into a
 * 12 s ring. A dump (ring + 3 s after) is written to n2snap_<n>.bin when
 *   - the 1 s polygon peak drops below 60 % after having been above 4000 (auto), or
 *   - Scroll Lock / Pause is pressed (manual, e.g. when the ground disappears).
 * File: "N2SN", base, size, count, then per snapshot { tick, poly peak, data[size] }.
 */
static BYTE *g_dsec;
static DWORD g_dsize;
#define SNAP_RING 48
#define SNAP_POST 12

static void snap_dump(BYTE **ring, DWORD *tick, DWORD *pk, int head, int cnt, int idx)
{
    char path[MAX_PATH], *p;
    HANDLE f;
    DWORD w, hdr[4];
    int i;
    GetModuleFileNameA(NULL, path, MAX_PATH);
    p = strrchr(path, '\\');
    wsprintfA(p ? p + 1 : path, "n2snap_%d.bin", idx);
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { n2_log("SNAP: cannot write %s", path); return; }
    hdr[0] = 0x4e53324e; hdr[1] = (DWORD)g_dsec; hdr[2] = g_dsize; hdr[3] = (DWORD)cnt;
    WriteFile(f, hdr, sizeof hdr, &w, NULL);
    for (i = 0; i < cnt; i++) {
        int k = (head - cnt + i + SNAP_RING * 2) % SNAP_RING;
        WriteFile(f, &tick[k], 4, &w, NULL);
        WriteFile(f, &pk[k], 4, &w, NULL);
        WriteFile(f, ring[k], g_dsize, &w, NULL);
    }
    CloseHandle(f);
    n2_log("SNAP: wrote %d snapshots of %p+%lx to %s", cnt, g_dsec, g_dsize, path);
}

/* diagnostics thread: samples the per-frame polygon counter and the track span every 1 ms */
static DWORD WINAPI diag_thread(LPVOID unused)
{
    DWORD peak = 0, t0 = GetTickCount(), v, ts = t0, speak = 0, sec_peak = 0, sec_t = t0, prev_sec = 0;
    static BYTE *ring[SNAP_RING];
    static DWORD tick[SNAP_RING], pk[SNAP_RING];
    int snap = g_dsec && GetPrivateProfileIntA("N2CDA", "Snapshot", 0, n2_ini_path());
    int head = 0, filled = 0, post = -1, dumps = 0, seen4k = 0, i;
    (void)unused;
    if (snap) {
        for (i = 0; i < SNAP_RING; i++)
            if (!(ring[i] = (BYTE *)VirtualAlloc(NULL, g_dsize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) snap = 0;
        n2_log("SNAP: %s (.data %p size %lx, every 250 ms, ring %d)", snap ? "armed" : "alloc failed", g_dsec, g_dsize, SNAP_RING);
    }
    timeBeginPeriod(1);
    for (;;) {
        Sleep(1);
        v = g_pcounter ? *g_pcounter : 0;
        if (v >= 100000) v = 0;
        if (v > peak) peak = v;
        if (v > speak) speak = v;
        if (v > sec_peak) sec_peak = v;
        if (GetTickCount() - t0 >= 2000) {
            if (g_dcalls)
                n2_log("DIAG poly peak=%lu | span fwd=%ld back=%ld segs=%ld calls=%ld clamped=%ld",
                       peak, g_dfwd, g_dback, g_dlen, g_dcalls, g_dclamps);
            peak = 0; g_dcalls = 0; g_dclamps = 0; t0 = GetTickCount();
        }
        if (!snap) continue;
        if (GetTickCount() - sec_t >= 1000) {     /* auto trigger on a collapse of the polygon count */
            if (sec_peak > 4000) seen4k = 1;
            if (seen4k && post < 0 && dumps < 4 && prev_sec > 3000 && sec_peak * 10 < prev_sec * 6) {
                n2_log("SNAP: auto trigger (1 s peak %lu -> %lu)", prev_sec, sec_peak);
                post = SNAP_POST; seen4k = 0;
            }
            prev_sec = sec_peak; sec_peak = 0; sec_t = GetTickCount();
        }
        if (post < 0 && dumps < 4 && ((GetAsyncKeyState(VK_SCROLL) | GetAsyncKeyState(VK_PAUSE)) & 1)) {
            n2_log("SNAP: manual trigger");
            post = SNAP_POST;
        }
        if (GetTickCount() - ts >= 250) {
            memcpy(ring[head], g_dsec, g_dsize);
            tick[head] = GetTickCount(); pk[head] = speak;
            head = (head + 1) % SNAP_RING;
            if (filled < SNAP_RING) filled++;
            speak = 0; ts = GetTickCount();
            if (post > 0 && --post == 0) {
                snap_dump(ring, tick, pk, head, filled, ++dumps);
                post = -1;
            }
        }
    }
}

/*
 * Scenery budget: the track renderer draws segments ahead until the summed object cost
 * exceeds a budget = 1500 + 30*(SichtWeite-50), capped at 2500 (0x9c4) - so above ~83 %
 * view distance scenery still pops in late. Pattern (all DE exes, unique):
 *     81 FA C4 09 00 00     cmp edx,2500
 *     7E 08                 jle
 *     C7 44 24 xx C4 09 00 00  mov [esp+xx],2500
 * Both immediates are replaced by PolygonBudget from N2CDA.ini (default 9000).
 */
static void patch_budget(BYTE *lo, DWORD len)
{
    static const short sig[] = { 0x81,-1,0xc4,0x09,0,0, 0x7e,-1, 0xc7,0x44,0x24,-1, 0xc4,0x09,0,0 };
    DWORD i, j, n = 0, old;
    BYTE *hit = NULL;
    int v = GetPrivateProfileIntA("N2CDA", "PolygonBudget", 9000, n2_ini_path());
    if (v <= 2500) { n2_log("patch: scenery budget unchanged (PolygonBudget=%d)", v); return; }
    if (v > 50000) v = 50000;
    if (!g_poly_patched && v > 3000) v = 3000;                                   /* original 4000-polygon buffer */
    if (g_poly_patched && v > g_poly_patched - 1500) v = g_poly_patched - 1500;   /* leave room for cars */
    for (i = 0; i + sizeof sig / sizeof sig[0] <= len; i++) {
        for (j = 0; j < sizeof sig / sizeof sig[0]; j++)
            if (sig[j] >= 0 && lo[i + j] != (BYTE)sig[j]) break;
        if (j == sizeof sig / sizeof sig[0]) { hit = lo + i; n++; }
    }
    if (n != 1) { if (n) n2_log("patch: scenery budget pattern found %lu times, skipped", n); return; }
    if (VirtualProtect(hit, 16, PAGE_EXECUTE_READWRITE, &old)) {
        *(DWORD *)(hit + 2) = (DWORD)v;
        *(DWORD *)(hit + 12) = (DWORD)v;
        VirtualProtect(hit, 16, old, &old);
        FlushInstructionCache(GetCurrentProcess(), hit, 16);
        n2_log("patch: scenery budget cap 2500 -> %d (at %p)", v, hit);
    }
}

/*
 * Car draw distance: every car is drawn by one function called as
 *     68 00 00 7A 44   push 1000.0      (max distance, squared compare inside)
 *     ... E8 rel32     call draw_car    (within 15 bytes, same target at all 4 sites)
 * With the larger scenery budget the track reaches much further than 1000 units, so
 * opponents vanished long before the horizon. ini AutoSichtweite (default 2500).
 */
static void patch_cardist(BYTE *lo, DWORD len)
{
    static const BYTE pat[] = { 0x68, 0x00, 0x00, 0x7a, 0x44 };
    BYTE *hits[8], *target = NULL, *cand[64];
    DWORD i, j;
    int n = 0, k, v, nc = 0, cc[64], best = 0, pass;
    float f;
    v = GetPrivateProfileIntA("N2CDA", "AutoSichtweite", 2500, n2_ini_path());
    if (v <= 1000) { n2_log("patch: car draw distance unchanged (AutoSichtweite=%d)", v); return; }
    if (v > 20000) v = 20000;
    /* pass 0: count every plausible call target after each push 1000.0 (stray E8 bytes inside
       other instructions give random targets); pass 1: keep the sites calling the most common one */
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i + 20 <= len; i++) {
            if (memcmp(lo + i, pat, sizeof pat)) continue;
            for (j = 5; j < 20; j++) {
                BYTE *t;
                if (lo[i + j] != 0xE8) continue;
                t = lo + i + j + 5 + *(int *)(lo + i + j + 1);
                if (t < lo || t >= lo + len) continue;
                if (pass == 0) {
                    for (k = 0; k < nc && cand[k] != t; k++) ;
                    if (k == nc && nc < 64) { cand[nc] = t; cc[nc++] = 0; }
                    if (k < nc) cc[k]++;
                } else if (t == target) {
                    if (n < 8) hits[n] = lo + i;
                    n++;
                    break;
                }
            }
        }
        if (pass == 0) {
            for (k = 0; k < nc; k++) if (cc[k] > best) { best = cc[k]; target = cand[k]; }
            if (!target) break;
        }
    }
    if (n != 4) { n2_log("patch: car draw distance pattern found %d times, skipped", n); return; }
    f = (float)v;
    for (k = 0; k < n; k++) put32(hits[k] + 1, *(DWORD *)&f);
    /* rear-view mirror pass: same draw fn with `push 600.0` (1 site) -> keep the original
       ratio 600:1000. Above 900 the fn adds one extra detail object for cars closer than its
       LOD threshold (a few units) - negligible. */
    {
        static const BYTE pat6[] = { 0x68, 0x00, 0x00, 0x16, 0x44 };
        BYTE *m6 = NULL;
        int c6 = 0;
        float f6 = (float)v * 0.6f;
        for (i = 0; i + 20 <= len; i++) {
            if (memcmp(lo + i, pat6, sizeof pat6)) continue;
            for (j = 5; j < 20; j++)
                if (lo[i + j] == 0xE8 && lo + i + j + 5 + *(int *)(lo + i + j + 1) == target) {
                    m6 = lo + i; c6++;
                    break;
                }
        }
        if (c6 == 1) {
            put32(m6 + 1, *(DWORD *)&f6);
            n2_log("patch: mirror car distance 600 -> %.0f", f6);
        } else n2_log("patch: mirror car distance sites %d (expected 1), unchanged", c6);
    }
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
    n2_log("patch: car draw distance 1000 -> %d (4 call sites, draw fn %p)", v, target);
}

/*
 * HUD scaling: all 2D overlay geometry (HUD, status messages, minimap, name tags) comes from
 * 8 emitter functions that append screen-space TL quads/lines to the polygon list
 * (record 300 B: short nverts, ..., vertex i at +0x0c + i*0x24: float x, float y).
 * Every call site of an emitter is redirected to a thunk; after the OUTERMOST call returns,
 * the records it produced are scaled by HudScale around an anchor chosen from their bounding
 * box: left/centre/right third of the screen -> x anchor 0, W/2, W (same for y with H), so
 * corner-bound elements stay in their corner and a text line scales as one block.
 * Calls from the name-tag function scale around their own centre (stay on the car).
 */
static const struct {
    DWORD ts, recptr, counter, w, h, fn[8], tag_lo, tag_hi, mirror, mirror_init; int sites; const char *name;
} k_hud[] = {
    { 0x3b137c56, 0x5a4ca4, 0x5a54e8, 0x5fccb4, 0x5fcec4,
      { 0x4071a0, 0x407250, 0x4072b0, 0x4074e0, 0x4077a0, 0x407940, 0x407b90, 0x407c70 },
      0x4082e0, 0x4084e0, 0x5a5470, 0x406bf0, 93, "n2_std (DE)" },
    { 0x3b137b62, 0x484ec4, 0x485708, 0x4e1a94, 0x4e1ca4,
      { 0x40f2c0, 0x40f370, 0x40f3d0, 0x40f5e0, 0x40f8d0, 0x40fab0, 0x40fd00, 0x40fdf0 },
      0x4104d0, 0x410707, 0x485690, 0x40ece0, 93, "n2_arc (DE)" },
    /* English GOG build (BreakNeck): same code, data shifted by -0x40 (std) / -0x20 (arc) */
    { 0x3b137c4b, 0x5a4c64, 0x5a54a8, 0x5fcc74, 0x5fce84,
      { 0x4071a0, 0x407250, 0x4072b0, 0x4074e0, 0x4077a0, 0x407940, 0x407b90, 0x407c70 },
      0x4082e0, 0x4084e0, 0x5a5430, 0x406bf0, 93, "n2_std (EN)" },
    { 0x3b1f8318, 0x484ea4, 0x4856e8, 0x4e1a74, 0x4e1c84,
      { 0x40f2c0, 0x40f370, 0x40f3d0, 0x40f5e0, 0x40f8d0, 0x40fab0, 0x40fd00, 0x40fdf0 },
      0x4104d0, 0x410707, 0x485670, 0x40ece0, 93, "n2_arc (EN)" },
};
static DWORD g_hud_orig[8];
static BYTE **g_hud_rec;
static volatile int *g_hud_cnt;
static int *g_hud_w, *g_hud_h;
static DWORD g_hud_tlo, g_hud_thi;
static float g_hud_s;
static DWORD g_hud_ret[16];
static int g_hud_depth, g_hud_start, g_hud_self;

static void __cdecl hud_enter(DWORD ret)
{
    if (g_hud_depth < 16) g_hud_ret[g_hud_depth] = ret;
    if (g_hud_depth == 0) {
        g_hud_start = *g_hud_cnt;
        g_hud_self = ret >= g_hud_tlo && ret < g_hud_thi;
    }
    g_hud_depth++;
}

static void hud_scale(int a, int b)
{
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, ax, ay, cx, cy, W, H, s = g_hud_s;
    int i, v, nv;
    BYTE *base = *g_hud_rec, *r;
    if (a < 0 || b <= a || b > 100000 || !base) return;
    for (i = a; i < b; i++) {
        r = base + i * 300; nv = *(short *)r;
        if (nv < 1 || nv > 8) continue;
        for (v = 0; v < nv; v++) {
            float x = *(float *)(r + 0x0c + v * 0x24), y = *(float *)(r + 0x10 + v * 0x24);
            if (x < x0) x0 = x; if (x > x1) x1 = x;
            if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
    }
    if (x1 < x0) return;
    W = (float)*g_hud_w; H = (float)*g_hud_h;
    if (s <= 0.0f) { s = H / 600.0f; if (s < 1.0f) s = 1.0f; }   /* auto: render height known only now */
    if (s == 1.0f) return;
    cx =(x0 + x1) * 0.5f; cy = (y0 + y1) * 0.5f;
    if (g_hud_self) { ax = cx; ay = cy; }
    else {
        ax = cx < W * 0.35f ? 0.0f : cx > W * 0.65f ? W : W * 0.5f;
        ay = cy < H * 0.35f ? 0.0f : cy > H * 0.65f ? H : H * 0.5f;
    }
    for (i = a; i < b; i++) {
        r = base + i * 300; nv = *(short *)r;
        if (nv < 1 || nv > 8) continue;
        for (v = 0; v < nv; v++) {
            float *px = (float *)(r + 0x0c + v * 0x24), *py = (float *)(r + 0x10 + v * 0x24);
            *px = ax + (*px - ax) * s;
            *py = ay + (*py - ay) * s;
        }
    }
}

static DWORD __cdecl hud_leave(void)
{
    DWORD r;
    g_hud_depth--;
    r = g_hud_ret[g_hud_depth < 16 ? g_hud_depth : 15];
    if (g_hud_depth == 0) hud_scale(g_hud_start, *g_hud_cnt);
    return r;
}

/* thunk: replace our return address by the emitter's, keep ecx (one emitter is thiscall) */
#define HUD_THUNK(i) static __declspec(naked) void hud_thunk##i(void) { __asm { \
    __asm pop eax \
    __asm push ecx \
    __asm push eax \
    __asm call hud_enter \
    __asm add esp, 4 \
    __asm pop ecx \
    __asm call dword ptr [g_hud_orig + i * 4] \
    __asm call hud_leave \
    __asm jmp eax } }
HUD_THUNK(0) HUD_THUNK(1) HUD_THUNK(2) HUD_THUNK(3) HUD_THUNK(4) HUD_THUNK(5) HUD_THUNK(6) HUD_THUNK(7)
static void (*const k_hud_thunk[8])(void) = { hud_thunk0, hud_thunk1, hud_thunk2, hud_thunk3,
                                              hud_thunk4, hud_thunk5, hud_thunk6, hud_thunk7 };

/*
 * Rear-view mirror: a second 3D pass with its own camera block (arc 0x485690, std 0x5a5470,
 * same layout as the main camera) set up with fixed pixels by the race-view init
 * (arc 0x40ece0, std 0x406bf0): +0 focal 51, +0x38/+0x3c size-1 (152x57), +0x40/+0x44 centre
 * (76.5, 29), +0x48 left = (W-153)/2, +0x4c top 9. Its frame is HUD (scaled around top
 * centre), so after the init the mirror is scaled by the same factor around (W/2, 0).
 */
static float *g_mirror;
static DWORD g_mirror_init;
/* the mirror FRAME (4 HUD quads at left-7 / left+153 / top-9 / top+58) reads left/top with
   `fld [m+0x48]` / `fld [m+0x4c]` and is then scaled by the HUD code itself -> those two
   loads are redirected to the unscaled values kept here */
static float g_mirror_frame[2];

static void __cdecl mirror_scale(void)
{
    float s = g_hud_s, W = (float)*g_hud_w, H = (float)*g_hud_h, *m = g_mirror;
    if (!m) return;
    g_mirror_frame[0] = m[0x48 / 4];
    g_mirror_frame[1] = m[0x4c / 4];
    if (s <= 0.0f) { s = H / 600.0f; if (s < 1.0f) s = 1.0f; }
    if (s == 1.0f) return;
    m[0] *= s;                                  /* focal length: same field of view, bigger image */
    m[0x38 / 4] = (m[0x38 / 4] + 1.0f) * s - 1.0f;
    m[0x3c / 4] = (m[0x3c / 4] + 1.0f) * s - 1.0f;
    m[0x40 / 4] *= s;
    m[0x44 / 4] *= s;
    m[0x48 / 4] = W * 0.5f + (m[0x48 / 4] - W * 0.5f) * s;
    m[0x4c / 4] *= s;
    n2_log("mirror: scaled x%.2f -> %.0fx%.0f at %.0f,%.0f", s, m[0x38 / 4] + 1, m[0x3c / 4] + 1, m[0x48 / 4], m[0x4c / 4]);
}

static __declspec(naked) void mirror_thunk(void)
{
    __asm {
        call dword ptr [g_mirror_init]
        call mirror_scale
        ret
    }
}

static void patch_hud(BYTE *lo, DWORD len, DWORD ts)
{
    int k, f, n = 0, pct;
    DWORD i, t;
    static BYTE *sites[128];
    static int which[128];
    for (k = 0; k < (int)(sizeof k_hud / sizeof k_hud[0]); k++) if (k_hud[k].ts == ts) break;
    if (k == (int)(sizeof k_hud / sizeof k_hud[0])) return;
    g_hud_w = (int *)k_hud[k].w; g_hud_h = (int *)k_hud[k].h;
    pct = GetPrivateProfileIntA("N2CDA", "HudScale", 0, n2_ini_path());   /* 0 = auto (height/600) */
    if (pct == 100 || pct < 0) { n2_log("patch: HUD scaling off (HudScale=%d)", pct); return; }
    if (pct > 600) pct = 600;
    g_hud_s = pct ? pct / 100.0f : 0.0f;
    for (i = 0; i + 5 <= len; i++) {
        if (lo[i] != 0xE8) continue;
        t = (DWORD)(lo + i + 5) + *(int *)(lo + i + 1);
        for (f = 0; f < 8; f++) if (t == k_hud[k].fn[f]) break;
        if (f == 8) continue;
        if (n < 128) { sites[n] = lo + i; which[n] = f; }
        n++;
    }
    if (n != k_hud[k].sites) { n2_log("patch: HUD call sites %d (expected %d) for %s, skipped", n, k_hud[k].sites, k_hud[k].name); return; }
    for (f = 0; f < 8; f++) g_hud_orig[f] = k_hud[k].fn[f];
    g_hud_rec = (BYTE **)k_hud[k].recptr; g_hud_cnt = (volatile int *)k_hud[k].counter;
    g_hud_tlo = k_hud[k].tag_lo; g_hud_thi = k_hud[k].tag_hi;
    {   /* mirror: redirect the 2 calls of the race-view init (void, no args) */
        BYTE *ms[4];
        int nm = 0, j;
        for (i = 0; i + 5 <= len; i++)
            if (lo[i] == 0xE8 && (DWORD)(lo + i + 5) + *(int *)(lo + i + 1) == k_hud[k].mirror_init) {
                if (nm < 4) ms[nm] = lo + i;
                nm++;
            }
        BYTE *fl[2][2];
        int nf[2] = { 0, 0 };
        for (j = 0; j < 2; j++) {    /* fld dword ptr [m+0x48] / [m+0x4c] (frame position) */
            BYTE pat2[6];
            int c;
            pat2[0] = 0xD9; pat2[1] = 0x05; *(DWORD *)(pat2 + 2) = k_hud[k].mirror + 0x48 + 4 * j;
            c = collect(lo, len, pat2, 6, 2, fl[j], 2);
            nf[j] = c;
        }
        if (nm == 2 && nf[0] == 1 && nf[1] == 1) {
            g_mirror = (float *)k_hud[k].mirror; g_mirror_init = k_hud[k].mirror_init;
            g_mirror_frame[0] = g_mirror[0x48 / 4]; g_mirror_frame[1] = g_mirror[0x4c / 4];
            for (j = 0; j < nm; j++) put32(ms[j] + 1, (DWORD)mirror_thunk - (DWORD)(ms[j] + 5));
            put32(fl[0][0], (DWORD)&g_mirror_frame[0]);
            put32(fl[1][0], (DWORD)&g_mirror_frame[1]);
            n2_log("patch: mirror scaling with HUD (2 init calls, frame reads unscaled position)");
        } else n2_log("patch: mirror init calls %d / frame loads %d,%d (expected 2/1,1), mirror not scaled", nm, nf[0], nf[1]);
    }
    for (k = 0; k < n; k++)
        put32(sites[k] + 1, (DWORD)k_hud_thunk[which[k]] - (DWORD)(sites[k] + 5));
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
    n2_log("patch: HUD scaling %s (%d call sites)", pct ? "fixed" : "auto = height/600", n);
}


void n2_apply_patches(void)
{
    static const BYTE sig[] = { 0x8d,0x04,0xbf, 0xb9,0x64,0x00,0x00,0x00, 0x8d,0x04,0x80, 0x66,0x83,0x04,0x45 };
    BYTE *base = (BYTE *)GetModuleHandleA(NULL), *p, *p2;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    DWORD old, len;
    int v, diag = GetPrivateProfileIntA("N2CDA", "Diag", 0, n2_ini_path());

    if (s->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
        patch_widescreen(base, nt, s);
        patch_polybuf(base + s->VirtualAddress, s->Misc.VirtualSize, nt->FileHeader.TimeDateStamp);
        patch_budget(base + s->VirtualAddress, s->Misc.VirtualSize);
        if (diag) patch_span(base + s->VirtualAddress, s->Misc.VirtualSize);
        patch_cardist(base + s->VirtualAddress, s->Misc.VirtualSize);
        patch_hud(base + s->VirtualAddress, s->Misc.VirtualSize, nt->FileHeader.TimeDateStamp);
        if (g_poly_patched) {   /* writable data section for snapshots */
            IMAGE_SECTION_HEADER *d = s;
            WORD k;
            for (k = 0; k < nt->FileHeader.NumberOfSections; k++, d++)
                if ((d->Characteristics & IMAGE_SCN_MEM_WRITE) && d->Misc.VirtualSize > 0x10000) {
                    g_dsec = base + d->VirtualAddress; g_dsize = d->Misc.VirtualSize; break;
                }
        }
        if (diag && g_segcount) {
            HANDLE h = CreateThread(NULL, 0, diag_thread, NULL, 0, NULL);
            if (h) CloseHandle(h);
        }
    }

    v = GetPrivateProfileIntA("N2CDA", "SichtweiteMax", 300, n2_ini_path());
    if (v <= 100) { n2_log("patch: view distance slider unchanged (SichtweiteMax=%d)", v); return; }
    if (v > 1000) v = 1000;
    g_view_max = (DWORD)v;

    if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE)) return;
    len = s->Misc.VirtualSize;
    p = find(base + s->VirtualAddress, len, sig, sizeof sig);
    if (!p) return;  /* not a game exe (launcher/setup) */
    p2 = find(p + 1, (DWORD)(base + s->VirtualAddress + len - (p + 1)), sig, sizeof sig);
    if (p2) { n2_log("patch: view distance slider pattern not unique, skipped"); return; }
    p += 3; /* mov ecx,100 */
    if (VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) {
        p[0] = 0xE8;
        *(DWORD *)(p + 1) = (DWORD)((BYTE *)view_clamp - (p + 5));
        VirtualProtect(p, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        n2_log("patch: view distance slider max %d (at %p)", v, p);
    }
}
