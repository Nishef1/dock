#include "system.h"
#include "core/platform.h"
#include <winhttp.h>
#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static Weather wx;
static Place   places[8];
static int     nplaces;
static bool    places_loading;
static LONG    wx_gen, pl_gen;

static BOOL CALLBACK init_once(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    return TRUE;
}
static void init(void) { InitOnceExecuteOnce(&once, init_once, NULL, NULL); }

static char *https_get(const wchar_t *host, const wchar_t *path, wchar_t *err, int errcap)
{
    char *body = NULL;
    size_t len = 0;
    HINTERNET s = WinHttpOpen(L"LiteDock/" APP_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s)
        s = WinHttpOpen(L"LiteDock/" APP_VERSION, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0) : NULL;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : NULL;
    if (r) WinHttpSetTimeouts(r, 5000, 8000, 8000, 10000);
    if (!r || !WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, NULL)) {
        swprintf(err, (size_t)errcap, L"No connection");
        goto out;
    }
    DWORD code = 0, sz = sizeof code;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
    if (code != 200) {
        swprintf(err, (size_t)errcap, L"The weather service answered %lu", (unsigned long)code);
        goto out;
    }
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(r, &avail) || avail == 0) break;
        if (len + avail > (1u << 20)) break;
        char *nb = realloc(body, len + avail + 1);
        if (!nb) break;
        body = nb;
        DWORD got = 0;
        if (!WinHttpReadData(r, body + len, avail, &got)) break;
        len += got;
    }
    if (body) body[len] = 0;
    else swprintf(err, (size_t)errcap, L"Empty answer");
out:
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return body;
}

static double num(const cJSON *o, const char *key, double dflt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : dflt;
}

static double num_at(const cJSON *arr, int i, double dflt)
{
    const cJSON *v = cJSON_GetArrayItem(arr, i);
    return cJSON_IsNumber(v) ? v->valuedouble : dflt;
}

static int weekday(const char *iso)
{
    int y = 0, m = 0, d = 0;
    if (sscanf(iso, "%d-%d-%d", &y, &m, &d) != 3) return 0;
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[(m - 1) % 12] + d) % 7;
}

typedef struct WxJob { float lat, lon; bool f; LONG gen; } WxJob;

#define WEATHER_CACHE L"weather.json"
#define WEATHER_CACHE_AGE (6ull * 60u * 60u * 10000000u)

static Weather parse_forecast(const char *body)
{
    Weather w;
    memset(&w, 0, sizeof w);
    cJSON *root = body ? cJSON_Parse(body) : NULL;
    const cJSON *cur = root ? cJSON_GetObjectItemCaseSensitive(root, "current") : NULL;
    if (cur) {
        w.valid    = true;
        w.temp     = (float)num(cur, "temperature_2m", 0);
        w.feels    = (float)num(cur, "apparent_temperature", w.temp);
        w.humidity = (int)num(cur, "relative_humidity_2m", 0);
        w.is_day   = num(cur, "is_day", 1) != 0;
        w.code     = (int)num(cur, "weather_code", 0);
        w.wind     = (float)num(cur, "wind_speed_10m", 0);
        const cJSON *h = cJSON_GetObjectItemCaseSensitive(root, "hourly");
        if (h) {
            const cJSON *tm = cJSON_GetObjectItemCaseSensitive(h, "time");
            const cJSON *tt = cJSON_GetObjectItemCaseSensitive(h, "temperature_2m");
            const cJSON *cc = cJSON_GetObjectItemCaseSensitive(h, "weather_code");
            const cJSON *dd = cJSON_GetObjectItemCaseSensitive(h, "is_day");
            int n = cJSON_GetArraySize(tm);
            for (int i = 1; i < n && w.nhours < 6; i++) {
                const cJSON *s = cJSON_GetArrayItem(tm, i);
                WeatherHour *o = &w.hours[w.nhours++];
                o->hour = cJSON_IsString(s) && strlen(s->valuestring) >= 13 ? atoi(s->valuestring + 11) : 0;
                o->temp = (float)num_at(tt, i, 0);
                o->code = (int)num_at(cc, i, 0);
                o->day  = num_at(dd, i, 1) != 0;
            }
        }
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(root, "daily");
        if (d) {
            const cJSON *tm = cJSON_GetObjectItemCaseSensitive(d, "time");
            const cJSON *cc = cJSON_GetObjectItemCaseSensitive(d, "weather_code");
            const cJSON *hi = cJSON_GetObjectItemCaseSensitive(d, "temperature_2m_max");
            const cJSON *lo = cJSON_GetObjectItemCaseSensitive(d, "temperature_2m_min");
            int n = cJSON_GetArraySize(tm);
            for (int i = 0; i < n && w.ndays < 7; i++) {
                const cJSON *s = cJSON_GetArrayItem(tm, i);
                WeatherDay *o = &w.days[w.ndays++];
                o->wday = cJSON_IsString(s) ? weekday(s->valuestring) : 0;
                o->code = (int)num_at(cc, i, 0);
                o->tmax = (float)num_at(hi, i, 0);
                o->tmin = (float)num_at(lo, i, 0);
            }
        }
    }
    cJSON_Delete(root);
    return w;
}

static void show_cached(const char *key, LONG gen)
{
    wchar_t path[PATH_CAP];
    FILETIME written, now;
    if (!app_data_path(WEATHER_CACHE, path) || !file_time(path, &written)) return;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER from = {.LowPart = written.dwLowDateTime, .HighPart = written.dwHighDateTime};
    ULARGE_INTEGER to = {.LowPart = now.dwLowDateTime, .HighPart = now.dwHighDateTime};
    if (to.QuadPart - from.QuadPart > WEATHER_CACHE_AGE) return;
    int len = 0;
    char *text = file_read(path, &len);
    size_t head = strlen(key);
    if (text && !strncmp(text, key, head) && text[head] == '\n') {
        Weather w = parse_forecast(text + head + 1);
        EnterCriticalSection(&lock);
        bool show = w.valid && gen == wx_gen && !wx.valid;
        if (show) {
            w.loading = true;
            wx = w;
        }
        LeaveCriticalSection(&lock);
        if (show) system_changed();
    }
    free(text);
}

static void save_cached(const char *key, const char *body)
{
    wchar_t folder[PATH_CAP], path[PATH_CAP];
    if (!app_data_path(NULL, folder) || !app_data_path(WEATHER_CACHE, path)) return;
    CreateDirectoryW(folder, NULL);
    size_t size = strlen(key) + strlen(body) + 2;
    char *text = malloc(size);
    if (!text) return;
    int len = snprintf(text, size, "%s\n%s", key, body);
    if (len > 0) file_write(path, text, len);
    free(text);
}

static DWORD WINAPI weather_thread(void *arg)
{
    WxJob job = *(WxJob *)arg;
    free(arg);
    wchar_t path[600], err[96] = L"";
    swprintf(path, 600,
        L"/v1/forecast?latitude=%.4f&longitude=%.4f"
        L"&current=temperature_2m,apparent_temperature,relative_humidity_2m,is_day,weather_code,wind_speed_10m"
        L"&hourly=temperature_2m,weather_code,is_day&forecast_hours=7"
        L"&daily=weather_code,temperature_2m_max,temperature_2m_min&forecast_days=7&timezone=auto%ls",
        job.lat, job.lon, job.f ? L"&temperature_unit=fahrenheit&wind_speed_unit=mph" : L"");
    char key[600];
    WideCharToMultiByte(CP_UTF8, 0, path, -1, key, sizeof key, NULL, NULL);
    Weather current;
    weather_get(&current);
    if (!current.valid) show_cached(key, job.gen);
    char *body = https_get(L"api.open-meteo.com", path, err, 96);
    trace("weather: forecast %s%ls", body ? "received" : "failed: ", body ? L"" : err);

    Weather w = parse_forecast(body);
    if (!w.valid && !err[0]) wcscpy(err, L"Couldn't read the forecast");

    EnterCriticalSection(&lock);
    if (job.gen == wx_gen) {
        if (w.valid) {
            w.when = GetTickCount64();
            wx = w;
            save_cached(key, body);
        }
        else { wx.loading = false; wcscpy(wx.error, err); }
    }
    LeaveCriticalSection(&lock);
    free(body);
    system_changed();
    return 0;
}

void weather_get(Weather *out)
{
    init();
    EnterCriticalSection(&lock);
    *out = wx;
    LeaveCriticalSection(&lock);
}

void weather_refresh(float lat, float lon, bool fahrenheit)
{
    init();
    WxJob *j = malloc(sizeof *j);
    if (!j) return;
    EnterCriticalSection(&lock);
    j->gen = ++wx_gen;
    wx.loading = true;
    wx.error[0] = 0;
    LeaveCriticalSection(&lock);
    j->lat = lat; j->lon = lon; j->f = fahrenheit;
    HANDLE t = CreateThread(NULL, 0, weather_thread, j, 0, NULL);
    if (t) CloseHandle(t);
    else free(j);
}


typedef struct PlJob { wchar_t q[96]; LONG gen; } PlJob;

static void url_encode(const wchar_t *in, wchar_t *out, int cap)
{
    char utf8[400];
    int n = WideCharToMultiByte(CP_UTF8, 0, in, -1, utf8, sizeof utf8, NULL, NULL);
    int o = 0;
    for (int i = 0; i < n - 1 && o + 4 < cap; i++) {
        unsigned char c = (unsigned char)utf8[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = c;
        else o += swprintf(out + o, (size_t)(cap - o), L"%%%02X", c);
    }
    out[o] = 0;
}

static void utf8_to(const char *s, wchar_t *out, int cap)
{
    out[0] = 0;
    if (s) MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap);
    out[cap - 1] = 0;
}

static DWORD WINAPI places_thread(void *arg)
{
    PlJob job = *(PlJob *)arg;
    free(arg);
    wchar_t enc[400], path[600], err[96];
    url_encode(job.q, enc, 400);
    swprintf(path, 600, L"/v1/search?name=%ls&count=8&format=json", enc);
    char *body = https_get(L"geocoding-api.open-meteo.com", path, err, 96);
    trace("weather: city search %s%ls", body ? "received" : "failed: ", body ? L"" : err);
    cJSON *root = body ? cJSON_Parse(body) : NULL;
    free(body);
    Place found[8];
    int n = 0;
    const cJSON *res = root ? cJSON_GetObjectItemCaseSensitive(root, "results") : NULL;
    const cJSON *it;
    cJSON_ArrayForEach(it, res) {
        if (n >= 8) break;
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (!cJSON_IsString(name)) continue;
        Place *p = &found[n++];
        utf8_to(name->valuestring, p->name, 96);
        wchar_t a1[64] = L"", co[64] = L"";
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(it, "admin1");
        if (cJSON_IsString(v)) utf8_to(v->valuestring, a1, 64);
        v = cJSON_GetObjectItemCaseSensitive(it, "country");
        if (cJSON_IsString(v)) utf8_to(v->valuestring, co, 64);
        swprintf(p->detail, 128, L"%ls%ls%ls", a1, a1[0] && co[0] ? L", " : L"", co);
        p->lat = (float)num(it, "latitude", 0);
        p->lon = (float)num(it, "longitude", 0);
    }
    cJSON_Delete(root);
    EnterCriticalSection(&lock);
    if (job.gen == pl_gen) {
        memcpy(places, found, sizeof(Place) * (size_t)n);
        nplaces = n;
        places_loading = false;
    }
    LeaveCriticalSection(&lock);
    system_changed();
    return 0;
}

void places_search(const wchar_t *query)
{
    init();
    if (!query || !query[0]) return;
    PlJob *j = malloc(sizeof *j);
    if (!j) return;
    wcsncpy(j->q, query, 95);
    j->q[95] = 0;
    EnterCriticalSection(&lock);
    j->gen = ++pl_gen;
    places_loading = true;
    LeaveCriticalSection(&lock);
    HANDLE t = CreateThread(NULL, 0, places_thread, j, 0, NULL);
    if (t) CloseHandle(t);
    else free(j);
}

int places_get(Place *out, int cap, bool *loading)
{
    init();
    EnterCriticalSection(&lock);
    int n = nplaces < cap ? nplaces : cap;
    memcpy(out, places, sizeof(Place) * (size_t)n);
    if (loading) *loading = places_loading;
    LeaveCriticalSection(&lock);
    return n;
}

const wchar_t *weather_text(int c)
{
    if (c == 0) return L"Clear";
    if (c == 1) return L"Mostly Clear";
    if (c == 2) return L"Partly Cloudy";
    if (c == 3) return L"Cloudy";
    if (c == 45 || c == 48) return L"Fog";
    if (c >= 51 && c <= 55) return L"Drizzle";
    if (c == 56 || c == 57) return L"Freezing Drizzle";
    if (c >= 61 && c <= 65) return L"Rain";
    if (c == 66 || c == 67) return L"Freezing Rain";
    if (c >= 71 && c <= 75) return L"Snow";
    if (c == 77) return L"Snow Grains";
    if (c >= 80 && c <= 82) return L"Showers";
    if (c == 85 || c == 86) return L"Snow Showers";
    if (c == 95) return L"Thunderstorm";
    if (c == 96 || c == 99) return L"Thunderstorm, Hail";
    return L"Weather";
}
