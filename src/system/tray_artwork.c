#include "tray_artwork.h"
#include "tray_host.h"
#include "tray_input.h"
#include "shell/shell.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define TRAY_REGISTRY L"Control Panel\\NotifyIconSettings"
#define MAX_TRAY_WINDOWS 512
#define MAX_ICON_PNG (256 * 1024)

typedef struct TrayOwner {
    HWND window;
    DWORD pid;
    int path;
} TrayOwner;

typedef struct TrayOwners {
    TrayOwner windows[MAX_TRAY_WINDOWS];
    wchar_t paths[MAX_TRAY_WINDOWS][PATH_CAP];
    int count, paths_used;
    bool ready;
} TrayOwners;

static BOOL CALLBACK collect_owner(HWND window, LPARAM context)
{
    TrayOwners *owners = (TrayOwners *)context;
    if (owners->count == MAX_TRAY_WINDOWS) return FALSE;
    DWORD pid;
    if (GetWindowThreadProcessId(window, &pid))
        owners->windows[owners->count++] = (TrayOwner){window, pid, -1};
    return owners->count < MAX_TRAY_WINDOWS;
}

static void collect_paths(TrayOwners *owners)
{
    owners->ready = true;
    EnumWindows(collect_owner, (LPARAM)owners);
    HWND window = NULL;
    while (owners->count < MAX_TRAY_WINDOWS &&
           (window = FindWindowExW(HWND_MESSAGE, window, NULL, NULL)))
        collect_owner(window, (LPARAM)owners);
    for (int i = 0; i < owners->count; i++) {
        TrayOwner *owner = &owners->windows[i];
        for (int j = 0; j < i; j++) {
            if (owners->windows[j].pid != owner->pid) continue;
            owner->path = owners->windows[j].path;
            break;
        }
        if (owner->path >= 0) continue;
        owner->path = owners->paths_used++;
        window_process_path(owner->window, owners->paths[owner->path], PATH_CAP);
    }
}

static bool registry_path(HKEY key, wchar_t path[PATH_CAP])
{
    DWORD bytes = PATH_CAP * sizeof *path;
    if (RegGetValueW(key, NULL, L"ExecutablePath", RRF_RT_REG_SZ, NULL, path, &bytes) != ERROR_SUCCESS)
        return false;
    if (*path != L'{') return *path != 0;
    wchar_t *end = wcschr(path, L'}');
    GUID folder;
    PWSTR base = NULL;
    if (!end) return false;
    wchar_t rest[PATH_CAP];
    wcscpy(rest, end + 1);
    end[1] = 0;
    bool ok = SUCCEEDED(CLSIDFromString(path, &folder)) &&
              SUCCEEDED(SHGetKnownFolderPath(&folder, KF_FLAG_DEFAULT, NULL, &base)) && base;
    if (ok) {
        size_t len = wcslen(base);
        ok = len + wcslen(rest) < PATH_CAP;
        if (ok) {
            wcscpy(path, base);
            wcscpy(path + len, rest);
        }
    }
    CoTaskMemFree(base);
    return ok;
}

static const wchar_t *normal_path(const wchar_t *path)
{
    return !wcsncmp(path, L"\\\\?\\", 4) || !wcsncmp(path, L"\\??\\", 4) ? path + 4 : path;
}

static bool icon_location(HKEY key, TrayOwners *owners, const wchar_t *path, RECT *rect)
{
    NOTIFYICONIDENTIFIER icon = {.cbSize = sizeof icon};
    wchar_t guid[40];
    DWORD bytes = sizeof guid;
    if (RegGetValueW(key, NULL, L"IconGuid", RRF_RT_REG_SZ, NULL, guid, &bytes) == ERROR_SUCCESS &&
        SUCCEEDED(CLSIDFromString(guid, &icon.guidItem)) && !IsEqualGUID(&icon.guidItem, &GUID_NULL))
        return Shell_NotifyIconGetRect(&icon, rect) == S_OK;
    icon.guidItem = GUID_NULL;
    bytes = sizeof icon.uID;
    if (RegGetValueW(key, NULL, L"UID", RRF_RT_REG_DWORD, NULL, &icon.uID, &bytes) != ERROR_SUCCESS ||
        !path[0]) return false;
    if (!owners->ready) collect_paths(owners);
    bool found = false;
    for (int i = 0; i < owners->count; i++) {
        TrayOwner *owner = &owners->windows[i];
        if (_wcsicmp(normal_path(owners->paths[owner->path]), normal_path(path))) continue;
        RECT match;
        icon.hWnd = owner->window;
        if (Shell_NotifyIconGetRect(&icon, &match) != S_OK) continue;
        if (found) return false;
        *rect = match;
        found = true;
    }
    return found;
}

static bool decode_icon(IWICImagingFactory *wic, BYTE *png, DWORD bytes, TrayMirrorEntry *entry)
{
    static const BYTE signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (bytes < sizeof signature || memcmp(signature, png, sizeof signature)) return false;
    IStream *stream = SHCreateMemStream(png, bytes);
    if (!stream) return false;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    bool ok = false;
    UINT w, h;
    if (SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(wic, stream, NULL, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) &&
        SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h)) && w && h && w <= 256 && h <= 256) {
        IWICBitmapSource *source = (IWICBitmapSource *)frame;
        UINT size = w > h ? w : h;
        if (size > TRAY_PX) {
            w = (UINT)MulDiv((int)w, TRAY_PX, (int)size);
            h = (UINT)MulDiv((int)h, TRAY_PX, (int)size);
            size = TRAY_PX;
            if (w && h && SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(wic, &scaler)) &&
                SUCCEEDED(IWICBitmapScaler_Initialize(scaler, source, w, h, WICBitmapInterpolationModeFant)))
                source = (IWICBitmapSource *)scaler;
            else source = NULL;
        }
        uint32_t px[TRAY_PX * TRAY_PX];
        if (source && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(wic, &converter)) &&
            SUCCEEDED(IWICFormatConverter_Initialize(converter, source, &GUID_WICPixelFormat32bppPBGRA,
                                                     WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, w * 4, w * h * 4, (BYTE *)px))) {
            memset(entry->px, 0, sizeof entry->px);
            for (UINT y = 0; y < h; y++)
                memcpy(entry->px + (y + (size-h)/2)*size + (size-w)/2, px + y*w, w * sizeof *px);
            entry->size = tray_trim(entry->px, (int)size);
            entry->has_pixels = true;
            entry->lightness = tray_pixels_lightness(entry->px, entry->size);
            ok = true;
        }
    }
    if (converter) IWICFormatConverter_Release(converter);
    if (scaler) IWICBitmapScaler_Release(scaler);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    IStream_Release(stream);
    return ok;
}

static bool same_snapshot(HKEY root, const wchar_t *a, const wchar_t *b)
{
    DWORD size_a = 0, size_b = 0;
    if (RegGetValueW(root, a, L"IconSnapshot", RRF_RT_REG_BINARY, NULL, NULL, &size_a) != ERROR_SUCCESS ||
        RegGetValueW(root, b, L"IconSnapshot", RRF_RT_REG_BINARY, NULL, NULL, &size_b) != ERROR_SUCCESS ||
        !size_a || size_a != size_b || size_a > MAX_ICON_PNG) return false;
    BYTE *png_a = malloc(size_a), *png_b = malloc(size_b);
    bool same = false;
    if (png_a && png_b &&
        RegGetValueW(root, a, L"IconSnapshot", RRF_RT_REG_BINARY, NULL, png_a, &size_a) == ERROR_SUCCESS &&
        RegGetValueW(root, b, L"IconSnapshot", RRF_RT_REG_BINARY, NULL, png_b, &size_b) == ERROR_SUCCESS)
        same = !memcmp(png_a, png_b, size_a);
    free(png_a);
    free(png_b);
    return same;
}

typedef struct HostKey {
    bool valid;
    GUID guid;
    UINT uid;
    wchar_t path[PATH_CAP];
} HostKey;

static void read_host_key(uint32_t source, HostKey *out)
{
    HWND owner;
    out->valid = tray_host_identity(source, &owner, &out->uid, &out->guid);
    if (out->valid) window_process_path(owner, out->path, PATH_CAP);
}

static void read_registry_identity(HKEY key, GUID *guid, UINT *uid)
{
    wchar_t text[40];
    DWORD bytes = sizeof text;
    if (RegGetValueW(key, NULL, L"IconGuid", RRF_RT_REG_SZ, NULL, text, &bytes) != ERROR_SUCCESS ||
        FAILED(CLSIDFromString(text, guid))) *guid = GUID_NULL;
    bytes = sizeof *uid;
    if (RegGetValueW(key, NULL, L"UID", RRF_RT_REG_DWORD, NULL, uid, &bytes) != ERROR_SUCCESS) *uid = 0;
}

static bool host_key_matches(const HostKey *host, const GUID *guid, UINT uid, const wchar_t *path)
{
    if (!host->valid) return false;
    if (!IsEqualGUID(&host->guid, &GUID_NULL)) return IsEqualGUID(&host->guid, guid);
    return IsEqualGUID(guid, &GUID_NULL) && host->uid == uid && path[0] &&
           !_wcsicmp(normal_path(host->path), normal_path(path));
}

int tray_cached_artwork(TrayMirrorEntry *entries, int count)
{
    HKEY root;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, TRAY_REGISTRY, 0, KEY_READ, &root) != ERROR_SUCCESS)
        return 0;
    TrayOwners *owners = calloc(1, sizeof *owners);
    unsigned matches[TRAY_MIRROR_MAX] = {0};
    int loaded = 0;
    HostKey hosted[TRAY_MIRROR_MAX] = {0};
    for (int i = 0; i < count; i++)
        if (entries[i].hidden) read_host_key(entries[i].source, &hosted[i]);
    if (owners) for (DWORD i = 0; i < 512; i++) {
        wchar_t key_name[64];
        DWORD chars = ARRAYSIZE(key_name);
        if (RegEnumKeyExW(root, i, key_name, &chars, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        HKEY key;
        if (RegOpenKeyExW(root, key_name, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) continue;
        RECT rect;
        wchar_t path[PATH_CAP];
        if (!registry_path(key, path)) path[0] = 0;
        bool found = icon_location(key, owners, path, &rect);
        GUID guid = GUID_NULL;
        UINT uid = 0;
        read_registry_identity(key, &guid, &uid);
        RegCloseKey(key);
        int match = -1;
        for (int j = 0; j < count; j++) {
            RECT b = entries[j].bounds;
            if (entries[j].hidden) {
                if (!host_key_matches(&hosted[j], &guid, uid, path)) continue;
            } else if (!found || !tray_axis_matches(rect.left, rect.right, b.left, b.right) ||
                       !tray_axis_matches(rect.top, rect.bottom, b.top, b.bottom)) continue;
            if (match >= 0) { match = -1; break; }
            match = j;
        }
        if (match >= 0) {
            if (++matches[match] == 1) wcscpy(entries[match].key, key_name);
            else entries[match].key[0] = 0;
        }
    }
    free(owners);
    for (int i = 0; i < count; i++) {
        if (entries[i].hidden || matches[i] || !entries[i].name[0]) continue;
        wchar_t pick[64] = {0};
        bool same = true;
        for (DWORD k = 0; k < 512; k++) {
            wchar_t key_name[64];
            DWORD chars = ARRAYSIZE(key_name);
            if (RegEnumKeyExW(root, k, key_name, &chars, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            bool used = false;
            for (int j = 0; j < count; j++)
                if (entries[j].key[0] && !_wcsicmp(entries[j].key, key_name)) { used = true; break; }
            if (used) continue;
            HKEY key;
            if (RegOpenKeyExW(root, key_name, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) continue;
            wchar_t tip[96] = {0};
            DWORD bytes = sizeof tip;
            RegGetValueW(key, NULL, L"InitialTooltip", RRF_RT_REG_SZ | RRF_ZEROONFAILURE, NULL, tip, &bytes);
            bool hit = tray_tip_prefix(entries[i].name, tip);
            RegCloseKey(key);
            if (!hit) continue;
            if (!pick[0]) wcscpy(pick, key_name);
            else if (!same_snapshot(root, pick, key_name)) { same = false; break; }
        }
        if (!same || !pick[0]) continue;
        wcscpy(entries[i].key, pick);
        matches[i] = 1;
    }
    IWICImagingFactory *wic = NULL;
    for (int i = 0; i < count; i++) {
        if (entries[i].has_pixels || matches[i] != 1) continue;
        DWORD bytes;
        if (RegGetValueW(root, entries[i].key, L"IconSnapshot", RRF_RT_REG_BINARY, NULL, NULL, &bytes) != ERROR_SUCCESS ||
            !bytes || bytes > MAX_ICON_PNG) continue;
        if (!wic && FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                            &IID_IWICImagingFactory, (void **)&wic))) break;
        BYTE *png = malloc(bytes);
        if (!png) break;
        if (RegGetValueW(root, entries[i].key, L"IconSnapshot", RRF_RT_REG_BINARY, NULL, png, &bytes) == ERROR_SUCCESS &&
            decode_icon(wic, png, bytes, &entries[i])) {
            entries[i].cached = true;
            loaded++;
        }
        free(png);
    }
    if (wic) IWICImagingFactory_Release(wic);
    RegCloseKey(root);
    return loaded;
}
