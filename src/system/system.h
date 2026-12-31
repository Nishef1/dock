#ifndef DOCK_SYSTEM_H
#define DOCK_SYSTEM_H

#include "core/common.h"

void system_changed(void);
void usage_changed(void);
void system_shutdown(void);


typedef struct AudioDevice {
    wchar_t id[256];
    wchar_t name[128];
    bool    is_default;
} AudioDevice;

enum { AUDIO_SESSION_MAX = 8 };

typedef struct AudioSession {
    DWORD   pid;
    float   level;
    bool    mute;
    wchar_t name[96];
} AudioSession;

int  audio_sessions(AudioSession *out, int cap);
bool audio_session_set(DWORD pid, float level);
bool audio_get(float *volume, bool *mute);
bool audio_peak(float *level);
void audio_watch(HWND target, UINT message);
bool audio_system_sounds(float *level, bool set);
void audio_bin_emptied(void);
void audio_set_volume(float v);
void audio_step_volume(float delta);
void audio_set_mute(bool mute);
bool audio_mic_get(bool *mute);
void audio_mic_set_mute(bool mute);
int  audio_outputs(AudioDevice *out, int cap);
bool audio_set_default(const wchar_t *id);


enum { RADIO_WIFI = 1, RADIO_BLUETOOTH = 3 };
int  radio_state(int kind);
void radio_refresh(void);
void radio_set(int kind, bool on);


typedef struct WifiNet {
    wchar_t ssid[64];
    unsigned char raw[32];
    int     raw_len;
    int     signal;
    bool    secure, connected, known;
    char    auth[16];
} WifiNet;

bool wifi_available(void);
bool wifi_current(wchar_t *ssid, int cap, int *signal);
void wifi_scan(void);
int  wifi_list(WifiNet *out, int cap);
bool wifi_scanning(void);
void wifi_connect(const WifiNet *n, const wchar_t *password);
void wifi_disconnect(void);
const wchar_t *wifi_status_text(void);


enum { NET_NONE = 0, NET_ETHERNET, NET_WIFI };
#define NET_ADAPTER_MAX 4

typedef struct NetAdapter {
    wchar_t name[64];
    wchar_t ip[48];
    bool    vpn;
    bool    active;
} NetAdapter;

typedef struct NetState {
    int     kind;
    bool    connected;
    bool    online, blocked, vpn;
    bool    link;
    bool    has_ethernet, has_wifi;
    wchar_t name[64];
    wchar_t device[128];
    wchar_t ip[48];
    wchar_t vpn_name[64];
    wchar_t vpn_ip[48];
    wchar_t public_ip[48];
    wchar_t country[4];
    wchar_t country_name[32];
    NetAdapter adapters[NET_ADAPTER_MAX];
    int     adapter_count;
    unsigned long long speed;
} NetState;

void net_read(NetState *out);
const wchar_t *net_status_text(const NetState *net);
void net_speed_text(unsigned long long bps, wchar_t *out, int cap);


enum { STAT_CPU = 0, STAT_RAM, STAT_GPU, STAT_DISK, STAT_COUNT };
#define STAT_HISTORY 60
#define STAT_PROCESS_MAX 5
#define STAT_CPU_THREADS_MAX 128
#define STAT_GPU_ENGINES 4
typedef struct ProcessMemory {
    wchar_t name[96], path[MAX_PATH];
    unsigned long long bytes;
    DWORD pid;
} ProcessMemory;

typedef struct ProcessCpu {
    wchar_t name[96], path[MAX_PATH];
    float pct;
    DWORD pid;
    unsigned long long born;
} ProcessCpu;

typedef struct CpuThreadSample {
    unsigned group, index;
    float pct;
} CpuThreadSample;

#include "memory_devices.h"
#include "storage.h"
#define STAT_DIMM_MAX 4
typedef struct GpuEngineSample {
    const wchar_t *label;
    float pct;
} GpuEngineSample;

typedef struct Stats {
    bool   valid;
    float  pct[STAT_COUNT];
    float  hist[STAT_COUNT][STAT_HISTORY];
    int    nhist;
    unsigned long long vram_used, vram_total, net_bytes_in, net_bytes_out;
    int    gpu_celsius;
    bool   net_valid;
    unsigned long long ram_used, ram_total;
    unsigned long long disk_free, disk_total;
    double net_down, net_up;
    double net_hist_down[STAT_HISTORY], net_hist_up[STAT_HISTORY];
    int    dimm_count, process_count;
    MemoryDevice dimms[STAT_DIMM_MAX];
    ProcessMemory processes[STAT_PROCESS_MAX];
    int    cores;
    int    cpu_process_count, cpu_thread_count;
    bool   cpu_process_ready;
    ProcessCpu cpu_processes[STAT_PROCESS_MAX];
    CpuThreadSample cpu_threads[STAT_CPU_THREADS_MAX];
    int    gpu_process_count, disk_count;
    ProcessCpu gpu_processes[STAT_PROCESS_MAX];
    GpuEngineSample gpu_engines[STAT_GPU_ENGINES];
    DiskInfo disks[STORAGE_DISK_MAX];
    wchar_t cpu_name[96], gpu_name[96];
} Stats;

bool stats_has_nv(void);
void stats_want(bool on, bool gpu, bool net, bool nv_telemetry, int interval_ms);
void stats_cpu_details(bool on);
void stats_gpu_details(bool on);
void stats_disk_details(bool on);
void stats_hold(bool on);
void stats_get(Stats *out);
bool stats_held(void);
void stats_shutdown(void);
void stats_rate_text(double bytes_per_s, wchar_t *out, int cap);
void stats_size_text(unsigned long long bytes, wchar_t *out, int cap);


#define BT_DEVICE_LIMIT 32

typedef struct BtDevice {
    wchar_t name[128];
    bool    connected;
    unsigned cls;
    uint64_t address;
    int battery;
} BtDevice;
int  bt_devices(BtDevice *out, int cap);
void bt_battery_request(void);


enum { DISPLAY_LEVELS = 4, DISPLAY_NAME = 64 };
typedef struct DisplayLevel {
    wchar_t name[DISPLAY_NAME];
    float   level;
} DisplayLevel;
void display_levels_refresh(void);
int  display_levels(DisplayLevel out[DISPLAY_LEVELS]);
void display_set_level(int index, float v);
bool display_brightness(float *v);
void display_set_brightness(float v);
void display_brightness_watch(HWND window);
int display_brightness_event(WPARAM event, LPARAM data);
float night_shift(void);
void night_shift_set(float strength);
bool dark_mode(void);
void dark_mode_set(bool dark);


typedef struct Battery {
    bool present, charging, plugged, saver, ups;
    int  percent;
    int  minutes;
} Battery;

typedef struct PowerPlan {
    GUID    guid;
    wchar_t name[64];
    bool    active;
} PowerPlan;

void battery_read(Battery *b);
int  power_plans(PowerPlan *out, int cap);
enum { POWER_SLEEP = 1u, POWER_HIBERNATE = 2u };
unsigned power_suspend_modes(void);
bool power_suspend(bool hibernate);
void power_plan_set(const GUID *g);


typedef struct KbLayout {
    HKL     hkl;
    wchar_t name[96];
    wchar_t code[8];
    wchar_t country[4];
} KbLayout;

void keyboard_describe(HKL hkl, KbLayout *out);
int  keyboard_layouts(KbLayout *out, int cap);
HKL  keyboard_current(HWND fg);
void keyboard_activate(HWND fg, HKL hkl);
void keyboard_emoji(void);


typedef struct WeatherDay {
    int   code;
    float tmin, tmax;
    int   wday;
} WeatherDay;

typedef struct WeatherHour {
    int   code, hour;
    bool  day;
    float temp;
} WeatherHour;

typedef struct Weather {
    bool    valid;
    bool    loading;
    wchar_t error[96];
    float   temp, feels, wind;
    int     humidity, code;
    bool    is_day;
    WeatherDay  days[7];
    int         ndays;
    WeatherHour hours[6];
    int         nhours;
    ULONGLONG   when;
} Weather;

typedef struct Place {
    wchar_t name[96];
    wchar_t detail[128];
    float   lat, lon;
} Place;

void weather_get(Weather *out);
void weather_refresh(float lat, float lon, bool fahrenheit);
void places_search(const wchar_t *query);
int  places_get(Place *out, int cap, bool *loading);
const wchar_t *weather_text(int code);

#endif
