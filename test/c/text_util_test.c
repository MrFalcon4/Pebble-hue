// Host tests for text_copy_clean: fixed cases plus a seeded fuzz run.
#include "text_util.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int strict_utf8_ok(const char *s) {
  const uint8_t *p = (const uint8_t *)s;
  while (*p) {
    uint8_t c = *p;
    if (c < 0x20 || c == 0x7F) return 0;  // control bytes must have become spaces
    size_t len = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3
               : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
    if (!len) return 0;
    for (size_t i = 1; i < len; i++) if ((p[i] & 0xC0) != 0x80) return 0;
    if (len > 1) {
      uint32_t cp = c & (0xFF >> (len + 1));
      for (size_t i = 1; i < len; i++) cp = (cp << 6) | (p[i] & 0x3F);
      static const uint32_t min[5] = {0, 0, 0x80, 0x800, 0x10000};
      if (cp < min[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    }
    p += len;
  }
  return 1;
}

static uint32_t s_rng = 12345;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return s_rng; }

static void check(const char *src, size_t src_len, size_t size, const char *want) {
  char dst[64];
  memset(dst, 'X', sizeof(dst));
  size_t n = text_copy_clean(dst, size, src, src_len);
  if (strcmp(dst, want) != 0 || n != strlen(want)) {
    fprintf(stderr, "FAIL: got '%s' (%zu) want '%s'\n", dst, n, want);
    assert(0);
  }
  assert(dst[size] == 'X' || size == sizeof(dst));  // never writes past size
}

int main(void) {
  check("Kitchen", 8, 24, "Kitchen");
  check("Kitchen", 3, 24, "Kit");                       // stops at src_len without NUL
  check("a\tb\nc", 6, 24, "a b c");                     // control bytes become spaces
  check("Caf\xc3\xa9", 6, 24, "Caf\xc3\xa9");           // é kept
  check("Caf\xc3\xa9", 6, 5, "Caf");                    // é cut at the limit dropped whole
  check("\xf0\x9f\x92\xa1 on", 8, 24, "\xf0\x9f\x92\xa1 on");  // emoji kept
  check("\xf0\x9f\x92\xa1", 4, 4, "");                  // 4-byte char with 3 bytes of room
  check("\xff\xfe" "ab", 4, 24, "??ab");                // invalid bytes
  check("\xc3", 1, 24, "?");                            // truncated sequence
  check("\xed\xa0\x80", 3, 24, "???");                  // surrogate
  check("\xe0\x80\xaf", 3, 24, "???");                  // overlong
  check("\xf4\x90\x80\x80", 4, 24, "????");             // > U+10FFFF
  check("abc", 3, 1, "");
  check(NULL, 5, 8, "");
  char tiny = 'Z';
  assert(text_copy_clean(&tiny, 0, "abc", 3) == 0 && tiny == 'Z');

  // Fuzz: random byte strings, random limits. Output must be terminated,
  // in bounds, strict UTF-8 with no control bytes, and match the returned length.
  uint8_t src[96];
  char dst[48];
  for (int iter = 0; iter < 300000; iter++) {
    size_t len = rnd() % sizeof(src);
    int mode = rnd() % 3;
    for (size_t i = 0; i < len; i++) {
      uint32_t r = rnd();
      if (mode == 0) src[i] = (uint8_t)r;                              // pure garbage
      else if (mode == 1) src[i] = (uint8_t)(0x80 | (r & 0x7F));        // high bytes
      else src[i] = (r % 4) ? (uint8_t)(0x20 + r % 95) : (uint8_t)(0xC0 + (r >> 8) % 0x35);
    }
    size_t size = 1 + rnd() % sizeof(dst);
    memset(dst, 'X', sizeof(dst));
    size_t n = text_copy_clean(dst, size, (const char *)src, len);
    assert(n < size);
    assert(dst[n] == '\0');
    assert(strlen(dst) == n);
    for (size_t i = size; i < sizeof(dst); i++) assert(dst[i] == 'X');
    assert(strict_utf8_ok(dst));
  }
  printf("text_util: all tests passed (300000 fuzz cases)\n");
  return 0;
}
