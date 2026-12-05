/* Crash diagnostics: logs first-chance exceptions (code, address, module+offset, registers, stack). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

void n2_log(const char *fmt, ...);

static void addr_to_mod(DWORD a, char *out, int n)
{
    MEMORY_BASIC_INFORMATION mbi;
    char path[MAX_PATH], *b;
    if (VirtualQuery((LPCVOID)(DWORD_PTR)a, &mbi, sizeof mbi) && mbi.AllocationBase &&
        GetModuleFileNameA((HMODULE)mbi.AllocationBase, path, MAX_PATH)) {
        b = strrchr(path, '\\');
        _snprintf(out, n, "%s+%lx", b ? b + 1 : path, (unsigned long)(a - (DWORD)(DWORD_PTR)mbi.AllocationBase));
    } else _snprintf(out, n, "?");
}


/* dgVoodoo 2.8.2 sometimes faults inside IDirectDrawSurface::Blt (menu sprite blits).
   If the fault happens inside DDRAW.dll and the call came from n2_std's "call [reg+0x14]" (Blt),
   abandon that one Blt: resume after the call with DDERR_GENERIC. The caller pops its own saved
   registers, so only esp/eip/eax must be right. */
static int is_ddraw_addr(DWORD a)
{
    char m[300];
    addr_to_mod(a, m, sizeof m);
    return _strnicmp(m, "ddraw.dll+", 10) == 0;
}

static int try_skip_blt(PEXCEPTION_POINTERS ep)
{
    static int skipped = 0;
    CONTEXT *c = ep->ContextRecord;
    HMODULE exe = GetModuleHandleA(NULL);
    DWORD lo = (DWORD)(DWORD_PTR)exe, hi = lo + 0x180000;
    int i;
    if (!is_ddraw_addr((DWORD)(DWORD_PTR)ep->ExceptionRecord->ExceptionAddress)) return 0;
    for (i = 0; i < 512; i++) {
        MEMORY_BASIC_INFORMATION mb;
        DWORD a = c->Esp + i * 4, v;
        const BYTE *r;
        if (!VirtualQuery((LPCVOID)(DWORD_PTR)a, &mb, sizeof mb) || mb.State != MEM_COMMIT || (mb.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
        v = *(DWORD *)(DWORD_PTR)a;
        if (v < lo + 0x1000 || v >= hi) continue;
        r = (const BYTE *)(DWORD_PTR)v;
        if (r[-3] == 0xFF && (r[-2] & 0xF8) == 0x50 && r[-1] == 0x14) {
            DWORD *q = (DWORD *)(DWORD_PTR)(a + 4);
            skipped++;
            if (skipped <= 20 || skipped % 100 == 0)
                n2_log("BLT FAULT #%d in ddraw at %p (read %08lx), skipped Blt from %08lx: dst=%08lx dRect=%08lx src=%08lx sRect=%08lx flags=%08lx",
                       skipped, ep->ExceptionRecord->ExceptionAddress, (unsigned long)ep->ExceptionRecord->ExceptionInformation[1],
                       (unsigned long)v, q[0], q[1], q[2], q[3], q[4]);
            c->Eip = v;
            c->Esp = a + 4 + 6 * 4;
            c->Eax = 0x80004005;
            return 1;
        }
        /* first image return address that is not a Blt call: don't touch */
        if (r[-5] == 0xE8 || r[-2] == 0xFF || r[-3] == 0xFF || r[-6] == 0xFF) {
            /* keep scanning: ddraw internal frames may hold stale exe pointers */
        }
    }
    return 0;
}


/* OutputDebugString arrives as a first-chance exception: copy it into our log (dgVoodoo debug builds). */
static void log_dbgstr(PEXCEPTION_POINTERS ep)
{
    static char last[512];
    static int lines = 0, repeats = 0;
    char buf[512];
    ULONG_PTR *inf = ep->ExceptionRecord->ExceptionInformation;
    size_t n;
    if (ep->ExceptionRecord->NumberParameters < 2 || !inf[1] || lines > 30000) return;
    if (ep->ExceptionRecord->ExceptionCode == 0x4001000A) {
        n = WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)inf[1], -1, buf, sizeof buf - 1, NULL, NULL);
        if (!n) return;
        buf[sizeof buf - 1] = 0;
    } else {
        lstrcpynA(buf, (LPCSTR)inf[1], sizeof buf);
    }
    n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    if (!n) return;
    if (!strcmp(buf, last)) { repeats++; return; }
    if (repeats) n2_log("DBG   (previous line repeated %d more times)", repeats);
    repeats = 0;
    lstrcpynA(last, buf, sizeof last);
    lines++;
    n2_log("DBG %s", buf);
}

/* N.I.C.E. 2 copies the menu screen into a buffer before a race (screen fade). It never checks
   IDirectDrawSurface::Lock; if the lock fails the source pointer is NULL and the copy loop
   faults. Recognise that loop by its bytes and continue after it (the buffer stays as it is). */
static int try_skip_snapshot(PEXCEPTION_POINTERS ep)
{
    static const BYTE sig[] = { 0x66,0x8b,0x18, 0x83,0xc0,0x02, 0x66,0x89,0x19, 0x83,0xc1,0x02, 0x4a, 0x75,0xf1,
                                0x4e, 0x8d,0x04,0x78, 0x75,0xe6 };
    static int n = 0;
    CONTEXT *c = ep->ContextRecord;
    HMODULE exe = GetModuleHandleA(NULL);
    DWORD lo = (DWORD)(DWORD_PTR)exe;
    if (ep->ExceptionRecord->ExceptionInformation[1] >= 0x10000) return 0;
    if (c->Eip < lo + 0x1000 || c->Eip >= lo + 0x180000) return 0;
    if (memcmp((const void *)(DWORD_PTR)c->Eip, sig, sizeof sig) != 0) return 0;
    if (++n <= 20) n2_log("SNAPSHOT SKIP #%d at %08lx: surface Lock had failed (src=%08lx)", n, (unsigned long)c->Eip, c->Eax);
    c->Eip += sizeof sig;
    return 1;
}

static LONG CALLBACK veh(PEXCEPTION_POINTERS ep)
{
    static int count = 0;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    CONTEXT *c = ep->ContextRecord;
    char m[300];
    int i;
    if (code == DBG_PRINTEXCEPTION_C || code == 0x4001000A) { log_dbgstr(ep); return EXCEPTION_CONTINUE_SEARCH; }
    if (code == 0x406D1388 || code == DBG_PRINTEXCEPTION_C || code == 0x4001000A || code == 0xE06D7363 && count > 20) return EXCEPTION_CONTINUE_SEARCH;
    if (code == EXCEPTION_ACCESS_VIOLATION && try_skip_snapshot(ep)) return EXCEPTION_CONTINUE_EXECUTION;
    if (code == EXCEPTION_ACCESS_VIOLATION && try_skip_blt(ep)) return EXCEPTION_CONTINUE_EXECUTION;
    if (++count > 40) return EXCEPTION_CONTINUE_SEARCH;
    if (code == 0xE06D7363) { n2_log("C++ exception (count %d)", count); return EXCEPTION_CONTINUE_SEARCH; }
    addr_to_mod((DWORD)(DWORD_PTR)ep->ExceptionRecord->ExceptionAddress, m, sizeof m);
    n2_log("EXCEPTION %08lx at %p (%s) flags=%lx", (unsigned long)code, ep->ExceptionRecord->ExceptionAddress, m,
           (unsigned long)ep->ExceptionRecord->ExceptionFlags);
    if (code == EXCEPTION_ACCESS_VIOLATION)
        n2_log("  access %s %08lx", ep->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
               (unsigned long)ep->ExceptionRecord->ExceptionInformation[1]);
    n2_log("  eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx ebp=%08lx esp=%08lx",
           c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp);
    for (i = 0; i < 96; i++) {
        MEMORY_BASIC_INFORMATION mb;
        DWORD a = c->Esp + i * 4, v;
        if (!VirtualQuery((LPCVOID)(DWORD_PTR)a, &mb, sizeof mb) || mb.State != MEM_COMMIT || (mb.Protect & (PAGE_NOACCESS | PAGE_GUARD))) break;
        v = *(DWORD *)(DWORD_PTR)a;
        if (v < 0x10000 || !VirtualQuery((LPCVOID)(DWORD_PTR)v, &mb, sizeof mb) || mb.Type != MEM_IMAGE || !(mb.Protect & 0xF0)) continue;
        addr_to_mod(v, m, sizeof m);
        n2_log("  [esp+%02x] %08lx %s", i * 4, (unsigned long)v, m);
        if (v >= 0x400000 && v < 0x580000 && i + 7 < 96) {
            DWORD *q = (DWORD *)(DWORD_PTR)(a + 4);
            n2_log("      args %08lx %08lx %08lx %08lx %08lx %08lx", q[0], q[1], q[2], q[3], q[4], q[5]);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void n2_diag_init(void)
{
    AddVectoredExceptionHandler(1, veh);
}
