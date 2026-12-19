#ifndef LITEDOCK_MEMORY_DEVICES_H
#define LITEDOCK_MEMORY_DEVICES_H

#include <stddef.h>
#include <stdint.h>

typedef struct MemoryDevice {
    uint64_t bytes;
    unsigned speed;
    char locator[32], vendor[32];
} MemoryDevice;

static inline unsigned smbios_u16(const uint8_t *v)
{
    return (unsigned)v[0] | (unsigned)v[1] << 8;
}

static inline uint32_t smbios_u32(const uint8_t *v)
{
    return (uint32_t)smbios_u16(v) | (uint32_t)smbios_u16(v + 2) << 16;
}

static inline void memory_name(char out[32], const uint8_t *b, const uint8_t *end, unsigned index)
{
    out[0] = 0;
    if (!index) return;
    while (index > 1 && b < end) {
        while (b < end && *b) b++;
        if (b < end) b++;
        index--;
    }
    size_t k = 0;
    while (b < end && *b && k < 31) {
        unsigned ch = *b++;
        out[k++] = ch >= 32 && ch <= 126 ? (char)ch : '?';
    }
    out[k] = 0;
}

static inline int memory_devices(const uint8_t *buf, size_t size, MemoryDevice *out, int cap)
{
    if (!buf || !out || size < 8 || cap < 1) return 0;
    size_t len = smbios_u32(buf + 4);
    if (len > size - 8) return 0;
    const uint8_t *end = buf + 8 + len, *p = buf + 8;
    int n = 0;
    while (n < cap && end - p >= 4) {
        unsigned type = p[0], width = p[1];
        if (width < 4 || (size_t)(end - p) < width + 2u || type == 127) break;
        const uint8_t *str = p + width, *last = str;
        while (end - last >= 2 && (last[0] || last[1])) last++;
        if (end - last < 2) break;
        if (type == 17 && width >= 21) {
            unsigned sz = smbios_u16(p + 12);
            if (sz) {
                MemoryDevice *d = &out[n++];
                d->bytes = sz == 0xffffu ? 0u : sz == 0x7fffu
                         ? (width >= 32 ? (uint64_t)(smbios_u32(p + 28) & 0x7fffffffu) << 20 : 0)
                         : (uint64_t)(sz & 0x7fffu) << ((sz & 0x8000u) ? 10 : 20);
                d->speed = width >= 34 ? smbios_u16(p + 32) : 0;
                if (d->speed == 0xffffu) d->speed = 0;
                memory_name(d->locator, str, last, p[16]);
                memory_name(d->vendor, str, last, width >= 24 ? p[23] : 0);
            }
        }
        p = last + 2;
    }
    return n;
}
#endif
