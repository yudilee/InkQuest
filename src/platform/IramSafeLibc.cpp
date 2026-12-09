// IRAM-safe replacements for the handful of libc routines that the ESP-IDF
// flash driver calls while the flash cache is disabled.
//
// Why this file exists (measured, not guessed): the Arduino/prebuilt link line
// is `... -lc -lm -lstdc++ -lpthread -lnewlib -lgcc ...`. The toolchain's libc.a
// is searched before Espressif's prebuilt libnewlib.a, whose copies of memcpy,
// memmove, memcmp, strcmp, strncmp, strcpy and strncpy are the IRAM-resident
// ones (that is what `-u esp_libc_include_*_impl` is for).
//
// A story engine written in C++ references memcpy/strcmp directly from its own
// translation units. Those objects are linked before the libraries, so at the
// moment libc.a is scanned its flash-resident memcpy looks like the answer and
// is pulled in first. The prebuilt IRAM copies are then never used.
//
// The consequence is not subtle: the first flash operation at boot (reading the
// flash chip ID inside esp_flash_init, with the cache disabled) calls memcpy in
// flash, which raises a cache error (RISC-V mcause 25) and panics before
// app_main. Defining the routines here, in an object file that always wins over
// archive members, restores the IRAM placement the stock build has.
//
// Keep these implementations self-contained: they must run with the cache off,
// so no rodata lookups, no allocation, no logging.

#include <cstddef>
#include <cstdint>

#if !defined(SIMULATOR) && (defined(ESP32) || defined(ESP_PLATFORM) || defined(IDF_VER))

#include "esp_attr.h"

#define IRAM_LIBC_ATTR IRAM_ATTR __attribute__((optimize("no-tree-loop-distribute-patterns")))

namespace {
// Must live in IRAM itself: an out-of-line helper left in flash is just as fatal
// as the original bug (the flash driver calls memcpy with the cache disabled, so
// the first fetch of this function raises the same cache error).
IRAM_ATTR __attribute__((always_inline, optimize("no-tree-loop-distribute-patterns")))
static inline void copy_forward(unsigned char *dst, const unsigned char *src, std::size_t n) {
  // Only use 32-bit word transfers when dst and src share the same alignment mod 4.
  if (((reinterpret_cast<std::uintptr_t>(dst) ^ reinterpret_cast<std::uintptr_t>(src)) & 3u) == 0) {
    while (n && (reinterpret_cast<std::uintptr_t>(dst) & 3u)) {
      *dst++ = *src++;
      --n;
    }
    std::uint32_t *dw = reinterpret_cast<std::uint32_t *>(dst);
    const std::uint32_t *sw = reinterpret_cast<const std::uint32_t *>(src);
    while (n >= 4) {
      *dw++ = *sw++;
      n -= 4;
    }
    dst = reinterpret_cast<unsigned char *>(dw);
    src = reinterpret_cast<const unsigned char *>(sw);
  }
  while (n--) *dst++ = *src++;
}
}  // namespace

// The linker is told to redirect every reference to these routines here with
// `-Wl,--wrap=<name>` (see platformio.ini, env:default). Using --wrap instead of
// plain definitions keeps ESP-IDF's own newlib objects linkable: they still
// define the real symbols, we only intercept the call sites.
extern "C" {

IRAM_LIBC_ATTR void *__wrap_memcpy(void *dst, const void *src, std::size_t n) {
  copy_forward(static_cast<unsigned char *>(dst), static_cast<const unsigned char *>(src), n);
  return dst;
}

IRAM_LIBC_ATTR void *__wrap_memmove(void *dst, const void *src, std::size_t n) {
  auto *d = static_cast<unsigned char *>(dst);
  const auto *s = static_cast<const unsigned char *>(src);
  if (d == s || n == 0) return dst;
  if (d < s || d >= s + n) {
    copy_forward(d, s, n);
    return dst;
  }
  // Overlapping with dst above src: copy backwards.
  while (n--) d[n] = s[n];
  return dst;
}

IRAM_LIBC_ATTR int __wrap_memcmp(const void *a, const void *b, std::size_t n) {
  const auto *x = static_cast<const unsigned char *>(a);
  const auto *y = static_cast<const unsigned char *>(b);
  for (std::size_t i = 0; i < n; ++i) {
    if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
  }
  return 0;
}

IRAM_LIBC_ATTR int __wrap_strcmp(const char *a, const char *b) {
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return static_cast<unsigned char>(*a) - static_cast<unsigned char>(*b);
}

IRAM_LIBC_ATTR int __wrap_strncmp(const char *a, const char *b, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    const unsigned char ca = static_cast<unsigned char>(a[i]);
    const unsigned char cb = static_cast<unsigned char>(b[i]);
    if (ca != cb) return ca - cb;
    if (!ca) return 0;
  }
  return 0;
}

IRAM_LIBC_ATTR char *__wrap_strcpy(char *dst, const char *src) {
  char *out = dst;
  while ((*dst++ = *src++) != '\0') {
  }
  return out;
}

IRAM_LIBC_ATTR char *__wrap_strncpy(char *dst, const char *src, std::size_t n) {
  std::size_t i = 0;
  for (; i < n && src[i]; ++i) dst[i] = src[i];
  for (; i < n; ++i) dst[i] = '\0';
  return dst;
}

}  // extern "C"

#endif  // not the host simulator build
