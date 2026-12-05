/*
 * Own WAV player for N2CDA: streams 16-bit PCM WAV files through waveOut in a worker thread.
 * Replaces MCI "mpegvideo" (DirectShow) for .wav tracks: inside the game that path reported
 * success but stayed silent. Every buffer handed to waveOut is counted, so the log shows
 * whether audio data really reaches Windows.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <string.h>

void n2_log(const char *fmt, ...);

#define NBUF 4
#define BUF_MS 250

static struct {
    HANDLE thread, stop_ev, file;
    HWAVEOUT wo;
    WAVEFORMATEX wfx;
    DWORD data_pos, data_end;   /* file offsets of the play range */
    int volume;                 /* 0..1000 */
    volatile LONG queued, done, underruns;
    volatile LONG running;
    MMRESULT err;
} W;

static int read_exact(HANDLE f, void *p, DWORD n)
{
    DWORD got = 0;
    return ReadFile(f, p, n, &got, NULL) && got == n;
}

/* parse RIFF/WAVE; returns 0 and fills fmt + data range, or -1 */
static int parse_wav(HANDLE f, WAVEFORMATEX *wfx, DWORD *data_off, DWORD *data_len)
{
    char id[4];
    DWORD sz, riff_type;
    int have_fmt = 0;
    if (!read_exact(f, id, 4) || memcmp(id, "RIFF", 4) || !read_exact(f, &sz, 4) ||
        !read_exact(f, &riff_type, 4) || memcmp(&riff_type, "WAVE", 4)) return -1;
    for (;;) {
        DWORD pos;
        if (!read_exact(f, id, 4) || !read_exact(f, &sz, 4)) return -1;
        pos = SetFilePointer(f, 0, NULL, FILE_CURRENT);
        if (!memcmp(id, "fmt ", 4)) {
            BYTE buf[64] = { 0 };
            WORD tag;
            if (!read_exact(f, buf, sz < sizeof buf ? sz : sizeof buf)) return -1;
            tag = *(WORD *)buf;
            if (tag == 0xFFFE) tag = *(WORD *)(buf + 24);   /* WAVE_FORMAT_EXTENSIBLE: subformat GUID starts with the tag */
            if (tag != WAVE_FORMAT_PCM) return -1;
            memset(wfx, 0, sizeof *wfx);
            wfx->wFormatTag = WAVE_FORMAT_PCM;
            wfx->nChannels = *(WORD *)(buf + 2);
            wfx->nSamplesPerSec = *(DWORD *)(buf + 4);
            wfx->wBitsPerSample = *(WORD *)(buf + 14);
            if (wfx->wBitsPerSample != 16 || wfx->nChannels < 1 || wfx->nChannels > 2) return -1;
            wfx->nBlockAlign = (WORD)(wfx->nChannels * 2);
            wfx->nAvgBytesPerSec = wfx->nSamplesPerSec * wfx->nBlockAlign;
            have_fmt = 1;
        } else if (!memcmp(id, "data", 4)) {
            if (!have_fmt) return -1;
            *data_off = pos;
            *data_len = sz;
            return 0;
        }
        SetFilePointer(f, pos + sz + (sz & 1), NULL, FILE_BEGIN);
    }
}

static DWORD WINAPI worker(LPVOID unused)
{
    WAVEHDR hdr[NBUF];
    BYTE *mem;
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD bufsize = W.wfx.nAvgBytesPerSec * BUF_MS / 1000 / W.wfx.nBlockAlign * W.wfx.nBlockAlign;
    DWORD pos = W.data_pos;
    int i, eof = 0;
    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    W.err = waveOutOpen(&W.wo, WAVE_MAPPER, &W.wfx, (DWORD_PTR)ev, 0, CALLBACK_EVENT);
    if (W.err != MMSYSERR_NOERROR) {
        n2_log("WAVE: waveOutOpen failed (%u)", W.err);
        CloseHandle(ev);
        W.running = 0;
        return 0;
    }
    mem = (BYTE *)VirtualAlloc(NULL, bufsize * NBUF, MEM_COMMIT, PAGE_READWRITE);
    memset(hdr, 0, sizeof hdr);
    for (i = 0; i < NBUF; i++) {
        hdr[i].lpData = (LPSTR)(mem + i * bufsize);
        hdr[i].dwBufferLength = bufsize;
        waveOutPrepareHeader(W.wo, &hdr[i], sizeof hdr[i]);
        hdr[i].dwFlags |= WHDR_DONE;   /* mark as free */
    }
    while (WaitForSingleObject(W.stop_ev, 0) == WAIT_TIMEOUT) {
        int busy = 0;
        for (i = 0; i < NBUF; i++) {
            if (!(hdr[i].dwFlags & WHDR_DONE)) { busy++; continue; }
            if (hdr[i].dwUser) { InterlockedIncrement(&W.done); hdr[i].dwUser = 0; }
            if (eof) continue;
            {
                DWORD want = bufsize, got = 0, n;
                if (pos + want > W.data_end) want = W.data_end - pos;
                if (want == 0) { eof = 1; continue; }
                if (!ReadFile(W.file, hdr[i].lpData, want, &got, NULL) || got == 0) { eof = 1; continue; }
                pos += got;
                if (W.volume < 1000) {
                    short *s = (short *)hdr[i].lpData;
                    for (n = 0; n < got / 2; n++) s[n] = (short)((int)s[n] * W.volume / 1000);
                }
                hdr[i].dwBufferLength = got;
                hdr[i].dwFlags &= ~WHDR_DONE;
                hdr[i].dwUser = 1;
                if (waveOutWrite(W.wo, &hdr[i], sizeof hdr[i]) != MMSYSERR_NOERROR) { eof = 1; hdr[i].dwFlags |= WHDR_DONE; hdr[i].dwUser = 0; continue; }
                InterlockedIncrement(&W.queued);
                busy++;
            }
        }
        if (eof && busy == 0) break;   /* track finished */
        {
            HANDLE hs[2] = { ev, W.stop_ev };
            WaitForMultipleObjects(2, hs, FALSE, 200);
        }
    }
    waveOutReset(W.wo);
    for (i = 0; i < NBUF; i++) waveOutUnprepareHeader(W.wo, &hdr[i], sizeof hdr[i]);
    waveOutClose(W.wo);
    W.wo = NULL;
    VirtualFree(mem, 0, MEM_RELEASE);
    CloseHandle(ev);
    n2_log("WAVE: worker ended (%s), buffers queued=%ld played=%ld", eof ? "end of range" : "stopped", W.queued, W.done);
    W.running = 0;
    return 0;
}

void n2_wave_stop(void)
{
    if (W.thread) {
        SetEvent(W.stop_ev);
        if (W.wo) waveOutRestart(W.wo);   /* in case it was paused */
        WaitForSingleObject(W.thread, 3000);
        CloseHandle(W.thread);
        W.thread = NULL;
    }
    if (W.stop_ev) { CloseHandle(W.stop_ev); W.stop_ev = NULL; }
    if (W.file && W.file != INVALID_HANDLE_VALUE) { CloseHandle(W.file); W.file = NULL; }
}

/* returns 0 if playback started, -1 if the file is not a supported WAV (caller falls back to MCI) */
int n2_wave_play(const char *path, DWORD off_ms, DWORD end_ms, int volume)
{
    DWORD doff, dlen, a, b;
    n2_wave_stop();
    W.file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (W.file == INVALID_HANDLE_VALUE) { W.file = NULL; return -1; }
    if (parse_wav(W.file, &W.wfx, &doff, &dlen)) { CloseHandle(W.file); W.file = NULL; return -1; }
    a = (DWORD)((unsigned __int64)off_ms * W.wfx.nAvgBytesPerSec / 1000) / W.wfx.nBlockAlign * W.wfx.nBlockAlign;
    b = (DWORD)((unsigned __int64)end_ms * W.wfx.nAvgBytesPerSec / 1000) / W.wfx.nBlockAlign * W.wfx.nBlockAlign;
    if (b > dlen || b == 0) b = dlen;
    if (a > b) a = b;
    W.data_pos = doff + a;
    W.data_end = doff + b;
    SetFilePointer(W.file, W.data_pos, NULL, FILE_BEGIN);
    W.volume = volume < 0 ? 0 : volume > 1000 ? 1000 : volume;
    W.queued = W.done = 0;
    W.err = 0;
    W.stop_ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    W.running = 1;
    W.thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    n2_log("WAVE: play %s (%lu Hz, %u ch) bytes %lu..%lu, volume %d", path, (unsigned long)W.wfx.nSamplesPerSec,
           W.wfx.nChannels, (unsigned long)a, (unsigned long)b, W.volume);
    return W.thread ? 0 : -1;
}

void n2_wave_pause(int on)
{
    if (W.wo) { if (on) waveOutPause(W.wo); else waveOutRestart(W.wo); }
}

void n2_wave_stats(char *buf, int n)
{
    _snprintf(buf, n, "wave running=%ld queued=%ld played=%ld err=%u", W.running, W.queued, W.done, W.err);
    buf[n - 1] = 0;
}
