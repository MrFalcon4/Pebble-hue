// Bounded text copy used for every string from the phone. Pure C (no
// pebble.h) so test/c fuzzes it on the host under ASan/UBSan.
#pragma once
#include <stddef.h>

// Copies at most size-1 bytes of src (src_len bytes available, may lack a NUL)
// into dst and NUL-terminates. Stops at the first NUL. Control bytes become
// spaces; malformed UTF-8 bytes become '?'; a character cut by the limit is
// dropped whole. Returns the number of bytes written (excluding NUL).
size_t text_copy_clean(char *dst, size_t size, const char *src, size_t src_len);
