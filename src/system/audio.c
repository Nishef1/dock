#include "system.h"
#include "app/app.h"
#include "menubar/menubar.h"
#include "shell/shell.h"
#include <mmsystem.h>
#include <math.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <propsys.h>
#include <string.h>
#include <wchar.h>

static const GUID kCLSID_Enum = {0xBCDE0395,0xE52F,0x467C,{0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E}};
static const GUID kIID_Enum   = {0xA95664D2,0x9614,0x4F35,{0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6}};
static const GUID kIID_Volume = {0x5CDF2C82,0x841E,0x4546,{0x97,0x22,0x0C,0xF7,0x40,0x78,0x22,0x9A}};
static const GUID kCLSID_Policy = {0x870af99c,0x171d,0x4f9e,{0xaf,0x0d,0xe6,0x3d,0xf4,0x0c,0x2b,0xc9}};
static const GUID kIID_Policy   = {0xf8679f50,0x850a,0x41cf,{0x9c,0x72,0x43,0x0f,0x29,0x02,0x90,0xc8}};
static const GUID kIID_VolumeEvents = {0x657804FA,0xD6AD,0x4496,{0x8A,0x60,0x35,0x27,0x52,0xAF,0x4F,0x89}};
static const PROPERTYKEY kFriendlyName = {{0xa45c254e,0xdf1c,0x4efd,{0x80,0x20,0x67,0xd1,0x46,0xa8,0x50,0xe0}}, 14};

static IMMDeviceEnumerator *enumerator(void)
{
    IMMDeviceEnumerator *e = NULL;
    if (FAILED(CoCreateInstance(&kCLSID_Enum, NULL, CLSCTX_ALL, &kIID_Enum, (void **)&e))) return NULL;
    return e;
}

static IAudioEndpointVolume *endpoint(EDataFlow flow)
{
    IMMDeviceEnumerator *e = enumerator();
    if (!e) return NULL;
    IMMDevice *dev = NULL;
    IAudioEndpointVolume *v = NULL;
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, flow, eMultimedia, &dev)) && dev) {
        IMMDevice_Activate(dev, &kIID_Volume, CLSCTX_ALL, NULL, (void **)&v);
        IMMDevice_Release(dev);
    }
    IMMDeviceEnumerator_Release(e);
    return v;
}

typedef bool (*SessionVisit)(IAudioSessionControl2 *control, ISimpleAudioVolume *volume, void *context);

static void each_session(SessionVisit visit, void *context)
{
    static const GUID manager_id = {0x77aa99a0,0x1bd6,0x484f,{0x8b,0xc7,0x2c,0x65,0x4c,0x9a,0x9b,0x6f}};
    static const GUID control_id = {0xbfb7ff88,0x7239,0x4fc9,{0x8f,0xa2,0x07,0xc9,0x50,0xbe,0x9c,0x6d}};
    static const GUID volume_id = {0x87ce5498,0x68d6,0x44e5,{0x92,0x15,0x6d,0xa4,0x7e,0xf8,0x83,0xd8}};
    IMMDeviceEnumerator *devices = enumerator();
    if (!devices) return;
    IMMDevice *dev = NULL;
    IAudioSessionManager2 *manager = NULL;
    IAudioSessionEnumerator *sessions = NULL;
    int count = 0;
    bool done = false;
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(devices, eRender, eMultimedia, &dev)) && dev &&
        SUCCEEDED(IMMDevice_Activate(dev, &manager_id, CLSCTX_ALL, NULL, (void **)&manager)) && manager &&
        SUCCEEDED(IAudioSessionManager2_GetSessionEnumerator(manager, &sessions)) && sessions &&
        SUCCEEDED(IAudioSessionEnumerator_GetCount(sessions, &count))) {
        for (int i = 0; i < count && !done; i++) {
            IAudioSessionControl *base = NULL;
            IAudioSessionControl2 *control = NULL;
            ISimpleAudioVolume *volume = NULL;
            if (SUCCEEDED(IAudioSessionEnumerator_GetSession(sessions, i, &base)) && base &&
                SUCCEEDED(IAudioSessionControl_QueryInterface(base, &control_id, (void **)&control)) && control &&
                SUCCEEDED(IAudioSessionControl2_QueryInterface(control, &volume_id, (void **)&volume)) && volume)
                done = visit(control, volume, context);
            if (volume) ISimpleAudioVolume_Release(volume);
            if (control) IAudioSessionControl2_Release(control);
            if (base) IAudioSessionControl_Release(base);
        }
    }
    if (sessions) IAudioSessionEnumerator_Release(sessions);
    if (manager) IAudioSessionManager2_Release(manager);
    if (dev) IMMDevice_Release(dev);
    IMMDeviceEnumerator_Release(devices);
}

typedef struct SystemSounds {
    float *level;
    bool set, ok;
} SystemSounds;

static bool visit_system_sounds(IAudioSessionControl2 *control, ISimpleAudioVolume *volume, void *context)
{
    SystemSounds *sounds = context;
    if (IAudioSessionControl2_IsSystemSoundsSession(control) != S_OK) return false;
    sounds->ok = SUCCEEDED(sounds->set
        ? ISimpleAudioVolume_SetMasterVolume(volume, clampf(*sounds->level, 0.f, 1.f), NULL)
        : ISimpleAudioVolume_GetMasterVolume(volume, sounds->level));
    return sounds->ok;
}

bool audio_system_sounds(float *level, bool set)
{
    SystemSounds sounds = { level, set, false };
    each_session(visit_system_sounds, &sounds);
    return sounds.ok;
}

typedef struct SessionList {
    AudioSession *out;
    int count, cap;
} SessionList;

static void session_name(IAudioSessionControl2 *control, DWORD pid, wchar_t *out, int cap)
{
    LPWSTR shown = NULL;
    if (SUCCEEDED(IAudioSessionControl2_GetDisplayName(control, &shown)) && shown) {
        if (shown[0] && shown[0] != L'@') wcsncpy(out, shown, (size_t)cap - 1);
        CoTaskMemFree(shown);
    }
    if (out[0]) return;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;
    wchar_t exe[MAX_PATH];
    DWORD length = ARRAYSIZE(exe);
    bool found = QueryFullProcessImageNameW(process, 0, exe, &length);
    CloseHandle(process);
    if (!found || (exe_description(exe, out, cap) && out[0])) return;
    const wchar_t *base = wcsrchr(exe, L'\\');
    wcsncpy(out, base ? base + 1 : exe, (size_t)cap - 1);
    wchar_t *dot = wcsrchr(out, L'.');
    if (dot) *dot = 0;
}

static bool visit_list(IAudioSessionControl2 *control, ISimpleAudioVolume *volume, void *context)
{
    SessionList *list = context;
    AudioSessionState state = AudioSessionStateExpired;
    DWORD pid = 0;
    if (IAudioSessionControl2_IsSystemSoundsSession(control) == S_OK ||
        FAILED(IAudioSessionControl2_GetState(control, &state)) || state == AudioSessionStateExpired ||
        FAILED(IAudioSessionControl2_GetProcessId(control, &pid)) || !pid || pid == GetCurrentProcessId())
        return false;
    for (int i = 0; i < list->count; i++)
        if (list->out[i].pid == pid) return false;
    AudioSession *session = &list->out[list->count];
    memset(session, 0, sizeof *session);
    session->pid = pid;
    BOOL mute = FALSE;
    if (FAILED(ISimpleAudioVolume_GetMasterVolume(volume, &session->level))) return false;
    if (SUCCEEDED(ISimpleAudioVolume_GetMute(volume, &mute))) session->mute = mute != FALSE;
    session_name(control, pid, session->name, ARRAYSIZE(session->name));
    if (session->name[0]) list->count++;
    return list->count >= list->cap;
}

int audio_sessions(AudioSession *out, int cap)
{
    SessionList list = { out, 0, cap };
    if (cap > 0) each_session(visit_list, &list);
    return list.count;
}

typedef struct SessionLevel {
    DWORD pid;
    float level;
    bool ok;
} SessionLevel;

static bool visit_level(IAudioSessionControl2 *control, ISimpleAudioVolume *volume, void *context)
{
    SessionLevel *wanted = context;
    DWORD pid = 0;
    if (FAILED(IAudioSessionControl2_GetProcessId(control, &pid)) || pid != wanted->pid) return false;
    if (SUCCEEDED(ISimpleAudioVolume_SetMasterVolume(volume, wanted->level, NULL))) wanted->ok = true;
    ISimpleAudioVolume_SetMute(volume, FALSE, NULL);
    return false;
}

bool audio_session_set(DWORD pid, float level)
{
    SessionLevel wanted = { pid, clampf(level, 0.f, 1.f), false };
    each_session(visit_level, &wanted);
    return wanted.ok;
}

static struct {
    IAudioEndpointVolume *volume;
    wchar_t device[256];
    HWND target;
    UINT message;
} watched;

static HRESULT STDMETHODCALLTYPE events_query(IAudioEndpointVolumeCallback *self, REFIID id, void **out)
{
    if (!IsEqualGUID(id, &IID_IUnknown) && !IsEqualGUID(id, &kIID_VolumeEvents)) {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = self;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE events_reference(IAudioEndpointVolumeCallback *self)
{
    (void)self;
    return 1;
}

static HRESULT STDMETHODCALLTYPE events_notify(IAudioEndpointVolumeCallback *self, PAUDIO_VOLUME_NOTIFICATION_DATA data)
{
    (void)self;
    if (!data) return E_POINTER;
    WPARAM level = 0;
    memcpy(&level, &data->fMasterVolume, sizeof data->fMasterVolume);
    PostMessageW(watched.target, watched.message, level, data->bMuted);
    return S_OK;
}

static IAudioEndpointVolumeCallbackVtbl events_table = { events_query, events_reference, events_reference, events_notify };
static IAudioEndpointVolumeCallback events = { &events_table };

void audio_watch(HWND target, UINT message)
{
    wchar_t device[256] = L"";
    IMMDeviceEnumerator *e = target ? enumerator() : NULL;
    IMMDevice *dev = NULL;
    if (e && SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eMultimedia, &dev)) && dev) {
        LPWSTR id = NULL;
        if (SUCCEEDED(IMMDevice_GetId(dev, &id)) && id) {
            wcsncpy(device, id, 255);
            CoTaskMemFree(id);
        }
    }
    watched.target = target;
    watched.message = message;
    if (wcscmp(device, watched.device)) {
        if (watched.volume) {
            IAudioEndpointVolume_UnregisterControlChangeNotify(watched.volume, &events);
            IAudioEndpointVolume_Release(watched.volume);
            watched.volume = NULL;
        }
        watched.device[0] = 0;
        if (device[0] &&
            SUCCEEDED(IMMDevice_Activate(dev, &kIID_Volume, CLSCTX_ALL, NULL, (void **)&watched.volume)) &&
            SUCCEEDED(IAudioEndpointVolume_RegisterControlChangeNotify(watched.volume, &events)))
            wcscpy(watched.device, device);
    }
    if (dev) IMMDevice_Release(dev);
    if (e) IMMDeviceEnumerator_Release(e);
}

bool audio_get(float *volume, bool *mute)
{
    IAudioEndpointVolume *v = endpoint(eRender);
    if (!v) return false;
    float lv = 0.f;
    BOOL m = FALSE;
    IAudioEndpointVolume_GetMasterVolumeLevelScalar(v, &lv);
    IAudioEndpointVolume_GetMute(v, &m);
    IAudioEndpointVolume_Release(v);
    if (volume) *volume = lv;
    if (mute) *mute = m != FALSE;
    return true;
}

typedef struct PeakMeter PeakMeter;
typedef struct PeakMeterVtbl {
    HRESULT (STDMETHODCALLTYPE *query)(PeakMeter *self, REFIID id, void **out);
    ULONG (STDMETHODCALLTYPE *add_ref)(PeakMeter *self);
    ULONG (STDMETHODCALLTYPE *release)(PeakMeter *self);
    HRESULT (STDMETHODCALLTYPE *peak)(PeakMeter *self, float *level);
} PeakMeterVtbl;
struct PeakMeter { const PeakMeterVtbl *table; };

bool audio_peak(float *level)
{
    static const GUID meter_id = {0xC02216F6,0x8C67,0x4B5B,{0x9D,0x00,0xD0,0x08,0xE7,0x3E,0x00,0x64}};
    static PeakMeter *meter;
    if (level && !meter) {
        IMMDeviceEnumerator *e = enumerator();
        IMMDevice *dev = NULL;
        if (e && SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eMultimedia, &dev)) && dev) {
            IMMDevice_Activate(dev, &meter_id, CLSCTX_ALL, NULL, (void **)&meter);
            IMMDevice_Release(dev);
        }
        if (e) IMMDeviceEnumerator_Release(e);
    }
    bool read = level && meter && SUCCEEDED(meter->table->peak(meter, level));
    if (meter && !read) {
        meter->table->release(meter);
        meter = NULL;
    }
    return read;
}

static bool play_feedback(bool empty_bin)
{
    enum { RATE = 16000, SAMPLES = 1280, BYTES = SAMPLES * 2 };
    static const BYTE header[44] = {
        'R','I','F','F', (36 + BYTES) & 255, (36 + BYTES) >> 8, 0, 0,
        'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0,1,0,
        RATE & 255,RATE >> 8,0,0, (RATE*2) & 255,(RATE*2) >> 8,0,0, 2,0,16,0,
        'd','a','t','a', BYTES & 255,BYTES >> 8,0,0
    };
    static BYTE waves[2][44 + BYTES];
    static bool ready[2];
    int which = empty_bin ? 1 : 0;
    BYTE *wave = waves[which];
    if (!ready[which]) {
        memcpy(wave, header, sizeof header);
        for (int i = 0; i < SAMPLES; i++) {
            double t = (double)i / RATE, q = (double)i / SAMPLES, fade = 1.0 - q;
            double gain = fade * fade * (i < 96 ? (double)i / 96.0 : 1.0);
            double base = empty_bin ? (650.0 - 210.0*q) : 880.0;
            double over = empty_bin ? (1010.0 - 270.0*q) : 1320.0;
            short sample = (short)((empty_bin ? 5500.0 : 4100.0) * gain * (sin(2.0 * 3.141592653589793 * base * t) +
                                                    0.23 * sin(2.0 * 3.141592653589793 * over * t)));
            unsigned bits = (unsigned)(unsigned short)sample;
            wave[44 + i*2] = (BYTE)(bits & 255u);
            wave[45 + i*2] = (BYTE)(bits >> 8);
        }
        ready[which] = true;
    }
    return PlaySoundW((LPCWSTR)(const void *)wave, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT |
                      (empty_bin ? 0 : SND_NOSTOP)) != FALSE;
}

void audio_bin_emptied(void) { play_feedback(true); }

static void volume_chime(void)
{
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (!app.cfg.mb_volume_feedback || (last && now - last < 105)) return;
    if (play_feedback(false)) last = now;
}

static void volume_apply(float value, bool relative)
{
    IAudioEndpointVolume *v = endpoint(eRender);
    if (!v) return;
    BOOL muted = FALSE;
    HRESULT state = IAudioEndpointVolume_GetMute(v, &muted);
    if (relative) {
        float current = 0.f;
        if (FAILED(IAudioEndpointVolume_GetMasterVolumeLevelScalar(v, &current))) {
            IAudioEndpointVolume_Release(v);
            return;
        }
        value += current;
    }
    value = clampf(value, 0.f, 1.f);
    HRESULT changed = IAudioEndpointVolume_SetMasterVolumeLevelScalar(v, value, NULL);
    if (!relative && value > 0.001f && SUCCEEDED(changed) &&
        SUCCEEDED(IAudioEndpointVolume_SetMute(v, FALSE, NULL))) { state = S_OK; muted = FALSE; }
    IAudioEndpointVolume_Release(v);
    if (SUCCEEDED(changed) && SUCCEEDED(state)) {
        menubar_volume_changed(value, muted != FALSE);
        if (!muted && value > 0.001f) volume_chime();
    }
}

void audio_set_volume(float level) { volume_apply(level, false); }
void audio_step_volume(float delta) { if (delta) volume_apply(delta, true); }

void audio_set_mute(bool mute)
{
    IAudioEndpointVolume *v = endpoint(eRender);
    if (!v) return;
    float level = 0.f;
    bool changed = SUCCEEDED(IAudioEndpointVolume_SetMute(v, mute ? TRUE : FALSE, NULL)) &&
                   SUCCEEDED(IAudioEndpointVolume_GetMasterVolumeLevelScalar(v, &level));
    IAudioEndpointVolume_Release(v);
    if (changed) menubar_volume_changed(level, mute);
}

bool audio_mic_get(bool *mute)
{
    IAudioEndpointVolume *mic = endpoint(eCapture);
    if (!mic) return false;
    BOOL muted = FALSE;
    bool read = SUCCEEDED(IAudioEndpointVolume_GetMute(mic, &muted));
    IAudioEndpointVolume_Release(mic);
    *mute = muted != FALSE;
    return read;
}

void audio_mic_set_mute(bool mute)
{
    IAudioEndpointVolume *mic = endpoint(eCapture);
    if (!mic) return;
    IAudioEndpointVolume_SetMute(mic, mute ? TRUE : FALSE, NULL);
    IAudioEndpointVolume_Release(mic);
}

int audio_outputs(AudioDevice *out, int cap)
{
    IMMDeviceEnumerator *e = enumerator();
    if (!e) return 0;
    wchar_t def[256] = L"";
    IMMDevice *d = NULL;
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eMultimedia, &d)) && d) {
        LPWSTR id = NULL;
        if (SUCCEEDED(IMMDevice_GetId(d, &id)) && id) {
            wcsncpy(def, id, 255);
            CoTaskMemFree(id);
        }
        IMMDevice_Release(d);
    }
    int n = 0;
    IMMDeviceCollection *col = NULL;
    if (SUCCEEDED(IMMDeviceEnumerator_EnumAudioEndpoints(e, eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
        UINT count = 0;
        IMMDeviceCollection_GetCount(col, &count);
        for (UINT i = 0; i < count && n < cap; i++) {
            IMMDevice *dev = NULL;
            if (FAILED(IMMDeviceCollection_Item(col, i, &dev)) || !dev) continue;
            AudioDevice *a = &out[n];
            memset(a, 0, sizeof *a);
            LPWSTR id = NULL;
            if (SUCCEEDED(IMMDevice_GetId(dev, &id)) && id) {
                wcsncpy(a->id, id, 255);
                CoTaskMemFree(id);
            }
            IPropertyStore *ps = NULL;
            if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &ps)) && ps) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(IPropertyStore_GetValue(ps, &kFriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
                    wcsncpy(a->name, pv.pwszVal, 127);
                PropVariantClear(&pv);
                IPropertyStore_Release(ps);
            }
            a->is_default = !wcscmp(a->id, def);
            if (a->id[0]) n++;
            IMMDevice_Release(dev);
        }
        IMMDeviceCollection_Release(col);
    }
    IMMDeviceEnumerator_Release(e);
    return n;
}

bool audio_set_default(const wchar_t *id)
{
    void *pc = NULL;
    if (FAILED(CoCreateInstance(&kCLSID_Policy, NULL, CLSCTX_ALL, &kIID_Policy, &pc)) || !pc) return false;
    typedef HRESULT (STDMETHODCALLTYPE *SetDefaultFn)(void *, LPCWSTR, ERole);
    typedef ULONG (STDMETHODCALLTYPE *ReleaseFn)(void *);
    void **vt = *(void ***)pc;
    SetDefaultFn set = (SetDefaultFn)vt[13];
    bool ok = SUCCEEDED(set(pc, id, eConsole));
    set(pc, id, eMultimedia);
    set(pc, id, eCommunications);
    ((ReleaseFn)vt[2])(pc);
    return ok;
}
