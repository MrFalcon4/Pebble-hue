#include "text_util.h"
#include <stdint.h>

// Length of a valid UTF-8 sequence starting at s[0] (n bytes available), or 0.
static size_t utf8_seq(const uint8_t *s, size_t n) {
  uint8_t c = s[0];
  size_t len;
  if (c < 0x80) return 1;
  else if (c >= 0xC2 && c <= 0xDF) len = 2;
  else if (c >= 0xE0 && c <= 0xEF) len = 3;
  else if (c >= 0xF0 && c <= 0xF4) len = 4;
  else return 0;
  if (n < len) return 0;
  // Reject overlong forms, UTF-16 surrogates and code points above U+10FFFF.
  uint8_t c1 = s[1];
  if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 > 0x9F) || (c == 0xF0 && c1 < 0x90) ||
      (c == 0xF4 && c1 > 0x8F)) {
    return 0;
  }
  for (size_t i = 1; i < len; i++) {
    if ((s[i] & 0xC0) != 0x80) return 0;
  }
  return len;
}

size_t text_copy_clean(char *dst, size_t size, const char *src, size_t src_len) {
  if (!dst || size == 0) return 0;
  size_t out = 0;
  if (src) {
    const uint8_t *s = (const uint8_t *)src;
    size_t n = 0;
    while (n < src_len && s[n] != 0) n++;
    size_t i = 0;
    while (i < n) {
      size_t len = utf8_seq(s + i, n - i);
      if (len == 0) {                  // malformed byte
        if (out + 1 > size - 1) break;
        dst[out++] = '?';
        i++;
        continue;
      }
      if (out + len > size - 1) break; // would not fit: drop it whole
      if (len == 1) {
        uint8_t c = s[i];
        dst[out++] = (c < 0x20 || c == 0x7F) ? ' ' : (char)c;
      } else {
        for (size_t k = 0; k < len; k++) dst[out++] = (char)s[i + k];
      }
      i += len;
    }
  }
  dst[out] = '\0';
  return out;
}
