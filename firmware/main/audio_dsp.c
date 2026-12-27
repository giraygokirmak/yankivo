#include "audio_dsp.h"

#include <limits.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#else
#define IRAM_ATTR
#define DRAM_ATTR
#endif

/* IN PRODUCTION CAPTURE PATH (audio_dsp_convert_slot_s32, called by
 * audio_product.c). 36-tap Q15 equiripple FIR: passband 0..4000 Hz, stopband
 * 8000..24000 Hz. DC-normalized to Q15 unity (Q15 sum is 32768). Reproduce
 * with tools/host-test/design_audio_dsp.py --check. Output aliasing after /3
 * is independently measured by test_audio_dsp.c using KISS FFT, not inferred
 * here.
 *
 * Scale contract: raw Voice HAT S32 input is signed PCM16 in bits 31:16
 * (pcm16 << 16). This filter is rescaled for that <<16 input alignment
 * instead of copying/shifting the capture block: one selected slot preserves
 * Q15 unity on raw S32 and uses one combined rounded /2^31 (half away from
 * zero) to S16; the stereo wrapper sums both branches and uses /2^32 (the
 * extra /2 is the legacy equal-weight stereo average). The 64-bit accumulator
 * worst case is 2 * AUDIO_DSP_INPUT_LIMIT * sum(abs(taps)) = 210,979,534,667,776
 * (far below INT64_MAX), and clipping prevents input wrap or accumulator
 * overflow. Low-bit placement is a fixed representation contract, not an
 * external S32 meaningful-bit calibration claim. */
static const DRAM_ATTR int16_t coefficients[AUDIO_DSP_TAPS] = {
    15, -29, -93, -156, -146, -7, 241, 471, 482, 129, -537, -1197,
    -1356, -568, 1278, 3813, 6267, 7777, 7777, 6267, 3813, 1278,
    -568, -1356, -1197, -537, 129, 482, 471, 241, -7, -146, -156,
    -93, -29, 15
};

_Static_assert(AUDIO_DSP_INPUT_LIMIT == (int32_t)(32767U << 16U),
               "Input limit must match the production S16-high-word range");

void audio_dsp_converter_init(audio_dsp_converter_t *converter)
{
    memset(converter, 0, sizeof *converter);
    /* Zero history has zero low bits, so the warm path starts cache-clean. */
    converter->low_zero_run = AUDIO_DSP_TAPS;
}

const int16_t *audio_dsp_coefficients(size_t *tap_count)
{
    if (tap_count != NULL) {
        *tap_count = AUDIO_DSP_TAPS;
    }
    return coefficients;
}

/* One shared FIR loop for the production single-slot path and the legacy
 * stereo host API. `second` is NULL for a single slot and points at the second
 * history ring only for the stereo wrapper. No input copy, temporary buffer,
 * allocation or second filter loop is used.
 *
 * Raw production input is signed PCM16 in bits 31:16 (pcm16 << 16), clipped
 * symmetrically to +/-AUDIO_DSP_INPUT_LIMIT. Split every clipped S32 x as
 * x = hi * 65536 + lo with signed hi = x >> 16 and lo = x & 0xFFFF. Production
 * input has lo == 0; hi is accumulated per slot in int32 (bound
 * 32767 * sum(abs(taps)) = 1,609,646,108 < INT32_MAX). Symmetric taps
 * (taps[k] == taps[35-k], asserted by tests) make 18 products per slot per
 * output from sample pairs. If any low fractional bits are present (arbitrary
 * S32 host input), the exact 64-bit low correction runs in the cold branch.
 * The combined 64-bit sum keeps the documented rounded /2^31 single-slot and
 * /2^32 legacy stereo average scale and saturates to int16.
 *
 * FIR taps are stored already paired for the symmetric 18-product loop:
 * group g holds taps[3g..3g+2] (indices 0..17). */
#if defined(__GNUC__) && !defined(__clang__)
/* Per-block hot path: keep the integer conversion loop at O2 in the otherwise
 * MinSizeRel product image so a 10 ms block stays within the CPU budget. */
__attribute__((optimize("O2")))
#endif
static IRAM_ATTR __attribute__((noinline)) int16_t fir_output(
    const int32_t *first, const int32_t *second, size_t write_position,
    int legacy_stereo, uint32_t low_any)
{
    enum { LO_BIAS = 1000000000 };
    int32_t sum_hi_first = 0;
    int32_t sum_hi_second = 0;
    /* Every third frame decimates, so write_position is one of 0,3,...,33.
     * The history is 12 three-sample groups. Symmetric taps pair group g with
     * group 11-g, giving 18 products; the switch gives each rotation constant
     * ring offsets so the hot path has no wrap branches or index arithmetic. */
#define WRAP36(x) ((x) < 0 ? (x) + 36 : (x) >= 36 ? (x) - 36 : (x))
#define PAIR(n_new, o_old, tap) do { \
        const int32_t c = coefficients[tap]; \
        sum_hi_first += ((first[WRAP36(n_new)] >> 16) + \
                         (first[WRAP36(o_old)] >> 16)) * c; \
        if (second != NULL) { \
            sum_hi_second += ((second[WRAP36(n_new)] >> 16) + \
                              (second[WRAP36(o_old)] >> 16)) * c; \
        } \
    } while (0)
#define GROUP_PAIR(newest, oldest, tap_base) do { \
        PAIR((newest) + 2, (oldest) + 0, (tap_base) + 0); \
        PAIR((newest) + 1, (oldest) + 1, (tap_base) + 1); \
        PAIR((newest) + 0, (oldest) + 2, (tap_base) + 2); \
    } while (0)
#define CASE36(pos, newest, oldest) \
    case (pos): \
        GROUP_PAIR((newest), (oldest), 0); \
        GROUP_PAIR((newest) - 3, (oldest) + 3, 3); \
        GROUP_PAIR((newest) - 6, (oldest) + 6, 6); \
        GROUP_PAIR((newest) - 9, (oldest) + 9, 9); \
        GROUP_PAIR((newest) - 12, (oldest) + 12, 12); \
        GROUP_PAIR((newest) - 15, (oldest) + 15, 15); \
        break
    switch (write_position) {
    CASE36(0, 33, 0);
    CASE36(3, 0, 3);
    CASE36(6, 3, 6);
    CASE36(9, 6, 9);
    CASE36(12, 9, 12);
    CASE36(15, 12, 15);
    CASE36(18, 15, 18);
    CASE36(21, 18, 21);
    CASE36(24, 21, 24);
    CASE36(27, 24, 27);
    CASE36(30, 27, 30);
    CASE36(33, 30, 33);
    default:
        break;
    }
#undef CASE36
#undef GROUP_PAIR
#undef PAIR
#undef WRAP36
    const size_t newest_index =
        write_position == 0U ? AUDIO_DSP_TAPS - 3U : write_position - 3U;
    const size_t oldest_index = write_position == 0U ? 0U : write_position;
    uint32_t sum_lo_first = LO_BIAS;
    uint32_t sum_lo_second = LO_BIAS;
    /* Raw production input is signed PCM16 in bits 31:16 (pcm16 << 16), so
     * the low 16 bits are zero for the block and its history and this exact
     * fractional pass is skipped (low_any == 0). Arbitrary S32 input keeps its
     * fractional bits here in the same symmetric pair order with uint32
     * modular accumulation and a final int64 lift. */
    if ((low_any & 0xFFFFU) != 0U) {
        const int16_t *low_taps = coefficients;
        size_t low_newest = newest_index;
        size_t low_oldest = oldest_index;
        for (size_t group = 0; group < AUDIO_DSP_TAPS / 6U; ++group) {
            const int32_t *first_new = first + low_newest;
            const int32_t *first_old = first + low_oldest;
            const int32_t tap0 = *low_taps++;
            const int32_t tap1 = *low_taps++;
            const int32_t tap2 = *low_taps++;
            sum_lo_first +=
                (uint32_t)(((first_new[2] & 0xFFFF) +
                            (first_old[0] & 0xFFFF)) * tap0) +
                (uint32_t)(((first_new[1] & 0xFFFF) +
                            (first_old[1] & 0xFFFF)) * tap1) +
                (uint32_t)(((first_new[0] & 0xFFFF) +
                            (first_old[2] & 0xFFFF)) * tap2);
            if (second != NULL) {
                const int32_t *second_new = second + low_newest;
                const int32_t *second_old = second + low_oldest;
                sum_lo_second +=
                    (uint32_t)(((second_new[2] & 0xFFFF) +
                                (second_old[0] & 0xFFFF)) * tap0) +
                    (uint32_t)(((second_new[1] & 0xFFFF) +
                                (second_old[1] & 0xFFFF)) * tap1) +
                    (uint32_t)(((second_new[0] & 0xFFFF) +
                                (second_old[2] & 0xFFFF)) * tap2);
            }
            low_newest = low_newest == 0U ? AUDIO_DSP_TAPS - 3U : low_newest - 3U;
            low_oldest = low_oldest + 3U == AUDIO_DSP_TAPS ? 0U : low_oldest + 3U;
        }
    }
    const int64_t sum_hi = (int64_t)sum_hi_first + (int64_t)sum_hi_second;
    int64_t sum_lo = (int64_t)sum_lo_first - LO_BIAS;
    if (second != NULL) sum_lo += (int64_t)sum_lo_second - LO_BIAS;
    const int64_t sum = (sum_hi << 16) + sum_lo;
    int64_t output;
    if (!legacy_stereo) {
        /* Q15 unity on raw S32, then rounded /2^16 to S16. Combined /2^31 with
         * half away from zero expressed as shifts (power-of-two divisor). */
        output = sum >= 0 ? (sum + (1LL << 30)) >> 31 :
                 -((-sum + (1LL << 30)) >> 31);
    } else {
        /* Legacy stereo equal-weight average: one extra /2. */
        output = sum >= 0 ? (sum + (1LL << 31)) >> 32 :
                 -((-sum + (1LL << 31)) >> 32);
    }
    return output > INT16_MAX ? INT16_MAX :
           output < INT16_MIN ? INT16_MIN : (int16_t)output;
}

static inline int32_t clip_input(int32_t sample)
{
    return sample > AUDIO_DSP_INPUT_LIMIT ? AUDIO_DSP_INPUT_LIMIT :
           sample < -AUDIO_DSP_INPUT_LIMIT ? -AUDIO_DSP_INPUT_LIMIT : sample;
}

static IRAM_ATTR __attribute__((noinline)) size_t convert_s32_impl(
    audio_dsp_converter_t *converter, const int32_t *interleaved, size_t stride,
    size_t slot, int32_t *second, size_t frame_count, int16_t *mono_s16)
{
    if (frame_count == 0) return 0;
    if (converter == NULL || interleaved == NULL || mono_s16 == NULL ||
        stride == 0 || slot >= stride) {
        return 0;
    }
    const int32_t *sample = interleaved + slot;
    int32_t *ring = converter->first;
    size_t position = converter->write_position;
    uint32_t phase = converter->decimation_phase;
    const int legacy_stereo = second != NULL ? 1 : 0;
    /* Low-bit cache: lower 16 bits are present iff some of the last
     * AUDIO_DSP_TAPS written frames had nonzero low bits. */
    uint32_t low_zero = converter->low_zero_run;
    if (low_zero > AUDIO_DSP_TAPS) low_zero = AUDIO_DSP_TAPS;
#define NOTE_LOW(bits) do { \
        if (((uint32_t)(bits) & 0xFFFFU) != 0U) { \
            low_zero = 0U; \
        } else if (low_zero < AUDIO_DSP_TAPS) { \
            ++low_zero; \
        } \
    } while (0)
    size_t frame = 0;
    size_t produced = 0;
    while (frame < frame_count && phase != 0U) {
        const int32_t clipped = clip_input(*sample);
        ring[position] = clipped;
        uint32_t low = (uint32_t)clipped;
        if (second != NULL) {
            const int32_t clipped_second = clip_input(sample[1]);
            second[position] = clipped_second;
            low |= (uint32_t)clipped_second;
        }
        NOTE_LOW(low);
        position = position + 1U == AUDIO_DSP_TAPS ? 0U : position + 1U;
        ++phase;
        if (phase == AUDIO_DSP_DECIMATION) {
            phase = 0U;
            mono_s16[produced++] = fir_output(ring, second, position,
                                              legacy_stereo,
                                              low_zero < AUDIO_DSP_TAPS);
        }
        sample += stride;
        ++frame;
    }
    const size_t groups = (frame_count - frame) / AUDIO_DSP_DECIMATION;
    if (second == NULL) {
        for (size_t group = 0; group < groups; ++group) {
            const int32_t c0 = clip_input(sample[0]);
            const int32_t c1 = clip_input(sample[stride]);
            const int32_t c2 = clip_input(sample[2U * stride]);
            uint32_t low = (uint32_t)c0 | (uint32_t)c1 | (uint32_t)c2;
            if ((low & 0xFFFFU) != 0U) low_zero = 0U;
            else low_zero = low_zero >= AUDIO_DSP_TAPS - AUDIO_DSP_DECIMATION
                ? AUDIO_DSP_TAPS : low_zero + AUDIO_DSP_DECIMATION;
            if (position <= AUDIO_DSP_TAPS - AUDIO_DSP_DECIMATION) {
                ring[position] = c0;
                ring[position + 1U] = c1;
                ring[position + 2U] = c2;
                position += 3U;
                if (position == AUDIO_DSP_TAPS) position = 0U;
            } else {
                ring[position] = c0;
                position = position + 1U == AUDIO_DSP_TAPS ? 0U : position + 1U;
                ring[position] = c1;
                position = position + 1U == AUDIO_DSP_TAPS ? 0U : position + 1U;
                ring[position] = c2;
                position = position + 1U == AUDIO_DSP_TAPS ? 0U : position + 1U;
            }
            sample += 3U * stride;
            mono_s16[produced++] = fir_output(ring, NULL, position, 0,
                                              low_zero < AUDIO_DSP_TAPS);
        }
    } else {
        for (size_t group = 0; group < groups; ++group) {
            for (size_t i = 0; i < AUDIO_DSP_DECIMATION; ++i) {
                const int32_t clipped = clip_input(sample[0]);
                const int32_t clipped_second = clip_input(sample[1]);
                ring[position] = clipped;
                second[position] = clipped_second;
                NOTE_LOW((uint32_t)clipped | (uint32_t)clipped_second);
                position = position + 1U == AUDIO_DSP_TAPS ? 0U : position + 1U;
                sample += 2U;
            }
            mono_s16[produced++] = fir_output(ring, second, position, 1,
                                              low_zero < AUDIO_DSP_TAPS);
        }
    }
    frame += groups * AUDIO_DSP_DECIMATION;
    while (frame < frame_count) {
        const int32_t clipped = clip_input(*sample);
        ring[position] = clipped;
        uint32_t low = (uint32_t)clipped;
        if (second != NULL) {
            const int32_t clipped_second = clip_input(sample[1]);
            second[position] = clipped_second;
            low |= (uint32_t)clipped_second;
        }
        NOTE_LOW(low);
        position = position + 1U == AUDIO_DSP_TAPS ? 0U : position + 1U;
        ++phase;
        if (phase == AUDIO_DSP_DECIMATION) {
            phase = 0U;
            mono_s16[produced++] = fir_output(ring, second, position,
                                              legacy_stereo,
                                              low_zero < AUDIO_DSP_TAPS);
        }
        sample += stride;
        ++frame;
    }
#undef NOTE_LOW
    converter->write_position = position;
    converter->decimation_phase = phase;
    converter->low_zero_run = low_zero;
    return produced;
}

size_t audio_dsp_convert_slot_s32(audio_dsp_converter_t *conv,
                                  const int32_t *interleaved, size_t stride,
                                  size_t slot, size_t frame_count,
                                  int16_t *mono_s16)
{
    return convert_s32_impl(conv, interleaved, stride, slot, NULL,
                            frame_count, mono_s16);
}

size_t audio_dsp_convert_stereo_s32(audio_dsp_converter_t *converter,
                                     const int32_t *interleaved_stereo,
                                     size_t frame_count, int16_t *mono_s16)
{
    return convert_s32_impl(converter, interleaved_stereo, 2U, 0U,
                            converter != NULL ? converter->second : NULL,
                            frame_count, mono_s16);
}

void audio_capture_ring_init(audio_capture_ring_t *ring, uint8_t *storage,
                              size_t capacity_bytes)
{
    memset(ring, 0, sizeof *ring);
    ring->storage = storage;
    ring->capacity_bytes = storage != NULL ? capacity_bytes : 0;
}

void audio_capture_ring_init_bytes(audio_capture_ring_t *ring,
                                    uint8_t *storage, size_t capacity_bytes)
{
    audio_capture_ring_init(ring, storage, capacity_bytes);
}

bool audio_capture_ring_push(audio_capture_ring_t *ring, const void *data,
                              size_t length_bytes)
{
    if (length_bytes == 0) {
        return true;
    }
    if (ring == NULL || data == NULL) {
        return false; /* an invalid input pointer is not a capacity loss */
    }
    if (ring->storage == NULL || ring->capacity_bytes == 0 ||
        ring->readable_bytes > ring->capacity_bytes ||
        ring->write_position >= ring->capacity_bytes ||
        length_bytes > ring->capacity_bytes - ring->readable_bytes) {
        ring->overrun = true;
        if (ring->truncated_writes != UINT32_MAX) {
            ring->truncated_writes++;
        }
        if (UINT64_MAX - ring->discarded_bytes >= length_bytes) {
            ring->discarded_bytes += length_bytes;
        } else {
            ring->discarded_bytes = UINT64_MAX;
        }
        return false;
    }
    if (ring->write_position + length_bytes <= ring->capacity_bytes) {
        memcpy(ring->storage + ring->write_position, data, length_bytes);
    } else {
        const size_t first = ring->capacity_bytes - ring->write_position;
        memcpy(ring->storage + ring->write_position, data, first);
        memcpy(ring->storage, (const uint8_t *)data + first, length_bytes - first);
    }
    ring->write_position = (ring->write_position + length_bytes) % ring->capacity_bytes;
    ring->readable_bytes += length_bytes;
    if (ring->readable_bytes > ring->high_water_bytes) {
        ring->high_water_bytes = ring->readable_bytes;
    }
    return true;
}

size_t audio_capture_ring_read(audio_capture_ring_t *ring, void *destination,
                                size_t maximum_bytes)
{
    if (maximum_bytes == 0) {
        return 0;
    }
    if (ring == NULL || destination == NULL || ring->storage == NULL ||
        ring->capacity_bytes == 0 || ring->readable_bytes > ring->capacity_bytes ||
        ring->read_position >= ring->capacity_bytes ||
        ring->write_position >= ring->capacity_bytes) {
        return 0;
    }
    if (maximum_bytes > ring->readable_bytes) {
        maximum_bytes = ring->readable_bytes;
    }
    if (maximum_bytes == 0) {
        return 0;
    }
    const size_t first = ring->capacity_bytes - ring->read_position < maximum_bytes ?
                          ring->capacity_bytes - ring->read_position : maximum_bytes;
    memcpy(destination, ring->storage + ring->read_position, first);
    memcpy((uint8_t *)destination + first, ring->storage, maximum_bytes - first);
    ring->read_position = (ring->read_position + maximum_bytes) % ring->capacity_bytes;
    ring->readable_bytes -= maximum_bytes;
    return maximum_bytes;
}

bool audio_capture_ring_overrun(const audio_capture_ring_t *ring)
{
    return ring != NULL && ring->overrun;
}

void audio_capture_ring_clear_flags(audio_capture_ring_t *ring)
{
    if (ring != NULL) {
        ring->overrun = false;
    }
}

void audio_vad_init(audio_vad_t *vad)
{
    memset(vad, 0, sizeof *vad);
    vad->state = AUDIO_VAD_ARMING;
}

void audio_vad_restart(audio_vad_t *vad)
{
    audio_vad_init(vad);
}

static void close_command(audio_vad_t *vad)
{
    vad->state = AUDIO_VAD_COOLDOWN;
    vad->cooldown_frames_remaining = AUDIO_DSP_VAD_COOLDOWN_FRAMES;
    vad->postroll_frames_remaining = AUDIO_DSP_VAD_POSTROLL_FRAMES;
}

void audio_vad_process_frame(audio_vad_t *vad, const int16_t *samples)
{
    uint64_t sum = 0;
    int32_t mean = 0;
    for (size_t index = 0; index < AUDIO_DSP_VAD_FRAME_SAMPLES; ++index) {
        mean += samples[index];
    }
    mean /= AUDIO_DSP_VAD_FRAME_SAMPLES;
    for (size_t index = 0; index < AUDIO_DSP_VAD_FRAME_SAMPLES; ++index) {
        const int32_t centred = samples[index] - mean;
        sum += (uint32_t)(centred * centred);
    }
    const uint32_t energy = (uint32_t)(sum / AUDIO_DSP_VAD_FRAME_SAMPLES);
    if (vad->state == AUDIO_VAD_COOLDOWN) {
        if (vad->postroll_frames_remaining != 0) {
            vad->last_frame_role = AUDIO_VAD_FRAME_POSTROLL;
            vad->postroll_frames_remaining--;
            if (vad->postroll_frames_remaining == 0) {
                vad->turn_ready = true;
            }
        } else {
            vad->last_frame_role = AUDIO_VAD_FRAME_DISCARD;
        }
        if (vad->cooldown_frames_remaining != 0) {
            vad->cooldown_frames_remaining--;
        }
        if (vad->cooldown_frames_remaining == 0) {
            vad->state = AUDIO_VAD_ARMING;
            vad->listening_frames = 0;
            vad->speech_frames = 0;
            vad->silence_frames = 0;
            vad->no_speech_cancelled = false;
            vad->noise_floor_squared = 0;
        }
        return;
    }
    const uint32_t noise = vad->noise_floor_squared;
    const uint64_t gated = (uint64_t)noise * 4;
    const bool above = energy > (gated > 10000 ?
                                (gated > UINT32_MAX ? UINT32_MAX : (uint32_t)gated) : 10000);
    if (vad->state == AUDIO_VAD_ARMING) {
        vad->last_frame_role = AUDIO_VAD_FRAME_DISCARD;
        vad->noise_floor_squared = vad->noise_floor_squared == 0 ? energy :
                                   (uint32_t)(((uint64_t)vad->noise_floor_squared * 127 + energy + 64) / 128);
        vad->listening_frames++;
        if (vad->listening_frames >= AUDIO_DSP_VAD_ARMING_FRAMES) {
            vad->state = AUDIO_VAD_LISTENING;
            vad->listening_frames = 0;
            vad->no_speech_cancelled = false;
        }
        return;
    }
    if (vad->state == AUDIO_VAD_LISTENING) {
        vad->last_frame_role = AUDIO_VAD_FRAME_PRE_ROLL;
        vad->listening_frames++;
        if (above) {
            vad->speech_frames++;
        } else {
            vad->speech_frames = 0;
            vad->noise_floor_squared = (uint32_t)(((uint64_t)noise * 255 + energy + 128) / 256);
        }
        if (vad->speech_frames >= AUDIO_DSP_VAD_SPEECH_START_FRAMES) {
            /* The 13th above-gate frame opens the command and is its frame 1,
             * so 600 command frames are exactly 12.0 s including that frame. */
            vad->state = AUDIO_VAD_CAPTURING;
            vad->maximum_command_reached = false;
            vad->last_frame_role = AUDIO_VAD_FRAME_COMMAND;
            vad->command_frames = 1;
            vad->command_elapsed_ms = 20;
            vad->silence_frames = 0;
        } else if (vad->listening_frames >= AUDIO_DSP_VAD_NO_SPEECH_FRAMES) {
            vad->no_speech_cancelled = true;
            vad->state = AUDIO_VAD_COOLDOWN;
            vad->cooldown_frames_remaining = AUDIO_DSP_VAD_COOLDOWN_FRAMES;
            vad->postroll_frames_remaining = 0;
        }
        return;
    }
    vad->last_frame_role = AUDIO_VAD_FRAME_COMMAND;
    vad->command_frames++;
    vad->command_elapsed_ms = vad->command_frames * 20U;
    vad->silence_frames = above ? 0 : (uint16_t)(vad->silence_frames + 1);
    if (vad->command_frames >= AUDIO_DSP_VAD_MAX_COMMAND_FRAMES) {
        vad->maximum_command_reached = true;
        close_command(vad);
    } else if (vad->silence_frames >= AUDIO_DSP_VAD_SILENCE_CLOSE_FRAMES) {
        close_command(vad);
    }
}

bool audio_vad_take_turn_ready(audio_vad_t *vad)
{
    const bool ready = vad->turn_ready;
    vad->turn_ready = false;
    return ready;
}

bool audio_vad_take_no_speech(audio_vad_t *vad)
{
    const bool cancelled = vad->no_speech_cancelled;
    vad->no_speech_cancelled = false;
    return cancelled;
}
