#include "audio_dsp.h"

#include <limits.h>
#include <string.h>

/* 36-tap Q15 equiripple FIR: passband 0..4000 Hz, stopband 8000..24000 Hz.
 * DC-normalized to Q15 unity (Q15 sum is 32768). Reproduce with
 * tools/host-test/design_audio_dsp.py --check. Output aliasing after /3 is
 * independently measured by test_audio_dsp.c using KISS FFT, not inferred here. */
static const int16_t coefficients[AUDIO_DSP_TAPS] = {
    15, -29, -93, -156, -146, -7, 241, 471, 482, 129, -537, -1197,
    -1356, -568, 1278, 3813, 6267, 7777, 7777, 6267, 3813, 1278,
    -568, -1356, -1197, -537, 129, 482, 471, 241, -7, -146, -156,
    -93, -29, 15
};

void audio_dsp_converter_init(audio_dsp_converter_t *converter)
{
    memset(converter, 0, sizeof *converter);
}

const int16_t *audio_dsp_coefficients(size_t *tap_count)
{
    if (tap_count != NULL) {
        *tap_count = AUDIO_DSP_TAPS;
    }
    return coefficients;
}

size_t audio_dsp_convert_stereo_s32(audio_dsp_converter_t *converter,
                                     const int32_t *interleaved_stereo,
                                     size_t frame_count, int16_t *mono_s16)
{
    size_t produced = 0;
    if (frame_count == 0) {
        return 0;
    }
    for (size_t frame = 0; frame < frame_count; ++frame) {
        const int32_t first = interleaved_stereo[2 * frame];
        const int32_t second = interleaved_stereo[2 * frame + 1];
        const int32_t first_clipped = first > AUDIO_DSP_INPUT_LIMIT ? AUDIO_DSP_INPUT_LIMIT :
                                      first < -AUDIO_DSP_INPUT_LIMIT ? -AUDIO_DSP_INPUT_LIMIT : first;
        const int32_t second_clipped = second > AUDIO_DSP_INPUT_LIMIT ? AUDIO_DSP_INPUT_LIMIT :
                                       second < -AUDIO_DSP_INPUT_LIMIT ? -AUDIO_DSP_INPUT_LIMIT : second;
        converter->first[converter->write_position] = first_clipped;
        converter->second[converter->write_position] = second_clipped;
        converter->decimation_phase++;
        converter->write_position = (converter->write_position + 1) % AUDIO_DSP_TAPS;
        if (converter->decimation_phase == AUDIO_DSP_DECIMATION) {
            converter->decimation_phase = 0;
            int64_t sum = 0;
            for (size_t tap = 0; tap < AUDIO_DSP_TAPS; ++tap) {
                const size_t index = (converter->write_position + AUDIO_DSP_TAPS - 1 - tap) %
                                     AUDIO_DSP_TAPS;
                /* Each branch has every input frame; downmix after filtering.
                 * Full-scale two-channel sum <= 4.41e12, safely in int64. */
                sum += (int64_t)converter->first[index] * coefficients[tap];
                sum += (int64_t)converter->second[index] * coefficients[tap];
            }
            /* Half away from zero, twice. No negative-right-shift assumption.
             * Output scale is fixed representation scaling, not raw PCM proof. */
            const int64_t filtered = sum >= 0 ? (sum + (1LL << 15)) / (1LL << 16) :
                                     -((-sum + (1LL << 15)) / (1LL << 16));
            const int64_t output = filtered >= 0 ? (filtered + 128) / 256 :
                                   -((-filtered + 128) / 256);
            mono_s16[produced++] = output > INT16_MAX ? INT16_MAX :
                                   output < INT16_MIN ? INT16_MIN : (int16_t)output;
        }
    }
    return produced;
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
