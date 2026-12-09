#pragma once
// Host-only shim for building the CrossInk simulator on glibc < 2.38.
//
// The firmware uses strlcpy/strlcat, which exist in ESP-IDF's newlib and in
// glibc >= 2.38, but not in older glibc. The simulator env force-includes this
// header (-include), so nothing is added to the device build and no upstream
// source is patched.

#if !defined(ESP_PLATFORM) && !defined(__APPLE__)

#include <stddef.h>
#include <string.h>

#if defined(__GLIBC__) && (__GLIBC__ < 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ < 38))

static inline size_t strlcpy(char* dst, const char* src, size_t size) {
  size_t len = strlen(src);
  if (size != 0) {
    size_t copy = len < size - 1 ? len : size - 1;
    memcpy(dst, src, copy);
    dst[copy] = '\0';
  }
  return len;
}

static inline size_t strlcat(char* dst, const char* src, size_t size) {
  size_t dlen = strnlen(dst, size);
  if (dlen == size) return size + strlen(src);
  return dlen + strlcpy(dst + dlen, src, size - dlen);
}

#endif  // glibc < 2.38
#endif  // host only
