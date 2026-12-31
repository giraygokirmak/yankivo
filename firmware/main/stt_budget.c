#include "stt_budget.h"

size_t ykv_stt_budget_wav_bytes(size_t free_bytes)
{
    const uint64_t limit = ((uint64_t)free_bytes * YKV_STT_BUDGET_PERCENT) / 100U;
    if (limit < (uint64_t)(YKV_STT_WAV_HEADER_BYTES + YKV_STT_WAV_STEP_BYTES)) {
        return 0U;
    }
    const uint64_t pcm = (limit - YKV_STT_WAV_HEADER_BYTES) / YKV_STT_WAV_STEP_BYTES *
                         YKV_STT_WAV_STEP_BYTES;
    return (size_t)(YKV_STT_WAV_HEADER_BYTES + pcm);
}

unsigned ykv_stt_budget_ms(size_t wav_bytes)
{
    if (wav_bytes <= YKV_STT_WAV_HEADER_BYTES) return 0U;
    const size_t pcm = wav_bytes - YKV_STT_WAV_HEADER_BYTES;
    const size_t ms = pcm / 32U;
    if (ms > 3600000U) return 3600000U;
    return (unsigned)ms;
}
