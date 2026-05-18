/*
 *  Exercise Rep Counter with Voice
 *  --------------------------------
 *  Counts 1 to 60 with spoken numbers using a male voice.
 *  Designed for timed exercise sets (1 count per second).
 *  Speech and display are perfectly synchronized via a
 *  dedicated worker thread that speaks synchronously.
 *
 *  Win32 API  +  Microsoft SAPI 5 (Text-to-Speech)
 */

#define _CRT_SECURE_NO_WARNINGS
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <initguid.h>   /* must be before sapi.h so GUIDs are defined */
#include <windows.h>
#include <sapi.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <mmsystem.h>
#include <objidl.h>
#include <math.h>
#include <stdio.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "winmm.lib")

/* ================================================================
   Constants
   ================================================================ */
enum { WIN_W = 430, WIN_H = 540, TICK_MS = 650 };

/* Custom window messages posted from the worker thread */
#define WM_COUNT_TICK   (WM_APP + 1)   /* wParam = count (1..60) */
#define WM_COUNT_DONE   (WM_APP + 2)   /* exercise finished      */
#define WM_COUNT_STOP   (WM_APP + 3)   /* thread acknowledged stop */

enum CtlId {
    ID_BTN_60     = 101,
    ID_BTN_30     = 102,
    ID_BTN_STOP   = 103,
    ID_BTN_PAUSE  = 108,
    ID_LBL_COUNT  = 104,
    ID_LBL_STATUS = 105,
    ID_LBL_TITLE  = 106,
    ID_LBL_INFO   = 107
};

/* colours (dark theme) */
#define COL_BG        RGB(20, 22, 30)
#define COL_COUNT     RGB(0, 230, 150)
#define COL_TITLE     RGB(200, 200, 220)
#define COL_STATUS    RGB(160, 165, 190)
#define COL_GO        RGB(0, 180, 100)
#define COL_GO_P      RGB(0, 140, 75)
#define COL_STP       RGB(220, 55, 55)
#define COL_STP_P     RGB(170, 40, 40)
#define COL_DIS       RGB(55, 58, 68)
#define COL_DIS_T     RGB(110, 112, 125)
#define COL_WHITE     RGB(255, 255, 255)
#define COL_PROG_BG   RGB(45, 48, 58)
#define COL_PROG_FG   RGB(0, 200, 120)
#define COL_PAUSE     RGB(220, 170, 30)
#define COL_PAUSE_P   RGB(180, 140, 20)

/* progress-bar rectangle (client coords) */
static const RECT PROG_RC = { 40, 205, 380, 219 };

/* ================================================================
   Globals
   ================================================================ */
static HWND   g_hWnd, g_btn60, g_btn30, g_btnStop, g_btnPause;
static HWND   g_lblCount, g_lblStatus, g_lblTitle, g_lblInfo;
static HFONT  g_fntCount, g_fntBtn, g_fntStat, g_fntTitle;
static HBRUSH g_brBg;

static int             g_count;
static volatile int    g_maxCount;  /* 30 or 60 — set before thread starts */
static bool            g_active;
static HANDLE          g_thread;
static volatile bool   g_stopReq;   /* UI thread sets; worker reads */
static HANDLE          g_pauseEvt;  /* manual-reset event: signaled=running, reset=paused */
static volatile bool   g_paused;

/* ================================================================
   Forward declarations
   ================================================================ */
static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
static DWORD WINAPI CountThread(LPVOID);
static void OnStart(int maxCount);
static void OnStop(void);
static void OnPauseResume(void);

/* ================================================================
   Boost system audio volume to maximum
   ================================================================ */
static void BoostVolume(void)
{
    /* Max out the waveform audio device volume (both channels) */
    waveOutSetVolume(NULL, 0xFFFFFFFF);

    /* Max out the system master volume */
    IMMDeviceEnumerator *pEnum = NULL;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL,
                    CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                    (void **)&pEnum);
    if (FAILED(hr) || !pEnum) return;

    IMMDevice *pDev = NULL;
    hr = pEnum->GetDefaultAudioEndpoint(eRender, eConsole, &pDev);
    if (SUCCEEDED(hr) && pDev) {
        IAudioEndpointVolume *pVol = NULL;
        hr = pDev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL,
                            NULL, (void **)&pVol);
        if (SUCCEEDED(hr) && pVol) {
            pVol->SetMute(FALSE, NULL);
            pVol->SetMasterVolumeLevelScalar(1.0f, NULL);
            pVol->Release();
        }
        pDev->Release();
    }
    pEnum->Release();
}

/* ================================================================
   Voice helper — select best available male voice on an ISpVoice*
   ================================================================ */
static bool TrySetVoice(ISpVoice *v, const wchar_t *catPath,
                         const wchar_t *filter)
{
    ISpObjectTokenCategory *pCat = NULL;
    HRESULT hr = CoCreateInstance(CLSID_SpObjectTokenCategory, NULL,
                    CLSCTX_ALL, IID_ISpObjectTokenCategory, (void **)&pCat);
    if (FAILED(hr) || !pCat) return false;

    bool ok = false;
    if (SUCCEEDED(pCat->SetId(catPath, FALSE))) {
        IEnumSpObjectTokens *pEnum = NULL;
        if (SUCCEEDED(pCat->EnumTokens(filter, NULL, &pEnum)) && pEnum) {
            ISpObjectToken *pTok = NULL;
            if (pEnum->Next(1, &pTok, NULL) == S_OK && pTok) {
                ok = SUCCEEDED(v->SetVoice(pTok));
                pTok->Release();
            }
            pEnum->Release();
        }
    }
    pCat->Release();
    return ok;
}

static void SetupVoice(ISpVoice *v)
{
    /*  Priority: OneCore male > OneCore any > Desktop male > Desktop any */
    static const wchar_t *ONECORE =
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices";

    if (!TrySetVoice(v, ONECORE, L"Gender=Male"))
    if (!TrySetVoice(v, ONECORE, NULL))
    if (!TrySetVoice(v, SPCAT_VOICES, L"Gender=Male"))
         TrySetVoice(v, SPCAT_VOICES, NULL);

    v->SetRate(2);       /* slightly fast but still natural cadence */
    v->SetVolume(100);   /* full volume */
}

/* ================================================================
   BROADCAST-GRADE AUDIO PROCESSING
   Same techniques used in TV ads, YouTube creators, and PA systems
   to achieve maximum perceived loudness:
     1. Pre-gain
     2. Fast dynamic range compressor (RMS-based, 10:1 ratio)
     3. Brick-wall limiter
     4. Peak normalization
     5. Direct waveOut playback at max device volume
   ================================================================ */

/* Play raw PCM via waveOut API — bypasses PlaySound overhead */
static void PlayPCM(const WAVEFORMATEX *wfx, const BYTE *data, DWORD dataLen)
{
    HWAVEOUT hWave = NULL;
    if (waveOutOpen(&hWave, WAVE_MAPPER, wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
        return;
    waveOutSetVolume(hWave, 0xFFFFFFFF);

    WAVEHDR hdr = {};
    hdr.lpData         = (LPSTR)data;
    hdr.dwBufferLength = dataLen;
    waveOutPrepareHeader(hWave, &hdr, sizeof(hdr));
    waveOutWrite(hWave, &hdr, sizeof(hdr));

    while (!(hdr.dwFlags & WHDR_DONE))
        Sleep(2);

    waveOutUnprepareHeader(hWave, &hdr, sizeof(hdr));
    waveOutClose(hWave);
}

/* Process float audio buffer in-place with broadcast loudness chain */
static void BroadcastProcess(float *buf, DWORD n, float sampleRate)
{
    if (n == 0) return;

    /* ── STAGE 1: Pre-gain 12 dB (4x) ── */
    for (DWORD i = 0; i < n; ++i)
        buf[i] *= 4.0f;

    /* ── STAGE 2: Aggressive RMS compressor ──
       Very low threshold, high ratio, ultra-fast attack.
       This is what makes broadcast audio "constantly loud". */
    float threshold = 0.10f;      /* -20 dBFS — catches almost everything */
    float ratio     = 20.0f;      /* near-infinite compression */
    float attackMs  = 0.5f;       /* 0.5 ms attack — instant */
    float releaseMs = 30.0f;      /* 30 ms release — fast recovery */
    float alphaA    = 1.0f - expf(-1.0f / (attackMs  * sampleRate / 1000.0f));
    float alphaR    = 1.0f - expf(-1.0f / (releaseMs * sampleRate / 1000.0f));
    float env       = 0.0f;       /* RMS envelope follower */

    for (DWORD i = 0; i < n; ++i) {
        float x  = buf[i];
        float ax = x < 0 ? -x : x;

        /* Smooth envelope follower */
        float alpha = (ax > env) ? alphaA : alphaR;
        env += alpha * (ax - env);

        /* Compute gain reduction */
        float gain = 1.0f;
        if (env > threshold) {
            /* dB domain:  output = threshold + (input - threshold) / ratio */
            float overDb = 20.0f * log10f(env / threshold);
            float reducDb = overDb * (1.0f - 1.0f / ratio);
            gain = powf(10.0f, -reducDb / 20.0f);
        }
        buf[i] = x * gain;
    }

    /* ── STAGE 3: Second compression pass (serial compression) ──
       Professional mastering uses 2+ compressor stages.
       This catches anything the first pass missed. */
    {
        float t2 = 0.20f, r2 = 15.0f;
        float aA2 = 1.0f - expf(-1.0f / (0.5f * sampleRate / 1000.0f));
        float aR2 = 1.0f - expf(-1.0f / (40.0f * sampleRate / 1000.0f));
        float e2 = 0.0f;
        for (DWORD i = 0; i < n; ++i) {
            float x = buf[i];
            float ax = x < 0 ? -x : x;
            float a = (ax > e2) ? aA2 : aR2;
            e2 += a * (ax - e2);
            float g = 1.0f;
            if (e2 > t2) {
                float od = 20.0f * log10f(e2 / t2);
                float rd = od * (1.0f - 1.0f / r2);
                g = powf(10.0f, -rd / 20.0f);
            }
            buf[i] = x * g;
        }
    }

    /* ── STAGE 4: Make-up gain — compensate for dual compression ──
       Boost by ~18 dB (8x) to fill the headroom freed by compression */
    for (DWORD i = 0; i < n; ++i)
        buf[i] *= 8.0f;

    /* ── STAGE 5: Brick-wall limiter at 0 dBFS ── */
    for (DWORD i = 0; i < n; ++i) {
        if (buf[i] >  1.0f) buf[i] =  1.0f;
        if (buf[i] < -1.0f) buf[i] = -1.0f;
    }

    /* ── STAGE 6: Peak normalize to 0 dBFS ── */
    float peak = 0.0001f;
    for (DWORD i = 0; i < n; ++i) {
        float a = buf[i] < 0 ? -buf[i] : buf[i];
        if (a > peak) peak = a;
    }
    float normGain = 1.0f / peak;
    for (DWORD i = 0; i < n; ++i)
        buf[i] *= normGain;
}

static void SayAmplified(ISpVoice *voice, const wchar_t *text)
{
    if (!voice) return;

    /* 1. Create a memory-backed IStream */
    IStream *pMem = NULL;
    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &pMem))) return;

    /* 2. Wrap it in an ISpStream with 16-bit 44.1 kHz mono PCM */
    WAVEFORMATEX wfx = {};
    wfx.wFormatTag     = WAVE_FORMAT_PCM;
    wfx.nChannels      = 1;
    wfx.nSamplesPerSec = 44100;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign    = 2;
    wfx.nAvgBytesPerSec= 88200;

    ISpStream *pSp = NULL;
    if (FAILED(CoCreateInstance(CLSID_SpStream, NULL, CLSCTX_ALL,
                    IID_ISpStream, (void **)&pSp))) {
        pMem->Release(); return;
    }
    pSp->SetBaseStream(pMem, SPDFID_WaveFormatEx, &wfx);

    /* 3. Redirect voice to memory stream and speak synchronously */
    voice->SetOutput(pSp, TRUE);
    voice->Speak(text, SPF_IS_XML, NULL);

    /* 4. Find out how much audio was written */
    LARGE_INTEGER zero = {};
    ULARGE_INTEGER pos = {};
    pMem->Seek(zero, STREAM_SEEK_CUR, &pos);
    DWORD dataSize = (DWORD)pos.QuadPart;

    if (dataSize > 0) {
        /* Read back the PCM data */
        BYTE *pcm = (BYTE *)HeapAlloc(GetProcessHeap(), 0, dataSize);
        if (pcm) {
            LARGE_INTEGER seekBack;
            seekBack.QuadPart = -(LONGLONG)dataSize;
            pMem->Seek(seekBack, STREAM_SEEK_CUR, NULL);
            ULONG bytesRead = 0;
            pMem->Read(pcm, dataSize, &bytesRead);

            short *samples = (short *)pcm;
            DWORD nSamples = bytesRead / 2;

            /* 5. BROADCAST LOUDNESS PROCESSING
               Convert to float → compress → limit → normalize → convert back.
               This makes the audio as loud as a TV commercial. */
            float *fbuf = (float *)HeapAlloc(GetProcessHeap(), 0, nSamples * sizeof(float));
            if (fbuf) {
                /* Convert 16-bit to float [-1, 1] */
                for (DWORD s = 0; s < nSamples; ++s)
                    fbuf[s] = samples[s] / 32768.0f;

                /* Apply broadcast processing chain */
                BroadcastProcess(fbuf, nSamples, 44100.0f);

                /* Convert back to 16-bit */
                for (DWORD s = 0; s < nSamples; ++s) {
                    float v = fbuf[s] * 32767.0f;
                    if (v >  32767.0f) v =  32767.0f;
                    if (v < -32768.0f) v = -32768.0f;
                    samples[s] = (short)v;
                }
                HeapFree(GetProcessHeap(), 0, fbuf);
            }

            /* 6. Play via waveOut — most direct path to audio hardware */
            PlayPCM(&wfx, pcm, bytesRead);
            HeapFree(GetProcessHeap(), 0, pcm);
        }
    }

    /* 7. Reset voice output to default audio device */
    voice->SetOutput(NULL, TRUE);
    pSp->Release();
    pMem->Release();
}

/* ================================================================
   Worker thread — owns its own COM + ISpVoice.
   Speaks SYNCHRONOUSLY so voice and display are perfectly aligned.
   Uses a precise clock so each count lands exactly 1 second apart,
   matching a wall clock's second hand (60 counts = 60 seconds).
   ================================================================ */
static DWORD WINAPI CountThread(LPVOID)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    ISpVoice *voice = NULL;
    CoCreateInstance(CLSID_SpVoice, NULL, CLSCTX_ALL,
                     IID_ISpVoice, (void **)&voice);
    if (voice)
        SetupVoice(voice);

    /* Use QueryPerformanceCounter for precise 1-second intervals */
    LARGE_INTEGER freq, startTime, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&startTime);

    int target = g_maxCount;

    for (int i = 1; i <= target; ++i) {
        if (g_stopReq) break;

        /* Wait until the exact moment this count should fire:
           count i should fire at exactly (i-1) seconds after start.
           If paused, wait on the pause event first and adjust the
           start time so the clock doesn't skip ahead. */
        LONGLONG targetTick = startTime.QuadPart +
                              (LONGLONG)(i - 1) * freq.QuadPart;
        for (;;) {
            if (g_stopReq) break;
            /* Block while paused */
            if (g_pauseEvt)
                WaitForSingleObject(g_pauseEvt, INFINITE);
            if (g_stopReq) break;
            QueryPerformanceCounter(&now);
            /* After a resume, shift start time forward by the paused duration */
            if (now.QuadPart > targetTick + freq.QuadPart) {
                LONGLONG drift = now.QuadPart - targetTick;
                startTime.QuadPart += drift;
                targetTick = startTime.QuadPart + (LONGLONG)(i - 1) * freq.QuadPart;
            }
            if (now.QuadPart >= targetTick) break;
            /* Calculate remaining ms and sleep most of it */
            LONGLONG remainUs = (targetTick - now.QuadPart) * 1000000 / freq.QuadPart;
            if (remainUs > 5000)
                Sleep((DWORD)(remainUs / 1000 - 2));
            else
                Sleep(0);  /* yield, spin for final microseconds */
        }

        if (g_stopReq) break;

        /* Display + speak at the same instant */
        PostMessage(g_hWnd, WM_COUNT_TICK, (WPARAM)i, 0);

        /* Speak the number SYNCHRONOUSLY with broadcast processing.
           SSML prosody adds natural pitch contour and emphasis
           so it sounds like a confident gym instructor, not a robot. */
        if (voice) {
            wchar_t xml[512];
            wsprintfW(xml,
                L"<prosody pitch=\"+10%%\" contour=\"(0%%,+15%%) (50%%,+5%%) (100%%,-5%%)\">" 
                L"<emphasis level=\"strong\">%d</emphasis></prosody>"
                L"<silence msec=\"1\"/>", i);
            SayAmplified(voice, xml);
        }

        if (g_stopReq) break;
    }

    if (!g_stopReq) {
        /* Speak completion message after the last number */
        if (voice)
            SayAmplified(voice,
                L"<prosody pitch=\"+5%%\" rate=\"90%\">"
                L"<emphasis level=\"strong\">Exercise complete!</emphasis>"
                L"</prosody>");
        PostMessage(g_hWnd, WM_COUNT_DONE, 0, 0);
    } else {
        /* User pressed Stop — silence anything in queue and notify UI */
        if (voice)
            voice->Speak(L"", SPF_PURGEBEFORESPEAK, NULL);
        PostMessage(g_hWnd, WM_COUNT_STOP, 0, 0);
    }

    if (voice) voice->Release();
    CoUninitialize();
    return 0;
}

/* ================================================================
   Persist window position and size across sessions.
   Stores a small binary file next to the exe.
   ================================================================ */
static const wchar_t *CFG_FILE = L"ExerciseCounter.pos";

static void GetConfigPath(wchar_t *out, DWORD len)
{
    GetModuleFileNameW(NULL, out, len);
    /* replace exe name with config file name */
    wchar_t *slash = wcsrchr(out, L'\\');
    if (slash) *(slash + 1) = 0; else out[0] = 0;
    wcscat(out, CFG_FILE);
}

static void SaveWindowRect(HWND hWnd)
{
    WINDOWPLACEMENT wp = { sizeof(wp) };
    if (!GetWindowPlacement(hWnd, &wp)) return;
    wchar_t path[MAX_PATH];
    GetConfigPath(path, MAX_PATH);
    HANDLE hf = CreateFileW(path, GENERIC_WRITE, 0, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD written;
        WriteFile(hf, &wp, sizeof(wp), &written, NULL);
        CloseHandle(hf);
    }
}

/* Returns TRUE if a saved rect was loaded, FALSE otherwise */
static BOOL LoadWindowRect(WINDOWPLACEMENT *wp)
{
    wchar_t path[MAX_PATH];
    GetConfigPath(path, MAX_PATH);
    HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return FALSE;
    DWORD bytesRead;
    BOOL ok = ReadFile(hf, wp, sizeof(*wp), &bytesRead, NULL)
              && bytesRead == sizeof(*wp)
              && wp->length == sizeof(*wp);
    CloseHandle(hf);
    return ok;
}

/* ================================================================
   Entry point
   ================================================================ */
int WINAPI wWinMain(HINSTANCE hI, HINSTANCE, LPWSTR, int nShow)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BoostVolume();

    /* ── register window class ── */
    WNDCLASSEX wc  = { sizeof(wc) };
    wc.style       = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance    = hI;
    wc.hCursor      = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"ExCntCls";
    wc.hIcon = wc.hIconSm = LoadIcon(NULL, IDI_APPLICATION);
    RegisterClassEx(&wc);

    g_brBg = CreateSolidBrush(COL_BG);

    /* ── fonts ── */
    g_fntTitle = CreateFont(22, 0, 0, 0, FW_BOLD,     0,0,0,
                   DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0, L"Segoe UI");
    g_fntCount = CreateFont(130,0, 0, 0, FW_BOLD,     0,0,0,
                   DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0, L"Segoe UI");
    g_fntBtn   = CreateFont(24, 0, 0, 0, FW_SEMIBOLD, 0,0,0,
                   DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0, L"Segoe UI");
    g_fntStat  = CreateFont(18, 0, 0, 0, FW_NORMAL,   0,0,0,
                   DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0, L"Segoe UI");

    /* ── main window ── */
    WINDOWPLACEMENT savedWp = {};
    BOOL hasSaved = LoadWindowRect(&savedWp);

    int wx, wy, ww, wh;
    if (hasSaved) {
        RECT r = savedWp.rcNormalPosition;
        wx = r.left;  wy = r.top;
        ww = r.right - r.left;  wh = r.bottom - r.top;
    } else {
        int sx = GetSystemMetrics(SM_CXSCREEN);
        int sy = GetSystemMetrics(SM_CYSCREEN);
        wx = (sx - WIN_W) / 2;  wy = (sy - WIN_H) / 2;
        ww = WIN_W;  wh = WIN_H;
    }
    g_hWnd = CreateWindowEx(0, L"ExCntCls", L"Exercise Counter",
        WS_OVERLAPPEDWINDOW,
        wx, wy, ww, wh,
        NULL, NULL, hI, NULL);

    /* ── child controls ── */
    #define CW(cls, txt, st, x, y, w, h, id) \
        CreateWindowEx(0, cls, txt, WS_CHILD | WS_VISIBLE | (st), \
                       x, y, w, h, g_hWnd, (HMENU)(INT_PTR)(id), hI, NULL)

    g_lblTitle  = CW(L"STATIC", L"EXERCISE REP COUNTER",
                     SS_CENTER, 20, 12, 370, 26, ID_LBL_TITLE);
    g_lblCount  = CW(L"STATIC", L"0",
                     SS_CENTER, 10, 48, 390, 150, ID_LBL_COUNT);
    g_lblStatus = CW(L"STATIC", L"Choose a mode to begin",
                     SS_CENTER, 20, 232, 370, 24, ID_LBL_STATUS);
    g_btn60     = CW(L"BUTTON", L"\x25B6  60 SEC",
                     BS_OWNERDRAW, 30, 290, 155, 52, ID_BTN_60);
    g_btn30     = CW(L"BUTTON", L"\x25B6  30 SEC",
                     BS_OWNERDRAW, 230, 290, 155, 52, ID_BTN_30);
    g_btnStop   = CW(L"BUTTON", L"\x25A0  STOP",
                     BS_OWNERDRAW, 30, 358, 155, 52, ID_BTN_STOP);
    g_btnPause  = CW(L"BUTTON", L"\x23F8  PAUSE",
                     BS_OWNERDRAW, 230, 358, 155, 52, ID_BTN_PAUSE);
    g_lblInfo   = CW(L"STATIC", L"1 count per second  \x2022  synced with clock",
                     SS_CENTER, 20, 430, 370, 22, ID_LBL_INFO);
    #undef CW

    SendMessage(g_lblTitle,  WM_SETFONT, (WPARAM)g_fntTitle, TRUE);
    SendMessage(g_lblCount,  WM_SETFONT, (WPARAM)g_fntCount, TRUE);
    SendMessage(g_lblStatus, WM_SETFONT, (WPARAM)g_fntStat,  TRUE);
    SendMessage(g_lblInfo,   WM_SETFONT, (WPARAM)g_fntStat,  TRUE);

    EnableWindow(g_btnStop, FALSE);

    ShowWindow(g_hWnd, (hasSaved && savedWp.showCmd == SW_SHOWMAXIMIZED)
                       ? SW_SHOWMAXIMIZED : nShow);
    UpdateWindow(g_hWnd);

    /* ── message loop ── */
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    /* ── cleanup ── */
    DeleteObject(g_fntCount);  DeleteObject(g_fntBtn);
    DeleteObject(g_fntStat);   DeleteObject(g_fntTitle);
    DeleteObject(g_brBg);
    CoUninitialize();
    return (int)msg.wParam;
}

/* ================================================================
   Counter logic
   ================================================================ */
static void OnStart(int maxCount)
{
    g_count    = 0;
    g_maxCount = maxCount;
    g_active   = true;
    g_stopReq  = false;
    g_paused   = false;

    /* Create pause event in signaled (running) state */
    if (g_pauseEvt) CloseHandle(g_pauseEvt);
    g_pauseEvt = CreateEvent(NULL, TRUE, TRUE, NULL);  /* manual-reset, initially signaled */

    EnableWindow(g_btn60,   FALSE);
    EnableWindow(g_btn30,   FALSE);
    EnableWindow(g_btnStop,  TRUE);
    EnableWindow(g_btnPause, TRUE);
    InvalidateRect(g_btn60,  NULL, FALSE);
    InvalidateRect(g_btn30,  NULL, FALSE);
    InvalidateRect(g_btnStop,  NULL, FALSE);
    InvalidateRect(g_btnPause, NULL, FALSE);

    SetWindowText(g_btnPause, L"\x23F8  PAUSE");

    SetWindowText(g_lblCount,  L"0");
    SetWindowText(g_lblStatus, L"Get ready...");
    InvalidateRect(g_hWnd, &PROG_RC, FALSE);

    /* Launch the counting + speech worker thread */
    g_thread = CreateThread(NULL, 0, CountThread, NULL, 0, NULL);
}

static void OnStop(void)
{
    if (!g_active) return;
    g_stopReq = true;
    /* If paused, unblock the thread so it can exit */
    if (g_pauseEvt) SetEvent(g_pauseEvt);
    /* UI update happens when WM_COUNT_STOP arrives from the thread */
}

static void OnPauseResume(void)
{
    if (!g_active) return;
    if (!g_paused) {
        /* Pause */
        g_paused = true;
        if (g_pauseEvt) ResetEvent(g_pauseEvt);
        SetWindowText(g_btnPause, L"\x25B6  PLAY");
        SetWindowText(g_lblStatus, L"Paused");
        InvalidateRect(g_btnPause, NULL, FALSE);
    } else {
        /* Resume */
        g_paused = false;
        if (g_pauseEvt) SetEvent(g_pauseEvt);
        SetWindowText(g_btnPause, L"\x23F8  PAUSE");
        InvalidateRect(g_btnPause, NULL, FALSE);
    }
}

/* ================================================================
   Window procedure
   ================================================================ */
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {

    /* ── button clicks ── */
    case WM_COMMAND:
        if (LOWORD(w) == ID_BTN_60)    OnStart(60);
        if (LOWORD(w) == ID_BTN_30)    OnStart(30);
        if (LOWORD(w) == ID_BTN_STOP)  OnStop();
        if (LOWORD(w) == ID_BTN_PAUSE) OnPauseResume();
        return 0;

    /* ── worker thread: display count N ── */
    case WM_COUNT_TICK: {
        g_count = (int)w;
        wchar_t num[8];
        wsprintfW(num, L"%d", g_count);
        SetWindowText(g_lblCount, num);

        wchar_t st[48];
        wsprintfW(st, L"Rep  %d / %d", g_count, g_maxCount);
        SetWindowText(g_lblStatus, st);

        InvalidateRect(g_hWnd, &PROG_RC, FALSE);
        return 0;
    }

    /* ── worker thread: exercise completed ── */
    case WM_COUNT_DONE:
        g_active = false;
        EnableWindow(g_btn60,   TRUE);
        EnableWindow(g_btn30,   TRUE);
        EnableWindow(g_btnStop,  FALSE);
        EnableWindow(g_btnPause, FALSE);
        InvalidateRect(g_btn60,  NULL, FALSE);
        InvalidateRect(g_btn30,  NULL, FALSE);
        InvalidateRect(g_btnStop,  NULL, FALSE);
        InvalidateRect(g_btnPause, NULL, FALSE);
        SetWindowText(g_lblStatus, L"Exercise complete!  Choose a mode");
        if (g_thread) { CloseHandle(g_thread); g_thread = NULL; }
        if (g_pauseEvt) { CloseHandle(g_pauseEvt); g_pauseEvt = NULL; }
        return 0;

    /* ── worker thread: acknowledged stop ── */
    case WM_COUNT_STOP: {
        g_active = false;
        EnableWindow(g_btn60,   TRUE);
        EnableWindow(g_btn30,   TRUE);
        EnableWindow(g_btnStop,  FALSE);
        EnableWindow(g_btnPause, FALSE);
        InvalidateRect(g_btn60,  NULL, FALSE);
        InvalidateRect(g_btn30,  NULL, FALSE);
        InvalidateRect(g_btnStop,  NULL, FALSE);
        InvalidateRect(g_btnPause, NULL, FALSE);
        wchar_t buf[80];
        wsprintfW(buf, L"Stopped at %d.  Choose a mode to restart", g_count);
        SetWindowText(g_lblStatus, buf);
        if (g_thread) { CloseHandle(g_thread); g_thread = NULL; }
        if (g_pauseEvt) { CloseHandle(g_pauseEvt); g_pauseEvt = NULL; }
        return 0;
    }

    /* ── dark-theme static controls ── */
    case WM_CTLCOLORSTATIC: {
        HDC  dc  = (HDC)w;
        HWND ctl = (HWND)l;
        SetBkColor(dc, COL_BG);
        SetTextColor(dc, ctl == g_lblCount ? COL_COUNT :
                         ctl == g_lblTitle ? COL_TITLE : COL_STATUS);
        return (LRESULT)g_brBg;
    }

    /* ── owner-draw buttons ── */
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)l;
        bool isGo    = (d->CtlID == ID_BTN_60 || d->CtlID == ID_BTN_30);
        bool isPause = (d->CtlID == ID_BTN_PAUSE);
        bool off     = !!(d->itemState & ODS_DISABLED);
        bool press   = !!(d->itemState & ODS_SELECTED);

        COLORREF bg = off    ? COL_DIS :
                      isPause? (press ? COL_PAUSE_P : COL_PAUSE) :
                      isGo   ? (press ? COL_GO_P : COL_GO)
                             : (press ? COL_STP_P : COL_STP);

        HBRUSH  br  = CreateSolidBrush(bg);
        HPEN    pn  = CreatePen(PS_SOLID, 1, bg);
        HGDIOBJ oBr = SelectObject(d->hDC, br);
        HGDIOBJ oPn = SelectObject(d->hDC, pn);
        RoundRect(d->hDC, d->rcItem.left, d->rcItem.top,
                  d->rcItem.right, d->rcItem.bottom, 14, 14);
        SelectObject(d->hDC, oBr);
        SelectObject(d->hDC, oPn);
        DeleteObject(br);
        DeleteObject(pn);

        SetBkMode(d->hDC, TRANSPARENT);
        SetTextColor(d->hDC, off ? COL_DIS_T : COL_WHITE);
        HGDIOBJ oFnt = SelectObject(d->hDC, g_fntBtn);
        wchar_t txt[32];
        GetWindowText(d->hwndItem, txt, 32);
        DrawText(d->hDC, txt, -1, &d->rcItem,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(d->hDC, oFnt);
        return TRUE;
    }

    /* ── erase background (dark) ── */
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)w, &rc, g_brBg);
        return 1;
    }

    /* ── paint progress bar ── */
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);

        /* bar background */
        HBRUSH b1 = CreateSolidBrush(COL_PROG_BG);
        FillRect(dc, &PROG_RC, b1);
        DeleteObject(b1);

        /* bar fill */
        if (g_count > 0) {
            RECT rf = PROG_RC;
            int mc = g_maxCount > 0 ? g_maxCount : 60;
            rf.right = PROG_RC.left +
                       (PROG_RC.right - PROG_RC.left) * g_count / mc;
            HBRUSH b2 = CreateSolidBrush(COL_PROG_FG);
            FillRect(dc, &rf, b2);
            DeleteObject(b2);
        }

        EndPaint(h, &ps);
        return 0;
    }

    /* ── cleanup ── */
    case WM_DESTROY:
        SaveWindowRect(h);
        if (g_active) {
            g_stopReq = true;
            if (g_pauseEvt) SetEvent(g_pauseEvt);
            if (g_thread) {
                WaitForSingleObject(g_thread, 2000);
                CloseHandle(g_thread);
            }
            if (g_pauseEvt) { CloseHandle(g_pauseEvt); g_pauseEvt = NULL; }
        }
        PostQuitMessage(0);
        return 0;

    /* ── resize: reposition controls ── */
    case WM_SIZE: {
        int cw = LOWORD(l);  /* client width */
        int ch = HIWORD(l);  /* client height */
        if (cw < 200 || ch < 200) return 0;

        /* Title */
        MoveWindow(g_lblTitle, 20, 12, cw - 40, 26, TRUE);
        /* Count number */
        MoveWindow(g_lblCount, 10, 48, cw - 20, ch / 3, TRUE);
        /* Progress bar: repaint needed */
        InvalidateRect(g_hWnd, NULL, TRUE);
        /* Status */
        int statusY = 48 + ch / 3 + 10;
        MoveWindow(g_lblStatus, 20, statusY, cw - 40, 24, TRUE);
        /* Buttons row 1: 60 SEC, 30 SEC */
        int btnW = (cw - 80) / 2;
        int btnY1 = statusY + 40;
        MoveWindow(g_btn60, 25, btnY1, btnW, 52, TRUE);
        MoveWindow(g_btn30, 25 + btnW + 30, btnY1, btnW, 52, TRUE);
        /* Buttons row 2: STOP, PAUSE */
        int btnY2 = btnY1 + 68;
        MoveWindow(g_btnStop,  25, btnY2, btnW, 52, TRUE);
        MoveWindow(g_btnPause, 25 + btnW + 30, btnY2, btnW, 52, TRUE);
        /* Info label */
        MoveWindow(g_lblInfo, 20, ch - 30, cw - 40, 22, TRUE);
        return 0;
    }
    }

    return DefWindowProc(h, m, w, l);
}
