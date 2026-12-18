/*
 * icons.c - high quality icons from the Windows shell.
 *
 * We ask the system image list for the 256 px "jumbo" icon (falling back to
 * 48 px when an app ships only small icons), convert it to premultiplied
 * BGRA and keep a short mip chain. Only the levels the dock can actually
 * display at the current DPI are kept, so a dock of 20 apps holds about 2 MB
 * of icon pixels.
 */
#include "shell.h"
#include "core/platform.h"
#include "render/canvas.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <propsys.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <stdio.h>

static const GUID kIID_IImageList   = {0x46EB5926,0x582E,0x4017,{0x9F,0xDF,0xE8,0x99,0x8D,0xAA,0x09,0x50}};
static const GUID kCLSID_ShellLink  = {0x00021401,0x0000,0x0000,{0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID kIID_IShellLinkW  = {0x000214F9,0x0000,0x0000,{0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID kIID_IPersistFile = {0x0000010B,0x0000,0x0000,{0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID kIID_IPropStore   = {0x886D8EEB,0x8CF2,0x4446,{0x8D,0x02,0xCD,0xBA,0x1D,0xBD,0xCF,0x99}};
static const PROPERTYKEY kPKEY_AUMID = {{0x9F4C2855,0x9F79,0x4B39,{0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 5};

static bool ends_with_i(const wchar_t *s, const wchar_t *suffix)
{
    size_t a = wcslen(s), b = wcslen(suffix);
    return a >= b && _wcsicmp(s + a - b, suffix) == 0;
}

/* ---------- HICON -> premultiplied image ---------- */

static bool hicon_to_image(HICON h, Image *out)
{
    ICONINFO ii;
    if (!GetIconInfo(h, &ii)) return false;
    bool ok = false;
    BITMAP bm;
    if (ii.hbmColor && GetObject(ii.hbmColor, sizeof bm, &bm)) {
        int w = bm.bmWidth, hgt = bm.bmHeight;
        if (w > 0 && hgt > 0 && image_alloc(out, w, hgt)) {
            BITMAPINFO bi;
            memset(&bi, 0, sizeof bi);
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -hgt;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            HDC dc = GetDC(NULL);
            if (!dc || GetDIBits(dc, ii.hbmColor, 0, (UINT)hgt, out->px, &bi, DIB_RGB_COLORS) != hgt) {
                if (dc) ReleaseDC(NULL, dc);
                image_free(out);
                goto done;
            }
            size_t n = (size_t)w * (size_t)hgt;
            bool has_alpha = false;
            for (size_t i = 0; i < n && !has_alpha; i++)
                if (out->px[i] >> 24) has_alpha = true;
            if (!has_alpha && ii.hbmMask) {
                /* legacy icon: take transparency from the AND mask */
                uint32_t *mk = (uint32_t *)malloc(n * 4u);
                if (mk) {
                    if (GetDIBits(dc, ii.hbmMask, 0, (UINT)hgt, mk, &bi, DIB_RGB_COLORS) == hgt)
                    for (size_t i = 0; i < n; i++)
                        out->px[i] = (out->px[i] & 0x00FFFFFFu) |
                                     ((mk[i] & 0x00FFFFFFu) ? 0u : 0xFF000000u);
                    free(mk);
                }
            }
            ReleaseDC(NULL, dc);
            /* premultiply */
            for (size_t i = 0; i < n; i++) {
                uint32_t p = out->px[i];
                uint32_t a = p >> 24;
                if (a > 0) ok = true;
                if (a == 255) continue;
                if (a == 0) { out->px[i] = 0; continue; }
                uint32_t r = ((p >> 16) & 255u) * a / 255u;
                uint32_t g = ((p >> 8) & 255u) * a / 255u;
                uint32_t b = (p & 255u) * a / 255u;
                out->px[i] = (a << 24) | (r << 16) | (g << 8) | b;
            }
            if (!ok) image_free(out);
        }
    }
done:
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    return ok;
}

/* ---------- shell lookups ---------- */

static int sys_icon_index(const wchar_t *path)
{
    SHFILEINFOW fi;
    memset(&fi, 0, sizeof fi);
    if (is_shell_path(path)) {
        PIDLIST_ABSOLUTE pidl = NULL;
        if (FAILED(SHParseDisplayName(path, NULL, &pidl, 0, NULL)) || !pidl) return -1;
        DWORD_PTR r = SHGetFileInfoW((LPCWSTR)pidl, 0, &fi, sizeof fi,
                                     SHGFI_PIDL | SHGFI_SYSICONINDEX);
        CoTaskMemFree(pidl);
        return r ? fi.iIcon : -1;
    }
    DWORD attr = GetFileAttributesW(path);
    DWORD_PTR r;
    if (attr == INVALID_FILE_ATTRIBUTES)
        r = SHGetFileInfoW(path, FILE_ATTRIBUTE_NORMAL, &fi, sizeof fi,
                           SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES);
    else
        r = SHGetFileInfoW(path, 0, &fi, sizeof fi, SHGFI_SYSICONINDEX);
    return r ? fi.iIcon : -1;
}

static HICON icon_from_list(int list, int index)
{
    IImageList *il = NULL;
    HICON h = NULL;
    if (SUCCEEDED(SHGetImageList(list, &kIID_IImageList, (void **)&il)) && il) {
        if (FAILED(IImageList_GetIcon(il, index, ILD_TRANSPARENT, &h))) h = NULL;
        IImageList_Release(il);
    }
    return h;
}

/* opaque bounding box, used to spot small icons padded into a 256 frame */
static void opaque_extent(const Image *img, int *right, int *bottom)
{
    int r = 0, b = 0;
    for (int y = 0; y < img->h; y++)
        for (int x = 0; x < img->w; x++)
            if ((img->px[(size_t)y * (size_t)img->w + (size_t)x] >> 24) > 8) {
                if (x + 1 > r) r = x + 1;
                if (y + 1 > b) b = y + 1;
            }
    *right = r;
    *bottom = b;
}

static bool upscale_bilinear(const Image *s, int T, Image *d)
{
    if (!image_alloc(d, T, T)) return false;
    float k = (float)s->w / (float)T;
    for (int y = 0; y < T; y++) {
        float sy = ((float)y + 0.5f) * k - 0.5f;
        if (sy < 0.f) sy = 0.f;
        int y0 = (int)sy;
        int y1 = y0 + 1 < s->h ? y0 + 1 : s->h - 1;
        float fy = sy - (float)y0;
        for (int x = 0; x < T; x++) {
            float sx = ((float)x + 0.5f) * k - 0.5f;
            if (sx < 0.f) sx = 0.f;
            int x0 = (int)sx;
            int x1 = x0 + 1 < s->w ? x0 + 1 : s->w - 1;
            float fx = sx - (float)x0;
            uint32_t p00 = s->px[(size_t)y0 * (size_t)s->w + (size_t)x0];
            uint32_t p01 = s->px[(size_t)y0 * (size_t)s->w + (size_t)x1];
            uint32_t p10 = s->px[(size_t)y1 * (size_t)s->w + (size_t)x0];
            uint32_t p11 = s->px[(size_t)y1 * (size_t)s->w + (size_t)x1];
            uint32_t out = 0;
            for (int c = 0; c < 32; c += 8) {
                float a = (float)((p00 >> c) & 255u) * (1 - fx) + (float)((p01 >> c) & 255u) * fx;
                float b = (float)((p10 >> c) & 255u) * (1 - fx) + (float)((p11 >> c) & 255u) * fx;
                float v = a * (1 - fy) + b * fy;
                out |= (uint32_t)(v + 0.5f) << c;
            }
            d->px[(size_t)y * (size_t)T + (size_t)x] = out;
        }
    }
    return true;
}

static bool downscale_area(const Image *s, int T, Image *d)
{
    if (!image_alloc(d, T, T)) return false;
    blit_scaled(d->px, T, T, s, 0.f, 0.f, (float)T, 1.f, 1.f);
    return true;
}

/* a soft black silhouette of the icon, drawn under it as its shadow */
static void make_shadow(IconMips *m)
{
    const Image *src = &m->lv[0];
    for (int i = 0; i < m->levels; i++)
        if (m->lv[i].w >= 48) src = &m->lv[i];
    int n = src->w, pad = (n * 3 + 12) / 25;           /* 12% */
    int S = n + 2 * pad;
    if (!image_alloc(&m->shadow, S, S)) return;
    memset(m->shadow.px, 0, (size_t)S * (size_t)S * 4);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            uint32_t a = src->px[(size_t)y * (size_t)n + (size_t)x] >> 24;
            m->shadow.px[(size_t)(y + pad) * (size_t)S + (size_t)(x + pad)] = a << 24;
        }
    image_blur(&m->shadow, n / 14 + 1);
    m->shadow_pad = (float)pad / (float)n;
}

static bool finish_icon(Image src, int max_px, IconMips *out)
{
    int T = 32;
    while (T < max_px && T < 512) T *= 2;

    Image base = { 0, 0, NULL };
    if (src.w == T && src.h == T) {
        base = src;
        src.px = NULL;
    } else if (src.w > T) {
        if (!downscale_area(&src, T, &base)) { image_free(&src); return false; }
    } else {
        if (!upscale_bilinear(&src, T, &base)) { image_free(&src); return false; }
    }
    image_free(&src);

    return icon_from_image(&base, out);
}

bool icon_load(const wchar_t *path, int max_px, IconMips *out)
{
    memset(out, 0, sizeof *out);
    int idx = sys_icon_index(path);
    Image src = { 0, 0, NULL };
    HICON h = idx >= 0 ? icon_from_list(SHIL_JUMBO, idx) : NULL;
    if (h) {
        bool got = hicon_to_image(h, &src);
        DestroyIcon(h);
        if (got && src.w >= 128) {
            int r, b;
            opaque_extent(&src, &r, &b);
            if (r <= 64 && b <= 64) image_free(&src);   /* padded small icon */
        }
    }
    const int sizes[] = { SHIL_EXTRALARGE, SHIL_LARGE, SHIL_SMALL };
    for (int i = 0; idx >= 0 && i < (int)ARRAYSIZE(sizes) && !src.px; i++) {
        h = icon_from_list(sizes[i], idx);
        if (!h) continue;
        hicon_to_image(h, &src);
        DestroyIcon(h);
    }
    if (!src.px && !is_shell_path(path)) {
        HICON large = NULL;
        if (ExtractIconExW(path, 0, &large, NULL, 1) && large) {
            hicon_to_image(large, &src);
            DestroyIcon(large);
        }
    }
    if (!src.px) return false;
    return finish_icon(src, max_px, out);
}

bool icon_load_file(const wchar_t *path, int max_px, IconMips *out)
{
    if (!ends_with_i(path, L".ico")) return false;
    int size = 32;
    while (size < max_px && size < 512) size *= 2;
    HICON h = (HICON)LoadImageW(NULL, path, IMAGE_ICON, size, size, LR_LOADFROMFILE);
    if (!h) return false;
    Image src = {0};
    bool ok = hicon_to_image(h, &src);
    DestroyIcon(h);
    return ok && finish_icon(src, max_px, out);
}

/* an icon drawn by LiteDock itself (Launchpad): base is a square image whose
   side is a power of two; it is taken over */
bool icon_from_image(Image *base, IconMips *out)
{
    memset(out, 0, sizeof *out);
    if (!base->px) return false;
    out->lv[0] = *base;
    base->px = NULL;
    out->levels = 1;
    while (out->levels < 8 && out->lv[out->levels - 1].w > 16) {
        const Image *prev = &out->lv[out->levels - 1];
        if (!downscale_area(prev, prev->w / 2, &out->lv[out->levels])) break;
        out->levels++;
    }
    make_shadow(out);
    return true;
}

void icon_free(IconMips *m)
{
    for (int i = 0; i < m->levels; i++) image_free(&m->lv[i]);
    image_free(&m->shadow);
    m->levels = 0;
}

/* smallest level that is still at least as large as the requested size */
const Image *icon_pick(const IconMips *m, float size)
{
    if (!m->levels) return NULL;
    for (int i = m->levels - 1; i >= 0; i--)
        if ((float)m->lv[i].w >= size - 0.01f) return &m->lv[i];
    return &m->lv[0];
}

/* ---------- names and match keys ---------- */

bool exe_description(const wchar_t *exe, wchar_t *out, int cap)
{
    DWORD dummy = 0;
    DWORD sz = GetFileVersionInfoSizeW(exe, &dummy);
    if (!sz) return false;
    void *buf = malloc(sz);
    if (!buf) return false;
    bool ok = false;
    if (GetFileVersionInfoW(exe, 0, sz, buf)) {
        struct { WORD lang, cp; } *tr = NULL;
        UINT len = 0;
        if (VerQueryValueW(buf, L"\\VarFileInfo\\Translation", (void **)&tr, &len) && tr && len >= 4) {
            wchar_t q[80];
            swprintf(q, 80, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->lang, tr->cp);
            wchar_t *val = NULL;
            UINT vl = 0;
            if (VerQueryValueW(buf, q, (void **)&val, &vl) && val && vl > 1 && *val) {
                wcsncpy(out, val, (size_t)cap - 1);
                out[cap - 1] = 0;
                ok = true;
            }
        }
    }
    free(buf);
    return ok;
}

static void display_name(const wchar_t *path, wchar_t *out, int cap)
{
    SHFILEINFOW fi;
    memset(&fi, 0, sizeof fi);
    out[0] = 0;
    if (is_shell_path(path)) {
        PIDLIST_ABSOLUTE pidl = NULL;
        if (SUCCEEDED(SHParseDisplayName(path, NULL, &pidl, 0, NULL)) && pidl) {
            if (SHGetFileInfoW((LPCWSTR)pidl, 0, &fi, sizeof fi, SHGFI_PIDL | SHGFI_DISPLAYNAME))
                wcsncpy(out, fi.szDisplayName, (size_t)cap - 1);
            CoTaskMemFree(pidl);
        }
    } else if (SHGetFileInfoW(path, 0, &fi, sizeof fi, SHGFI_DISPLAYNAME)) {
        wcsncpy(out, fi.szDisplayName, (size_t)cap - 1);
    }
    out[cap - 1] = 0;
    if (!out[0]) {
        const wchar_t *s = wcsrchr(path, L'\\');
        wcsncpy(out, s ? s + 1 : path, (size_t)cap - 1);
        out[cap - 1] = 0;
    }
    if (ends_with_i(out, L".exe") || ends_with_i(out, L".lnk"))
        out[wcslen(out) - 4] = 0;
}

static void resolve_link(const wchar_t *lnk, Item *it)
{
    IShellLinkW *sl = NULL;
    if (FAILED(CoCreateInstance(&kCLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &kIID_IShellLinkW, (void **)&sl)) || !sl)
        return;
    IPersistFile *pf = NULL;
    if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &kIID_IPersistFile, (void **)&pf)) && pf) {
        if (SUCCEEDED(IPersistFile_Load(pf, lnk, STGM_READ))) {
            wchar_t raw[MAX_PATH] = L"", tgt[MAX_PATH] = L"";
            if (SUCCEEDED(IShellLinkW_GetPath(sl, raw, MAX_PATH, NULL, 0)) && raw[0]) {
                ExpandEnvironmentStringsW(raw, tgt, MAX_PATH);
                if (ends_with_i(tgt, L".exe")) wcsncpy(it->match_exe, tgt, MAX_PATH - 1);
            }
            IPropertyStore *ps = NULL;
            if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &kIID_IPropStore, (void **)&ps)) && ps) {
                PROPVARIANT v;
                memset(&v, 0, sizeof v);
                if (SUCCEEDED(IPropertyStore_GetValue(ps, &kPKEY_AUMID, &v)) &&
                    v.vt == VT_LPWSTR && v.pwszVal)
                    wcsncpy(it->match_aumid, v.pwszVal, 255);
                PropVariantClear(&v);
                IPropertyStore_Release(ps);
            }
        }
        IPersistFile_Release(pf);
    }
    IShellLinkW_Release(sl);
}

void item_resolve(Item *it)
{
    it->match_exe[0] = 0;
    it->match_aumid[0] = 0;
    if (it->kind != ITEM_APP) return;

    const wchar_t *p = it->path;
    if (_wcsnicmp(p, L"shell:AppsFolder\\", 17) == 0) {
        wcsncpy(it->match_aumid, p + 17, 255);
        it->match_aumid[255] = 0;
    } else if (ends_with_i(p, L".lnk")) {
        resolve_link(p, it);
    } else if (ends_with_i(p, L".exe")) {
        wcsncpy(it->match_exe, p, MAX_PATH - 1);
        it->match_exe[MAX_PATH - 1] = 0;
    }
    CharLowerW(it->match_exe);

    if (!it->label[0]) {
        const wchar_t *exe = ends_with_i(p, L".exe") ? p : NULL;
        if (!exe || !exe_description(exe, it->label, 128))
            display_name(p, it->label, 128);
    }
}
