#ifndef DOCK_WINRT_H
#define DOCK_WINRT_H

#include "core/common.h"

typedef struct { void *const *v; } RtObject;
typedef HRESULT (WINAPI *RtOut)(RtObject *, void *);
typedef HRESULT (WINAPI *RtAt)(RtObject *, UINT32, RtObject **);
typedef HRESULT (WINAPI *RtQuery)(RtObject *, REFIID, void **);
typedef ULONG (WINAPI *RtRelease)(RtObject *);

typedef struct WinRt {
    HRESULT (WINAPI *init)(int);
    HRESULT (WINAPI *factory)(void *, REFIID, void **);
    HRESULT (WINAPI *make)(LPCWSTR, UINT32, void **);
    HRESULT (WINAPI *del)(void *);
    LPCWSTR (WINAPI *raw)(void *, UINT32 *);
} WinRt;

enum { RT_QUERY = 0, RT_RELEASE = 2, RT_FIRST = 6, RT_ASYNC_STATUS = 7, RT_RESULTS = 8, RT_CANCEL = 9 };

static inline bool rt_start(WinRt *rt)
{
    HMODULE lib = GetModuleHandleW(L"combase.dll");
    if (!lib) lib = LoadLibraryW(L"combase.dll");
    if (!lib) return false;
    rt->init = (HRESULT (WINAPI *)(int))(void *)GetProcAddress(lib, "RoInitialize");
    rt->factory = (HRESULT (WINAPI *)(void *, REFIID, void **))(void *)GetProcAddress(lib, "RoGetActivationFactory");
    rt->make = (HRESULT (WINAPI *)(LPCWSTR, UINT32, void **))(void *)GetProcAddress(lib, "WindowsCreateString");
    rt->del = (HRESULT (WINAPI *)(void *))(void *)GetProcAddress(lib, "WindowsDeleteString");
    rt->raw = (LPCWSTR (WINAPI *)(void *, UINT32 *))(void *)GetProcAddress(lib, "WindowsGetStringRawBuffer");
    return rt->init && rt->factory && rt->make && rt->del && rt->raw && SUCCEEDED(rt->init(1));
}

static inline void rt_drop(RtObject *p) { if (p) ((RtRelease)p->v[RT_RELEASE])(p); }

static inline HRESULT rt_out(RtObject *p, int slot, void *result)
{
    return p ? ((RtOut)p->v[slot])(p, result) : E_POINTER;
}

static inline RtObject *rt_factory(const WinRt *rt, const wchar_t *name, REFIID iid)
{
    void *cls = NULL;
    RtObject *factory = NULL;
    if (FAILED(rt->make(name, (UINT32)wcslen(name), &cls))) return NULL;
    if (FAILED(rt->factory(cls, iid, (void **)&factory))) factory = NULL;
    rt->del(cls);
    return factory;
}

static inline bool rt_await_for(RtObject *operation, void *result, int attempts)
{
    static const IID async_info = {0x00000036,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    RtObject *info = NULL;
    if (!operation || FAILED(((RtQuery)operation->v[RT_QUERY])(operation, &async_info, (void **)&info)) || !info)
        return false;
    int status = 0;
    for (int i = 0; i < attempts; i++) {
        if (FAILED(rt_out(info, RT_ASYNC_STATUS, &status))) { status = 3; break; }
        if (status) break;
        Sleep(15);
    }
    if (!status) ((HRESULT (WINAPI *)(RtObject *))info->v[RT_CANCEL])(info);
    bool ok = status == 1 && SUCCEEDED(rt_out(operation, RT_RESULTS, result));
    rt_drop(info);
    return ok;
}

static inline bool rt_await(RtObject *operation, void *result)
{
    return rt_await_for(operation, result, 80);
}

static inline void rt_string(const WinRt *rt, RtObject *p, int slot, wchar_t *dest, size_t cap)
{
    dest[0] = 0;
    void *str = NULL;
    if (SUCCEEDED(rt_out(p, slot, &str)) && str) {
        UINT32 len = 0;
        LPCWSTR source = rt->raw(str, &len);
        size_t n = len < cap - 1 ? len : cap - 1;
        if (n && n < len && IS_HIGH_SURROGATE(source[n-1])) n--;
        if (source && n) memcpy(dest, source, n * sizeof(wchar_t));
        dest[n] = 0;
        rt->del(str);
    }
}

#endif
