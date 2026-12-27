#ifndef YANKIVO_AUDIO_DSP_H
#define YANKIVO_AUDIO_DSP_H

/* Production capture primitives plus retained H1b ring/VAD helpers. This does
 * not claim a physical microphone mapping, external S32 calibration or H1/H1b
 * acceptance; measured captured-stream evidence lives under docs/. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_DSP_INPUT_RATE 48000U
#define AUDIO_DSP_OUTPUT_RATE 16000U
#define AUDIO_DSP_DECIMATION 3U
#define AUDIO_DSP_TAPS 36U
/* Raw Voice HAT S32 input range accepted by the FIR: signed PCM16 placed in
 * the high word (pcm16 << 16), clipped symmetrically at +32767<<16. This is
 * the symmetric maximum of the production int16-high-word input; clipping
 * INT32_MIN to -limit changes only the lowest S16 code. */
#define AUDIO_DSP_INPUT_LIMIT ((int32_t)2147418112)
#define AUDIO_DSP_VAD_FRAME_SAMPLES 320U /* exactly 20 ms at 16 kHz */
#define AUDIO_DSP_VAD_ARMING_FRAMES 75U /* 1500 ms */
#define AUDIO_DSP_VAD_SPEECH_START_FRAMES 13U /* 260 ms pre-roll/start */
#define AUDIO_DSP_VAD_SILENCE_CLOSE_FRAMES 40U /* 800 ms */
#define AUDIO_DSP_VAD_NO_SPEECH_FRAMES 250U /* 5000 ms after arming */
#define AUDIO_DSP_VAD_MAX_COMMAND_FRAMES 600U /* 12000 ms after start */
#define AUDIO_DSP_VAD_POSTROLL_FRAMES 8U /* 160 ms */
#define AUDIO_DSP_VAD_COOLDOWN_FRAMES 25U /* 500 ms from close, overlapping post-roll */

typedef struct {
    int32_t first[AUDIO_DSP_TAPS];
    int32_t second[AUDIO_DSP_TAPS];
    uint32_t decimation_phase;
    size_t write_position;
    /* Consecutive most-recent frames (capped at AUDIO_DSP_TAPS) whose low 16
     * bits were all zero. 36 means every history entry has zero low bits, so
     * the exact fractional FIR branch is skipped; a nonzero low-bit sample
     * resets the count. */
    uint32_t low_zero_run;
} audio_dsp_converter_t; /* first+second arrays 288 B, total 296 B on ESP32 */

void audio_dsp_converter_init(audio_dsp_converter_t *converter);
/* Returned array has 36 entries. tap_count may be NULL when not needed. */
const int16_t *audio_dsp_coefficients(size_t *tap_count);
/* IN PRODUCTION CAPTURE PATH (audio_product.c): one initialized converter is
 * kept for the whole capture session and advanced once per 10 ms block.
 *
 * Scale contract (rescale for the production <<16 input alignment):
 *   input     raw Voice HAT S32 interleaved word, signed PCM16 in bits 31:16
 *             (pcm16 << 16); low fractional bits are retained;
 *             each selected slot is clipped to +/-AUDIO_DSP_INPUT_LIMIT;
 *   filter    36-tap Q15 symmetric FIR, coefficient sum 32768 (unity on raw);
 *   single    one selected slot only, no L+R sum: rounded /2^15 to raw scale,
 *             then rounded /2^16 to S16 (combined half-away-from-zero /2^31),
 *             saturated to int16;
 *   stereo    legacy host API sums both FIR branches and applies one extra
 *             rounded /2 (combined /2^32), i.e. equal-weight average to S16.
 * The low-bit placement is a fixed representation contract for this HAT,
 * not an external meaningful-bit calibration claim.
 *
 * Calls are serialized, not interrupt-safe. Reset only at acquisition start.
 * Interleaved frames need not contain a multiple of three: retain remainder
 * phase/history between calls and return output count, not an optional frame.
 * No output is written when count is zero; NULL is permitted only for zero
 * frame_count. Caller needs (phase + frame_count)/3 output samples (from a
 * reset phase zero, floor(frame_count/3) is sufficient). At most that many.
 * audio_dsp_convert_slot_s32() reads only interleaved[frame*stride + slot];
 * stride must be >= 1 and slot < stride. A converter carries one continuous
 * stream; use a fresh/initialized converter when changing the selected slot.
 */
size_t audio_dsp_convert_slot_s32(audio_dsp_converter_t *conv,
                                  const int32_t *interleaved, size_t stride,
                                  size_t slot, size_t frame_count,
                                  int16_t *mono_s16);
/* Existing stereo host API; thin wrapper over the same single FIR loop.
 * See the shared scale contract above: equal-weight average of both slots. */
size_t audio_dsp_convert_stereo_s32(audio_dsp_converter_t *converter,
                                    const int32_t *interleaved_stereo,
                                    size_t frame_count, int16_t *mono_s16);

typedef struct {
    uint8_t *storage;
    size_t capacity_bytes;
    size_t readable_bytes;
    size_t high_water_bytes;
    size_t read_position;
    size_t write_position;
    uint32_t truncated_writes;
    uint64_t discarded_bytes;
    bool overrun;
} audio_capture_ring_t;

void audio_capture_ring_init(audio_capture_ring_t *ring, uint8_t *storage,
                             size_t capacity_bytes);
void audio_capture_ring_init_bytes(audio_capture_ring_t *ring,
                                   uint8_t *storage, size_t capacity_bytes);
/* Whole-write atomic rejection: if the complete write does not fit, reject
 * all of it, retain the queued bytes and set visible loss metadata. This is
 * NOT lock-free/concurrent atomicity. All calls, including clear_flags, are
 * serialized at the eventual integration boundary; reads must not race writes.
 * Zero-length writes are harmless even for a zero-capacity/null ring. Invalid
 * source/destination pointers and corrupt ring invariants are rejected without
 * a phantom capacity loss. Loss counters saturate, never wrap. No oldest/newest
 * queued byte is silently overwritten. H1b turn integration
 * must still snapshot overrun/loss into its own result (YKV-AUD-006). */
bool audio_capture_ring_push(audio_capture_ring_t *ring, const void *data,
                             size_t length_bytes);
size_t audio_capture_ring_read(audio_capture_ring_t *ring, void *destination,
                               size_t maximum_bytes);
bool audio_capture_ring_overrun(const audio_capture_ring_t *ring);
/* Clear the visible latch without discarding queued bytes/loss totals. The
 * owning turn must snapshot these before an independent next-turn reset. */
void audio_capture_ring_clear_flags(audio_capture_ring_t *ring);

typedef enum {
    AUDIO_VAD_ARMING = 0,
    AUDIO_VAD_LISTENING,
    AUDIO_VAD_CAPTURING,
    AUDIO_VAD_COOLDOWN
} audio_vad_state_t;

typedef enum {
    AUDIO_VAD_FRAME_DISCARD = 0,
    AUDIO_VAD_FRAME_PRE_ROLL, /* consecutive above-gate run <=240 ms before command */
    AUDIO_VAD_FRAME_COMMAND,
    AUDIO_VAD_FRAME_POSTROLL
} audio_vad_frame_role_t;

typedef struct {
    uint32_t noise_floor_squared;
    uint32_t listening_frames;
    uint32_t command_elapsed_ms;
    uint16_t speech_frames;
    uint16_t silence_frames;
    uint16_t command_frames;
    uint16_t cooldown_frames_remaining;
    uint32_t postroll_frames_remaining;
    bool turn_ready;
    bool maximum_command_reached;
    bool no_speech_cancelled;
    audio_vad_state_t state;
    audio_vad_frame_role_t last_frame_role;
} audio_vad_t;

void audio_vad_init(audio_vad_t *vad);
void audio_vad_restart(audio_vad_t *vad);
/* Every call consumes exactly 320 mono S16 samples (20 ms), not a 10 ms block.
 * Serialized calls only, no AEC/NS/AGC. Fixed integer RMS/energy estimate:
 * gate energy > max(4 * adaptive quiet-ground estimate, 100^2). This
 * provisional noise gate has no physical VAD or speech acceptance claim.
 * Listening output retains at most 240 ms consecutive above-gate pre-roll.
 * Capture opens on its 13th above-gate frame, which is COMMAND frame 1 in the
 * same call; exactly 600 COMMAND frames give command_elapsed_ms=12000.
 * Retained preview includes these first 12 LISTENING frames plus the opener,
 * i.e. 260 ms; the reported command counter excludes only the 240 ms prefix.
 * No-speech is 5000 ms LISTENING after 1500 ms arming. Cooldown ends with
 * arming (1500 ms); close follows 40 below-gate frames or the maximum.
 * Consume eight POSTROLL frames, then turn_ready is set (not before). Cooldown
 * remaining is discard; it ends at 500 ms after close by entering ARMING, not
 * directly LISTENING. No-speech has no postroll and never sets turn_ready.
 * Maximum-command is reset on a new capture; no-speech on the next cycle;
 * turn_ready is a one-shot take() latch. Use take() APIs once per cycle. */
void audio_vad_process_frame(audio_vad_t *vad, const int16_t *samples);
bool audio_vad_take_turn_ready(audio_vad_t *vad);
bool audio_vad_take_no_speech(audio_vad_t *vad);

#ifdef __cplusplus
}
#endif

#endif
