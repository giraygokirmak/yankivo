#ifndef YANKIVO_STT_BUDGET_H
#define YANKIVO_STT_BUDGET_H

#include <stddef.h>
#include <stdint.h>

/* Live STT upload budget: at most 70% of the free heap sampled at the
 * session start, rounded down to a complete 16 kHz mono PCM16 WAV body
 * (44-byte header + n * 320-byte 10 ms blocks). The budget is an allowance,
 * never a preallocation: audio is streamed through the existing ring. */
#define YKV_STT_BUDGET_PERCENT 70U
#define YKV_STT_WAV_HEADER_BYTES 44U
#define YKV_STT_WAV_STEP_BYTES 320U

size_t ykv_stt_budget_wav_bytes(size_t free_bytes);
unsigned ykv_stt_budget_ms(size_t wav_bytes);

#endif
