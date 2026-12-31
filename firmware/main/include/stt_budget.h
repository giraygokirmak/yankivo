#ifndef YANKIVO_STT_BUDGET_H
#define YANKIVO_STT_BUDGET_H

#include <stddef.h>
#include <stdint.h>

/* STT session budget: 25% of the free heap sampled at the session start,
 * capped at 30 seconds of 16 kHz mono PCM16 (44-byte header + n * 320-byte
 * 10 ms blocks). The recording is streamed through the bounded ring, so this
 * budget is a session allowance, never a preallocation. The memory-plan
 * refactor lowered the former 70% live-heap ratio so long recordings never
 * compete with the TTS ring, wake/AFE model and HTTP buffers. */
#define YKV_STT_BUDGET_PERCENT 25U
#define YKV_STT_BUDGET_MAX_MS 30000U
#define YKV_STT_WAV_HEADER_BYTES 44U
#define YKV_STT_WAV_STEP_BYTES 320U

size_t ykv_stt_budget_wav_bytes(size_t free_bytes);
unsigned ykv_stt_budget_ms(size_t wav_bytes);

#endif
