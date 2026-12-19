/*
 * system.h - the switches and readings behind Control Center and the menu
 * bar: sound, Wi-Fi and Bluetooth radios, Wi-Fi networks, brightness, Night
 * Shift, dark mode, battery and power modes, keyboard layouts, media keys and
 * the weather.
 *
 * Everything uses APIs that ship with Windows. Libraries that are missing on
 * some editions (wlanapi, bluetoothapis, powrprof, WinRT) are loaded at run
 * time, so LiteDock still starts where they are absent; the matching
 * controls are then simply hidden. Slow calls (radio changes, Wi-Fi scans,
 * the weather) run on short-lived worker threads and report back with
 * system_changed(), which redraws whatever shows them.
 */
#ifndef LITEDOCK_SYSTEM_H
#define LITEDOCK_SYSTEM_H

#include "core/common.h"

/* called from worker threads when something has new data */
void system_changed(void);
/* the usage monitor has new readings (redraws only what shows them) */
void usage_changed(void);
/* puts back anything LiteDock changed only while it runs (Night Shift) */
void system_shutdown(void);

/* ---------- audio.c ---------- */

typedef struct AudioDevice {
    wchar_t id[256];
    wchar_t name[128];
    bool    is_default;
} AudioDevice;

bool audio_get(float *volume, bool *mute);
bool audio_system_sounds(float *level, bool set);       /* default output, volume 0..1 */
void audio_set_volume(float v);
void audio_step_volume(float delta);
void audio_set_mute(bool mute);
int  audio_outputs(AudioDevice *out, int cap);
bool audio_set_default(const wchar_t *id);

/* ---------- radios.c (Windows.Devices.Radios) ---------- */

enum { RADIO_WIFI = 1, RADIO_BLUETOOTH = 3 };
/* -1: no such radio (or not known yet), 0 off, 1 on */
int  radio_state(int kind);
void radio_refresh(void);                         /* async */
void radio_set(int kind, bool on);                /* async */

/* ---------- wifi.c (Native Wi-Fi) ---------- */

typedef struct WifiNet {
    wchar_t ssid[64];
    unsigned char raw[32];
    int     raw_len;
    int     signal;                               /* 0..100 */
    bool    secure, connected, known;
    char    auth[16];                             /* WPA2PSK, WPA3SAE, open */
} WifiNet;

bool wifi_available(void);
bool wifi_current(wchar_t *ssid, int cap, int *signal);
void wifi_scan(void);                             /* async; wifi_list shows the result */
int  wifi_list(WifiNet *out, int cap);
bool wifi_scanning(void);
/* connect to a network; password may be NULL for open or known networks.
   async: the result shows up in wifi_current; last error in wifi_error */
void wifi_connect(const WifiNet *n, const wchar_t *password);
void wifi_disconnect(void);
const wchar_t *wifi_status_text(void);

/* ---------- net.c (which network is in use) ---------- */

enum { NET_NONE = 0, NET_ETHERNET, NET_WIFI };

typedef struct NetState {
    int     kind;                                 /* the adapter in use */
    bool    connected;                            /* has a default gateway */
    bool    link;                                 /* cable in / associated */
    bool    has_ethernet, has_wifi;               /* such adapters exist */
    wchar_t name[64];                             /* "Ethernet" */
    wchar_t device[128];                          /* "Realtek PCIe GbE Family Controller" */
    wchar_t ip[48];
    unsigned long long speed;                     /* link speed, bits/s */
} NetState;

void net_read(NetState *out);                     /* cached for 2 s */
void net_speed_text(unsigned long long bps, wchar_t *out, int cap);

/* ---------- stats.c (usage monitor) ---------- */

enum { STAT_CPU = 0, STAT_RAM, STAT_GPU, STAT_DISK, STAT_COUNT };
#define STAT_HISTORY 60
#define STAT_PROCESS_MAX 5
#define STAT_CPU_THREADS_MAX 128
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
#define STAT_DIMM_MAX 4
typedef struct Stats {
    bool   valid;
    float  pct[STAT_COUNT];                       /* 0..100; gpu or disk < 0 if unknown */
    float  hist[STAT_COUNT][STAT_HISTORY];        /* oldest first */
    int    nhist;
    unsigned long long vram_used, vram_total, net_bytes_in, net_bytes_out;
    int    gpu_celsius;                         /* -1 when unavailable */
    bool   net_valid;
    unsigned long long ram_used, ram_total;       /* bytes */
    unsigned long long disk_free, disk_total;     /* system drive, bytes */
    double net_down, net_up;                      /* bytes per second */
    double net_hist_down[STAT_HISTORY], net_hist_up[STAT_HISTORY];
    int    dimm_count, process_count;
    MemoryDevice dimms[STAT_DIMM_MAX];
    ProcessMemory processes[STAT_PROCESS_MAX];  /* working set, sampled only for Activity */
    int    cores;
    int    cpu_process_count, cpu_thread_count;
    bool   cpu_process_ready;
    ProcessCpu cpu_processes[STAT_PROCESS_MAX];
    CpuThreadSample cpu_threads[STAT_CPU_THREADS_MAX];
    wchar_t cpu_name[96], gpu_name[96];
} Stats;

/* readings run on a background thread while anything shows them */
void stats_want(bool on, bool gpu, bool nv_telemetry, int interval_ms);                        /* menu bar or tray shows them */
void stats_cpu_details(bool on);
void stats_hold(bool on);                        /* a panel is open (counted) */
void stats_get(Stats *out);
bool stats_held(void);                          /* the Activity panel is open */
void stats_shutdown(void);
/* "12.3 MB/s" */
void stats_rate_text(double bytes_per_s, wchar_t *out, int cap);
void stats_size_text(unsigned long long bytes, wchar_t *out, int cap);

/* ---------- bluetooth (radios.c) ---------- */

typedef struct BtDevice {
    wchar_t name[128];
    bool    connected;
    unsigned cls;                                 /* class of device */
} BtDevice;
int  bt_devices(BtDevice *out, int cap);          /* paired devices */

/* ---------- display.c ---------- */

bool display_brightness(float *v);                /* 0..1; false if not adjustable */
void display_set_brightness(float v);
float night_shift(void);                          /* 0 off .. 1 warmest */
void night_shift_set(float strength);
bool dark_mode(void);
void dark_mode_set(bool dark);

/* ---------- power.c ---------- */

typedef struct Battery {
    bool present, charging, plugged, saver;
    int  percent;
    int  minutes;                                 /* left, or -1 */
} Battery;

typedef struct PowerPlan {
    GUID    guid;
    wchar_t name[64];
    bool    active;
} PowerPlan;

void battery_read(Battery *b);
int  power_plans(PowerPlan *out, int cap);
void power_plan_set(const GUID *g);

/* ---------- input.c ---------- */

typedef struct KbLayout {
    HKL     hkl;
    wchar_t name[96];
    wchar_t code[8];                              /* EN, FA, ... */
} KbLayout;

int  keyboard_layouts(KbLayout *out, int cap);
HKL  keyboard_current(HWND fg);
void keyboard_activate(HWND fg, HKL hkl);
void keyboard_emoji(void);

/* ---------- weather.c (Open-Meteo) ---------- */

typedef struct WeatherDay {
    int   code;
    float tmin, tmax;
    int   wday;                                   /* 0 Sunday */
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
    wchar_t detail[128];                          /* region, country */
    float   lat, lon;
} Place;

void weather_get(Weather *out);
/* fetch for lat/lon (async). Celsius or Fahrenheit. */
void weather_refresh(float lat, float lon, bool fahrenheit);
/* city search (async); places_get returns the latest result */
void places_search(const wchar_t *query);
int  places_get(Place *out, int cap, bool *loading);
/* one-word description of a WMO weather code */
const wchar_t *weather_text(int code);

#endif
