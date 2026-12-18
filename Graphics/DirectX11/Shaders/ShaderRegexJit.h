#pragma once

#include <cstdint>

#include <pcre2.h>

// Matching and substituting that survive a JIT stack overflow.
// The default 32K JIT stack overflows on large shaders, which would read as "no match" and leave a shader that should be patched untouched.
// Each thread gets its own larger JIT stack (a JIT stack must not be shared between threads),
// and a call that still overflows is retried once with the interpreter, which has no such limit.
int shader_regex_match(const pcre2_code *code, PCRE2_SPTR subject, PCRE2_SIZE length,
		pcre2_match_data *match_data);

// output_length is the buffer capacity on entry, as for pcre2_substitute():
int shader_regex_substitute(const pcre2_code *code, PCRE2_SPTR subject, PCRE2_SIZE length, uint32_t options,
		pcre2_match_data *match_data, PCRE2_SPTR replacement, PCRE2_SIZE replacement_length,
		PCRE2_UCHAR *output, PCRE2_SIZE *output_length);
