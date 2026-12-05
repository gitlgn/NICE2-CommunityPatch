// Audio diagnostics for N2CDA: logs what Windows sees of this process' audio while music plays.
// Per probe: MCI mode/position of the music alias, default endpoint volume/mute, and for every
// audio session of this process its state, volume, mute and current peak level.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <stdio.h>

extern "C" void n2_log(const char *fmt, ...);
extern "C" void n2_wave_stats(char *buf, int n);

static volatile LONG g_gen = 0;   // bumped on every PLAY; monitor stops when it changes

static void probe(const char *tag)
{
    char ws[128] = "";
    n2_wave_stats(ws, sizeof ws);

    IMMDeviceEnumerator *en = NULL;
    IMMDevice *dev = NULL;
    IAudioEndpointVolume *ev = NULL;
    IAudioSessionManager2 *sm = NULL;
    IAudioSessionEnumerator *se = NULL;
    float mvol = -1;
    BOOL mmute = FALSE;
    char line[600];
    int n = 0, cnt = 0, i;
    DWORD me = GetCurrentProcessId();

    n = _snprintf(line, sizeof line, "AUDIO %s: %s", tag, ws);
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev))) {
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, NULL, (void **)&ev))) {
            ev->GetMasterVolumeLevelScalar(&mvol);
            ev->GetMute(&mmute);
        }
        n += _snprintf(line + n, sizeof line - n, " | endpoint vol=%.2f mute=%d", mvol, mmute);
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, NULL, (void **)&sm)) &&
            SUCCEEDED(sm->GetSessionEnumerator(&se)) && SUCCEEDED(se->GetCount(&cnt))) {
            for (i = 0; i < cnt; i++) {
                IAudioSessionControl *c = NULL;
                IAudioSessionControl2 *c2 = NULL;
                ISimpleAudioVolume *sv = NULL;
                IAudioMeterInformation *mi = NULL;
                DWORD pid = 0;
                AudioSessionState st = AudioSessionStateInactive;
                float vol = -1, peak = -1;
                BOOL mute = FALSE;
                if (FAILED(se->GetSession(i, &c))) continue;
                if (SUCCEEDED(c->QueryInterface(__uuidof(IAudioSessionControl2), (void **)&c2)) &&
                    SUCCEEDED(c2->GetProcessId(&pid)) && pid == me) {
                    c->GetState(&st);
                    if (SUCCEEDED(c->QueryInterface(__uuidof(ISimpleAudioVolume), (void **)&sv))) { sv->GetMasterVolume(&vol); sv->GetMute(&mute); sv->Release(); }
                    if (SUCCEEDED(c->QueryInterface(__uuidof(IAudioMeterInformation), (void **)&mi))) { mi->GetPeakValue(&peak); mi->Release(); }
                    n += _snprintf(line + n, sizeof line - n, " | session state=%d vol=%.2f mute=%d peak=%.3f", (int)st, vol, mute, peak);
                }
                if (c2) c2->Release();
                c->Release();
                if (n >= (int)sizeof line - 80) break;
            }
        }
    } else {
        n += _snprintf(line + n, sizeof line - n, " | no default render endpoint");
    }
    if (se) se->Release();
    if (sm) sm->Release();
    if (ev) ev->Release();
    if (dev) dev->Release();
    if (en) en->Release();
    line[sizeof line - 1] = 0;
    n2_log("%s", line);
}

static DWORD WINAPI monitor(LPVOID p)
{
    LONG gen = (LONG)(LONG_PTR)p;
    int i;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (i = 0; i < 12 && g_gen == gen; i++) {     // ~60 s after each PLAY
        Sleep(i == 0 ? 1500 : 5000);
        if (g_gen != gen) break;
        char tag[16];
        _snprintf(tag, sizeof tag, "+%ds", i == 0 ? 1 : 1 + 5 * i);
        probe(tag);
    }
    CoUninitialize();
    return 0;
}

extern "C" void n2_audio_on_play(void)
{
    LONG gen = InterlockedIncrement(&g_gen);
    HANDLE h = CreateThread(NULL, 0, monitor, (LPVOID)(LONG_PTR)gen, 0, NULL);
    if (h) CloseHandle(h);
}

extern "C" void n2_audio_on_stop(void)
{
    InterlockedIncrement(&g_gen);
}
