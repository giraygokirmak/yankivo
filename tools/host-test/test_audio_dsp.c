/* HOST-UNIT + synthetic development evidence only. No microphone origin,
 * S32 meaningful-bit alignment, speech intelligibility or H1/H1b acceptance. */
#include "audio_dsp.h"
#include "kiss_fftr.h"
#include "unity.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static const double PI = 3.14159265358979323846264338327950288;

static void run_coefficient_checks(void)
{
    size_t count = 0;
    const int16_t *taps = audio_dsp_coefficients(&count);
    int sum = 0;
    TEST_ASSERT_EQUAL_UINT32(36, count);
    TEST_ASSERT_EQUAL_INT16(15, taps[0]);
    TEST_ASSERT_EQUAL_INT16(15, taps[35]);
    for (size_t i = 0; i < count; ++i) {
        TEST_ASSERT_EQUAL_INT16(taps[i], taps[count - 1 - i]);
        sum += taps[i];
    }
    TEST_ASSERT_EQUAL_INT32(32768, sum); /* unity DC, not 54092/Q15 */
}

static void fill_sine(int32_t *input, size_t frames, int frequency, int slots)
{
    for (size_t n = 0; n < frames; ++n) {
        const double sample = sin(2.0 * PI * frequency * (double)n / 48000.0 + 0.3);
        const int32_t value = (int32_t)llround(sample * 0.75 * AUDIO_DSP_INPUT_LIMIT);
        input[2 * n] = (slots & 1) ? value : 0;
        input[2 * n + 1] = (slots & 2) ? value : 0;
    }
}

/* Independent reference for the shared FIR loop. `stereo` keeps the legacy
 * equal-weight L+R wrapper contract; otherwise only `slot` of `stride` is
 * read and the production /2^31 scale is used. */
static size_t reference_convert(const int32_t *input, size_t stride,
                                size_t slot, size_t frames, bool stereo,
                                int16_t *output)
{
    const int16_t *taps = audio_dsp_coefficients(NULL);
    int32_t a[36] = {0};
    int32_t b[36] = {0};
    size_t pos = 0;
    size_t count = 0;
    for (size_t n = 0; n < frames; ++n) {
        a[pos] = input[stride * n + slot] > AUDIO_DSP_INPUT_LIMIT ?
                 AUDIO_DSP_INPUT_LIMIT : input[stride * n + slot] < -AUDIO_DSP_INPUT_LIMIT ?
                 -AUDIO_DSP_INPUT_LIMIT : input[stride * n + slot];
        if (stereo) {
            b[pos] = input[2 * n + 1] > AUDIO_DSP_INPUT_LIMIT ? AUDIO_DSP_INPUT_LIMIT :
                     input[2 * n + 1] < -AUDIO_DSP_INPUT_LIMIT ? -AUDIO_DSP_INPUT_LIMIT :
                     input[2 * n + 1];
        }
        pos = (pos + 1) % 36;
        if ((n + 1) % 3 == 0) {
            int64_t sum = 0;
            for (size_t tap = 0; tap < 36; ++tap) {
                const size_t i = (pos + 36 - 1 - tap) % 36;
                sum += (int64_t)a[i] * taps[tap];
                if (stereo) sum += (int64_t)b[i] * taps[tap];
            }
            /* Reference spells out the rounded quotient explicitly. */
            const int64_t divisor = stereo ? (1LL << 32) : (1LL << 31);
            const int64_t half = divisor / 2;
            int64_t y = sum / divisor;
            const int64_t remainder = sum - y * divisor;
            if (remainder >= half) y++;
            if (remainder <= -half) y--;
            output[count++] = y > 32767 ? 32767 : y < -32768 ? -32768 : (int16_t)y;
        }
    }
    return count;
}

static size_t reference_convert_stereo(const int32_t *input,
                                       size_t frames, int16_t *output)
{
    return reference_convert(input, 2U, 0U, frames, true, output);
}

static void fill_constant(int32_t *input, size_t frames, int32_t slot0, int32_t slot1)
{
    for (size_t n = 0; n < frames; ++n) {
        input[2 * n] = slot0;
        input[2 * n + 1] = slot1;
    }
}

static void run_slot_contract_checks(void)
{
    /* Production input alignment: constant int16 high word. DC unity gives an
     * exact steady 1000 after the FIR's startup history (11 outputs here), and
     * the exact startup prefix is asserted too, not only the settled tail. */
    static const int16_t startup[11] = {
        -3, -13, 24, -25, -45, 500, 1045, 1025, 976, 1013, 1003
    };
    enum { N = 1000, PRODUCED = N / 3 };
    int32_t input[2 * N];
    int16_t actual[PRODUCED + 2];
    int16_t expected[PRODUCED];
    audio_dsp_converter_t converter;
    memset(actual, 0x5a, sizeof actual);
    fill_constant(input, N, 1000 << 16, 0);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(PRODUCED,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, N, actual));
    TEST_ASSERT_EQUAL_INT16_ARRAY(startup, actual, 11);
    for (size_t i = 11; i < PRODUCED; ++i) TEST_ASSERT_EQUAL_INT16(1000, actual[i]);
    TEST_ASSERT_EQUAL_INT16(0x5a5a, actual[PRODUCED]); /* no output overrun */

    /* Zero in, zero out, including partial final decimation phase. */
    memset(input, 0, sizeof input);
    memset(actual, 0x5a, sizeof actual);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(0,
        audio_dsp_convert_slot_s32(&converter, NULL, 2U, 0U, 0U, NULL));
    TEST_ASSERT_EQUAL_size_t(0,
        audio_dsp_convert_slot_s32(&converter, NULL, 0U, 0U, 0U, NULL));
    TEST_ASSERT_EQUAL_size_t(333,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, N, actual));
    TEST_ASSERT_EACH_EQUAL_INT16(0, actual, 333);
    TEST_ASSERT_EQUAL_INT16(0x5a5a, actual[333]);

    /* Slot discrimination: filter only the selected slot, never sum L+R. Put
     * a DC value in the unselected slot and confirm the selected result is
     * unchanged and exactly equals the independent single-slot reference. */
    fill_constant(input, N, 1000 << 16, 0);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(PRODUCED,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, N, actual));
    const size_t exp0 = reference_convert(input, 2U, 0U, N, false, expected);
    TEST_ASSERT_EQUAL_size_t(PRODUCED, exp0);
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, actual, PRODUCED);
    fill_constant(input, N, 1000 << 16, 20000 << 16);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(PRODUCED,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, N, actual));
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, actual, PRODUCED);
    fill_constant(input, N, 20000 << 16, 1000 << 16);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(PRODUCED,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 1U, N, actual));
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, actual, PRODUCED);
    /* The two single-slot paths are identical; no L+R cross contribution. */
    fill_constant(input, N, 3000 << 16, 3000 << 16);
    audio_dsp_converter_init(&converter);
    int16_t slot0[PRODUCED];
    int16_t slot1[PRODUCED];
    TEST_ASSERT_EQUAL_size_t(PRODUCED,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, N, slot0));
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(PRODUCED,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 1U, N, slot1));
    TEST_ASSERT_EQUAL_INT16_ARRAY(slot0, slot1, PRODUCED);
    TEST_ASSERT_EQUAL_INT16(3000, slot0[PRODUCED - 1]); /* not 6000 */

    /* 480-frame (10 ms production block) and 481-frame (phase residue)
     * length behavior and continuity over repeated blocks. The 480-frame
     * call must produce the historical 160 samples; the next 481-frame call
     * consumes one retained frame and produces floor((phase+481)/3)=160. */
    enum { BLOCK = 480, TOTAL = 2 * BLOCK + 481 };
    static int32_t long_input[2 * TOTAL];
    int16_t block_out[170];
    int16_t whole_out[TOTAL / 3 + 2];
    for (size_t n = 0; n < TOTAL; ++n) {
        long_input[2 * n] = (int32_t)llround(sin((double)n * 0.011) * 0.5 *
                                              AUDIO_DSP_INPUT_LIMIT);
        long_input[2 * n + 1] = (int32_t)llround(cos((double)n * 0.007) * 0.25 *
                                                  AUDIO_DSP_INPUT_LIMIT);
    }
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(160,
        audio_dsp_convert_slot_s32(&converter, long_input, 2U, 0U, BLOCK, block_out));
    TEST_ASSERT_EQUAL_UINT32(0U, converter.decimation_phase);
    /* 481-frame block: one decimation frame remains (phase 1) and output count
     * is 160, not 161. */
    TEST_ASSERT_EQUAL_size_t(160,
        audio_dsp_convert_slot_s32(&converter, long_input + 2U * BLOCK, 2U, 0U,
                                   481U, block_out));
    TEST_ASSERT_EQUAL_UINT32(1U, converter.decimation_phase);
    audio_dsp_converter_t whole;
    audio_dsp_converter_init(&whole);
    const size_t whole_count = audio_dsp_convert_slot_s32(
        &whole, long_input, 2U, 0U, TOTAL, whole_out);
    TEST_ASSERT_EQUAL_size_t(TOTAL / 3, whole_count);
    TEST_ASSERT_EQUAL_UINT32(1U, whole.decimation_phase);
    audio_dsp_converter_init(&converter);
    size_t at = 0U;
    at += audio_dsp_convert_slot_s32(&converter, long_input, 2U, 0U, BLOCK,
                                     block_out);
    TEST_ASSERT_EQUAL_size_t(160U, at);
    int16_t chunked[TOTAL / 3 + 2];
    memcpy(chunked, block_out, (size_t)at * sizeof chunked[0]);
    at += audio_dsp_convert_slot_s32(&converter, long_input + 2U * BLOCK, 2U, 0U,
                                     BLOCK, chunked + at);
    TEST_ASSERT_EQUAL_size_t(320U, at);
    at += audio_dsp_convert_slot_s32(&converter, long_input + 2U * (2U * BLOCK),
                                     2U, 0U, 481U, chunked + at);
    TEST_ASSERT_EQUAL_size_t(TOTAL / 3, at);
    TEST_ASSERT_EQUAL_UINT32(1U, converter.decimation_phase);
    TEST_ASSERT_EQUAL_size_t(TOTAL % AUDIO_DSP_TAPS, converter.write_position);
    TEST_ASSERT_EQUAL_INT16_ARRAY(whole_out, chunked, TOTAL / 3);

    /* Clipping above the input limit and full-range extremes never wraps or
     * overflows; both positive and negative saturate symmetrically. */
    fill_constant(input, 120, AUDIO_DSP_INPUT_LIMIT + 1, 0);
    audio_dsp_converter_init(&converter);
    int16_t over[40];
    TEST_ASSERT_EQUAL_size_t(40U,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, 120U, over));
    for (size_t i = 12; i < 40; ++i) TEST_ASSERT_EQUAL_INT16(32767, over[i]);
    fill_constant(input, 120, INT32_MAX, 0);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(40U,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, 120U, over));
    for (size_t i = 12; i < 40; ++i) TEST_ASSERT_EQUAL_INT16(32767, over[i]);
    fill_constant(input, 120, INT32_MIN, 0);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(40U,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, 120U, over));
    for (size_t i = 12; i < 40; ++i) {
        /* Symmetric clipping at -AUDIO_DSP_INPUT_LIMIT (-32767<<16). */
        TEST_ASSERT_EQUAL_INT16(-32767, over[i]);
    }
    /* Odd stride > 2 with slot 2 proves the API is not hard-coded to stereo. */
    int32_t three[3 * 120];
    for (size_t n = 0; n < 120; ++n) {
        three[3 * n] = 7000 << 16;
        three[3 * n + 1] = -(7000 << 16);
        three[3 * n + 2] = 1500 << 16;
    }
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(40U,
        audio_dsp_convert_slot_s32(&converter, three, 3U, 2U, 120U, over));
    TEST_ASSERT_EQUAL_INT16(1500, over[39]);
    /* Invalid arguments change no state and produce no output. */
    audio_dsp_converter_t untouched;
    audio_dsp_converter_init(&untouched);
    TEST_ASSERT_EQUAL_size_t(0U,
        audio_dsp_convert_slot_s32(&untouched, input, 2U, 2U, 3U, over));
    TEST_ASSERT_EQUAL_size_t(0U,
        audio_dsp_convert_slot_s32(&untouched, input, 0U, 0U, 3U, over));
    TEST_ASSERT_EQUAL_size_t(0U,
        audio_dsp_convert_slot_s32(&untouched, input, 2U, 0U, 3U, NULL));
    TEST_ASSERT_EQUAL_UINT32(0U, untouched.decimation_phase);
    TEST_ASSERT_EQUAL_size_t(0U, untouched.write_position);
}

static void run_converter_exact_checks(void)
{
    enum { N = 720 };
    int32_t input[2 * N];
    int16_t actual[N / 3 + 2];
    int16_t expected[N / 3];
    audio_dsp_converter_t converter;
    audio_dsp_converter_init(&converter);
    memset(input, 0, sizeof input);
    memset(expected, 0xa5, sizeof expected);
    memset(actual, 0x5a, sizeof actual);
    TEST_ASSERT_EQUAL_size_t(0, audio_dsp_convert_stereo_s32(&converter, NULL, 0, NULL));
    TEST_ASSERT_EQUAL_size_t(N / 3,
        audio_dsp_convert_stereo_s32(&converter, input, N, actual));
    TEST_ASSERT_EACH_EQUAL_INT16(0, actual, N / 3);
    TEST_ASSERT_EQUAL_INT16(0x5a5a, actual[N / 3]); /* no output overrun */

    fill_sine(input, N, 1000, 1); /* right-labelled slot only */
    const size_t expected_n = reference_convert_stereo(input, N, expected);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(expected_n,
        audio_dsp_convert_stereo_s32(&converter, input, N, actual));
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, actual, expected_n);
    int max_abs = 0;
    int clipped = 0;
    for (size_t n = 36; n < N / 3; ++n) {
        max_abs = abs(actual[n]) > max_abs ? abs(actual[n]) : max_abs;
        clipped += actual[n] == 32767 || actual[n] == -32768;
    }
    TEST_ASSERT_INT_WITHIN(160, 12250, max_abs); /* one-slot -12 dBFS approx */
    TEST_ASSERT_EQUAL_INT(0, clipped);

    fill_sine(input, N, 1000, 2); /* left-labelled slot only, independent path */
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(N / 3,
        audio_dsp_convert_stereo_s32(&converter, input, N, actual));
    fill_sine(input, N, 1000, 1);
    audio_dsp_converter_init(&converter);
    int16_t right[N / 3];
    audio_dsp_convert_stereo_s32(&converter, input, N, right);
    TEST_ASSERT_EQUAL_INT16_ARRAY(right, actual, N / 3);

    /* Synthetic representation check, not meaningful-bit alignment.
     * Two clipped S24 constant branches produce about full scale while one
     * branch produces half. This does not select or validate a raw PCM shift. */
    for (size_t n = 0; n < N; ++n) {
        input[2 * n] = input[2 * n + 1] = AUDIO_DSP_INPUT_LIMIT;
    }
    audio_dsp_converter_init(&converter);
    audio_dsp_convert_stereo_s32(&converter, input, N, actual);
    TEST_ASSERT_EQUAL_INT16(32767, actual[N / 3 - 1]);
    for (size_t n = 0; n < N; ++n) input[2 * n + 1] = 0;
    audio_dsp_converter_init(&converter);
    audio_dsp_convert_stereo_s32(&converter, input, N, actual);
    TEST_ASSERT_EQUAL_INT16(16384, actual[N / 3 - 1]);

    /* Exact block partition invariance, including a phase split at frame 2. */
    fill_sine(input, N, 1000, 3);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(N / 3,
        audio_dsp_convert_stereo_s32(&converter, input, N, actual));
    audio_dsp_converter_t split;
    audio_dsp_converter_init(&split);
    int16_t chunked[N / 3 + 2];
    size_t at = 0;
    at += audio_dsp_convert_stereo_s32(&split, input, 2, chunked + at);
    at += audio_dsp_convert_stereo_s32(&split, input + 2 * 2, N - 3, chunked + at);
    at += audio_dsp_convert_stereo_s32(&split, input + 2 * (N - 1), 1, chunked + at);
    TEST_ASSERT_EQUAL_size_t(N / 3, at);
    TEST_ASSERT_EQUAL_UINT32(0, split.decimation_phase);
    TEST_ASSERT_EQUAL_size_t(N % AUDIO_DSP_TAPS, split.write_position);
    TEST_ASSERT_EQUAL_INT16_ARRAY(actual, chunked, N / 3);

    /* Extreme clipping: both slots -full scale, then +full scale; independent
     * reference protects all FIR coefficients and the sign of each quotient. */
    for (size_t n = 0; n < N; ++n) {
        input[2 * n] = input[2 * n + 1] = (n & 1) ? INT32_MAX : INT32_MIN;
    }
    audio_dsp_converter_init(&converter);
    const size_t extreme_n = reference_convert_stereo(input, N, expected);
    TEST_ASSERT_EQUAL_size_t(extreme_n,
        audio_dsp_convert_stereo_s32(&converter, input, N, actual));
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, actual, extreme_n);
    for (size_t n = 0; n < extreme_n; ++n) {
        TEST_ASSERT_TRUE(actual[n] <= 32767 && actual[n] >= -32768);
    }
}

/* Low-bit cache regression: arbitrary S32 inputs with nonzero low 16 bits must
 * still take the exact 64-bit fractional FIR branch, including after long runs
 * of production-aligned (<<16) frames. Compared byte-exact with the reference. */
static void run_low_bit_cache_checks(void)
{
    enum { N = 720 };
    int32_t input[2 * N];
    int16_t actual[N / 3 + 2];
    int16_t expected[N / 3];
    audio_dsp_converter_t converter;
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_UINT32(36U, converter.low_zero_run);

    /* Nonzero low bits in the left slot (stereo) and selected slot. */
    for (size_t n = 0; n < N; ++n) {
        input[2 * n] = (int32_t)(((int) (n * 37 % 1000) - 500) << 16) + (int32_t)(n % 257) - 31;
        input[2 * n + 1] = (int32_t)(((int) (n * 53 % 1000) - 500) << 16) + 0x1234;
    }
    const size_t stereo_n = reference_convert_stereo(input, N, expected);
    TEST_ASSERT_EQUAL_size_t(N / 3, stereo_n);
    TEST_ASSERT_EQUAL_size_t(N / 3,
        audio_dsp_convert_stereo_s32(&converter, input, N, actual));
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, actual, N / 3);
    TEST_ASSERT_EQUAL_UINT32(0U, converter.low_zero_run);

    /* Single-slot path with fractional low bits matches its reference. */
    const size_t slot_n = reference_convert(input, 2U, 0U, N, false, expected);
    audio_dsp_converter_init(&converter);
    TEST_ASSERT_EQUAL_size_t(slot_n,
        audio_dsp_convert_slot_s32(&converter, input, 2U, 0U, N, actual));
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, actual, slot_n);

    /* Production-aligned frames warm the cache to 36; a fractional frame in
     * the middle of a stream forces the exact path, and chunked calls must
     * match one whole call exactly (cache continuity). */
    enum { TOTAL = 80 + 120 + 40 };
    static int32_t stream[2 * TOTAL];
    int16_t whole_out[TOTAL / 3 + 2];
    int16_t chunked_out[TOTAL / 3 + 2];
    for (size_t n = 0; n < TOTAL; ++n) {
        stream[2 * n] = 1000 << 16;
        stream[2 * n + 1] = 0;
    }
    stream[2 * 80] = (1000 << 16) + 7; /* fractional frame at block start */
    stream[2 * 120] = -(4000 << 16) - 13; /* and a second later one */
    audio_dsp_converter_t whole;
    audio_dsp_converter_init(&whole);
    const size_t whole_n = audio_dsp_convert_slot_s32(
        &whole, stream, 2U, 0U, TOTAL, whole_out);
    TEST_ASSERT_EQUAL_size_t(TOTAL / 3, whole_n);
    audio_dsp_converter_init(&converter);
    size_t at = 0U;
    at += audio_dsp_convert_slot_s32(&converter, stream, 2U, 0U, 80U,
                                     chunked_out + at);
    TEST_ASSERT_EQUAL_UINT32(36U, converter.low_zero_run);
    TEST_ASSERT_EQUAL_size_t(26U, at);
    at += audio_dsp_convert_slot_s32(&converter, stream + 2 * 80, 2U, 0U, 120U,
                                     chunked_out + at);
    /* The second fractional frame is 81 frames before the chunk end, so it has
     * already left the 36-frame history and the cache is clean again. */
    TEST_ASSERT_EQUAL_UINT32(36U, converter.low_zero_run);
    at += audio_dsp_convert_slot_s32(&converter, stream + 2 * 200, 2U, 0U, 40U,
                                     chunked_out + at);
    TEST_ASSERT_EQUAL_size_t(TOTAL / 3, at);
    TEST_ASSERT_EQUAL_UINT32(36U, converter.low_zero_run);
    TEST_ASSERT_EQUAL_INT16_ARRAY(whole_out, chunked_out, TOTAL / 3);
    /* Exact reference on the fractional prefix validates the cold branch. */
    const size_t ref_prefix_n = reference_convert(stream, 2U, 0U, 100U, false,
                                                  expected);
    TEST_ASSERT_EQUAL_size_t(33U, ref_prefix_n);
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, whole_out, ref_prefix_n);

    /* After 36 zero-low frames the fractional frame has left the FIR history,
     * so the cache returns to 36 even though the input had fractional bits. */
    for (size_t n = 0; n < TOTAL; ++n) {
        stream[2 * n] = 1000 << 16;
        stream[2 * n + 1] = 0;
    }
    audio_dsp_converter_init(&converter);
    stream[2 * 5] = (1000 << 16) + 7;
    int16_t out2[80];
    /* 20 frames after the fractional frame at index 5: still in history. */
    TEST_ASSERT_EQUAL_size_t(6U,
        audio_dsp_convert_slot_s32(&converter, stream, 2U, 0U, 20U, out2));
    TEST_ASSERT_EQUAL_UINT32(14U, converter.low_zero_run);
    /* 60 more zero-low frames push the fractional frame out of the history. */
    TEST_ASSERT_EQUAL_size_t(20U,
        audio_dsp_convert_slot_s32(&converter, stream + 2 * 20, 2U, 0U, 60U, out2));
    TEST_ASSERT_EQUAL_UINT32(36U, converter.low_zero_run);
    TEST_ASSERT_EQUAL_INT16(1000, out2[19]);
}

static float folded_frequency(int input_frequency)
{
    const int alias = input_frequency % (int)AUDIO_DSP_OUTPUT_RATE;
    return (float)(alias > 8000 ? (int)AUDIO_DSP_OUTPUT_RATE - alias : alias);
}

static void spectrum_for(int frequency, int slots, float *gain_out,
                         float *actual_frequency, float *other_db)
{
    enum { WARM = 720, FRACTION = 4800, HARMONIC = FRACTION / 3 };
    int32_t *input = calloc((size_t)(WARM + FRACTION) * 2, sizeof *input);
    int16_t *output = malloc((WARM + FRACTION) / 3 * sizeof *output);
    float *fft_input = malloc(HARMONIC * sizeof *fft_input);
    kiss_fft_cpx *spectrum = calloc(HARMONIC / 2 + 1, sizeof *spectrum);
    kiss_fftr_cfg config = kiss_fftr_alloc(HARMONIC, 0, NULL, NULL);
    TEST_ASSERT_NOT_NULL(input);
    TEST_ASSERT_NOT_NULL(output);
    TEST_ASSERT_NOT_NULL(fft_input);
    TEST_ASSERT_NOT_NULL(spectrum);
    TEST_ASSERT_NOT_NULL(config);
    fill_sine(input, WARM + FRACTION, frequency, slots);
    audio_dsp_converter_t converter;
    audio_dsp_converter_init(&converter);
    const size_t produced = audio_dsp_convert_stereo_s32(&converter, input,
                                                         WARM + FRACTION, output);
    TEST_ASSERT_EQUAL_size_t((WARM + FRACTION) / 3, produced);
    const int16_t *steady = output + WARM / 3;
    double mean = 0;
    for (size_t n = 0; n < HARMONIC; ++n) mean += steady[n];
    mean /= HARMONIC;
    /* 1600 samples / 16 kHz = 100 ms, 10 Hz per FFT bin. Test tones
     * align exactly with an integer bin; no spectral window is used. */
    enum { BIN_HZ = AUDIO_DSP_OUTPUT_RATE / HARMONIC };
    TEST_ASSERT_EQUAL_INT(10, BIN_HZ);
    for (size_t n = 0; n < HARMONIC; ++n) fft_input[n] = (float)(steady[n] - mean);
    kiss_fftr(config, fft_input, spectrum);
    const float expected_hz = frequency >= 8000 ? folded_frequency(frequency) : (float)frequency;
    const int expected_bin = (int)(expected_hz / BIN_HZ);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, expected_hz, (float)(expected_bin * BIN_HZ));
    const double expected_gain = slots == 3 ? 0.75 : 0.375;
    float maximum = 0;
    int largest = 0;
    double other = 0;
    for (int k = 0; k <= HARMONIC / 2; ++k) {
        const float v = hypotf(spectrum[k].r, spectrum[k].i) * 2 / HARMONIC;
        if (abs(k - expected_bin) > 3) other += (double)v * v;
        if (v > maximum) {
            maximum = v;
            largest = k;
        }
    }
    *actual_frequency = (float)(largest * BIN_HZ);
    const float target_amp = hypotf(spectrum[expected_bin].r,
                                    spectrum[expected_bin].i) * 2 / HARMONIC;
    const double expected_amplitude = expected_gain * 32768.0;
    *gain_out = 20.0f * log10f(target_amp / (float)expected_amplitude);
    *other_db = 10.0f * log10f((float)other /
                               (float)(expected_amplitude * expected_amplitude));
    printf("HOST-UNIT-FFT f_in=%d slots=%d f_out=%.0f gain=%.2f dB other_ref=%.1f dB\n",
           frequency, slots, *actual_frequency, *gain_out, *other_db);
    free(config);
    free(spectrum);
    free(fft_input);
    free(output);
    free(input);
}

static void run_spectral_checks(void)
{
    const int pass[] = {250, 1000, 2000, 4000};
    for (size_t i = 0; i < sizeof pass / sizeof pass[0]; ++i) {
        float gain, frequency, other;
        spectrum_for(pass[i], 3, &gain, &frequency, &other);
        TEST_ASSERT_FLOAT_WITHIN(0.3f, 0.0f, gain); /* two equal slots average */
        TEST_ASSERT_EQUAL_FLOAT((float)pass[i], frequency);
        TEST_ASSERT_LESS_THAN_FLOAT(-55.0f, other);
    }
    for (int slots = 1; slots <= 2; ++slots) {
        float gain, frequency, other;
        spectrum_for(1000, slots, &gain, &frequency, &other);
        TEST_ASSERT_FLOAT_WITHIN(0.3f, 0.0f, gain); /* same raw amplitude -> unity */
        /* It is -6.02 dB only versus the two-slot expected amplitude. */
        TEST_ASSERT_EQUAL_FLOAT(1000.0f, frequency);
        TEST_ASSERT_LESS_THAN_FLOAT(-55.0f, other);
    }
    const int stop[] = {8000, 9000, 12000, 17000, 20000, 22000};
    for (size_t i = 0; i < sizeof stop / sizeof stop[0]; ++i) {
        float gain, frequency, other;
        spectrum_for(stop[i], 3, &gain, &frequency, &other);
        const float expected = folded_frequency(stop[i]);
        TEST_ASSERT_EQUAL_FLOAT(expected, frequency); /* correct folded location */
        TEST_ASSERT_LESS_THAN_FLOAT(-55.0f, gain);
        TEST_ASSERT_GREATER_THAN_FLOAT(-85.0f, gain); /* above numerical noise */
        TEST_ASSERT_LESS_THAN_FLOAT(-55.0f, other);
    }
}

static void run_ring_checks(void)
{
    audio_capture_ring_t ring, zero, invalid, corrupt, saturated;
    uint8_t guarded[10];
    uint8_t storage[8], out[12];
    memset(out, 0xcc, sizeof out);
    memset(guarded, 0xa5, sizeof guarded);
    audio_capture_ring_init(&ring, storage, sizeof storage);
    audio_capture_ring_init_bytes(&zero, NULL, 0);
    audio_capture_ring_init_bytes(&invalid, storage, 0);
    TEST_ASSERT_EQUAL_size_t(0, zero.capacity_bytes);
    TEST_ASSERT_TRUE(audio_capture_ring_push(&ring, NULL, 0));
    TEST_ASSERT_TRUE(audio_capture_ring_push(&zero, NULL, 0));
    TEST_ASSERT_EQUAL_size_t(0, audio_capture_ring_read(&ring, NULL, 0));
    TEST_ASSERT_EQUAL_size_t(0, audio_capture_ring_read(&zero, NULL, 12));
    TEST_ASSERT_EQUAL_size_t(0, audio_capture_ring_read(&ring, NULL, 12));
    TEST_ASSERT_FALSE(audio_capture_ring_push(&zero, "x", 1));
    TEST_ASSERT_TRUE(zero.overrun);
    TEST_ASSERT_FALSE(audio_capture_ring_push(&invalid, "x", 1));
    TEST_ASSERT_EQUAL_UINT32(1, invalid.truncated_writes);
    TEST_ASSERT_TRUE(audio_capture_ring_push(&ring, "\x01\x02\x03", 3));
    TEST_ASSERT_TRUE(audio_capture_ring_push(&ring, "\x04\x05\x06\x07", 4));
    TEST_ASSERT_FALSE(audio_capture_ring_push(&ring, NULL, 2)); /* no phantom loss */
    TEST_ASSERT_FALSE(audio_capture_ring_push(NULL, "x", 1));
    TEST_ASSERT_EQUAL_UINT32(0, ring.truncated_writes);
    TEST_ASSERT_EQUAL_UINT64(0, ring.discarded_bytes);
    audio_capture_ring_clear_flags(NULL);
    TEST_ASSERT_FALSE(audio_capture_ring_push(&ring, "\x08\x09", 2));
    TEST_ASSERT_TRUE(audio_capture_ring_overrun(&ring));
    TEST_ASSERT_EQUAL_UINT32(1, ring.truncated_writes);
    TEST_ASSERT_EQUAL_UINT64(2, ring.discarded_bytes);
    TEST_ASSERT_EQUAL_size_t(7, ring.high_water_bytes);

    TEST_ASSERT_EQUAL_size_t(4, audio_capture_ring_read(&ring, out, 4));
    TEST_ASSERT_EQUAL_MEMORY("\x01\x02\x03\x04", out, 4);
    TEST_ASSERT_FALSE(audio_capture_ring_push(&ring, "\x08\x09\x0a\x0b\x0c\x0d", 6));
    TEST_ASSERT_EQUAL_UINT32(2, ring.truncated_writes);
    TEST_ASSERT_EQUAL_UINT64(8, ring.discarded_bytes);
    TEST_ASSERT_TRUE(audio_capture_ring_push(&ring, "\x08\x09\x0a\x0b", 4));
    /* This append wraps across storage end; old frame prefix is intact. */
    TEST_ASSERT_EQUAL_size_t(7, audio_capture_ring_read(&ring, out, sizeof out));
    TEST_ASSERT_EQUAL_MEMORY("\x05\x06\x07\x08\x09\x0a\x0b", out, 7);
    TEST_ASSERT_EQUAL_size_t(0, ring.readable_bytes);
    TEST_ASSERT_TRUE(ring.overrun); /* retention after empty read */
    audio_capture_ring_clear_flags(&ring);
    TEST_ASSERT_FALSE(ring.overrun);
    TEST_ASSERT_EQUAL_UINT32(2, ring.truncated_writes);
    TEST_ASSERT_EQUAL_UINT64(8, ring.discarded_bytes);

    audio_capture_ring_init(&ring, storage, sizeof storage);
    TEST_ASSERT_TRUE(audio_capture_ring_push(&ring, "abcdefgh", 8));
    TEST_ASSERT_EQUAL_size_t(8, ring.readable_bytes);
    TEST_ASSERT_FALSE(audio_capture_ring_push(&ring, "i", 1));
    TEST_ASSERT_TRUE(ring.overrun);
    TEST_ASSERT_EQUAL_size_t(1, ring.truncated_writes);
    TEST_ASSERT_EQUAL_size_t(8, audio_capture_ring_read(&ring, out, 8));
    TEST_ASSERT_EQUAL_MEMORY("abcdefgh", out, 8); /* exact capacity, then reject */
    TEST_ASSERT_EQUAL_size_t(0, audio_capture_ring_read(&ring, out, 12));

    /* Capacity zero with non-NULL storage must never enter memcpy/modulo. */
    audio_capture_ring_init(&ring, guarded + 1, 0);
    TEST_ASSERT_FALSE(audio_capture_ring_push(&ring, "x", 1));
    TEST_ASSERT_EQUAL_size_t(0, audio_capture_ring_read(&ring, guarded + 1, 1));
    TEST_ASSERT_EACH_EQUAL_UINT8(0xa5, guarded, sizeof guarded);
    audio_capture_ring_init(&ring, guarded + 1, 8);
    TEST_ASSERT_TRUE(audio_capture_ring_push(&ring, "abcdefgh", 8));
    TEST_ASSERT_EQUAL_size_t(8, audio_capture_ring_read(&ring, guarded + 1, 8));
    TEST_ASSERT_EQUAL_UINT8(0xa5, guarded[0]);
    TEST_ASSERT_EQUAL_UINT8(0xa5, guarded[9]);

    /* Disallow wrap-around bookkeeping and unvalidated external state. */
    audio_capture_ring_init(&corrupt, storage, sizeof storage);
    corrupt.readable_bytes = 9;
    TEST_ASSERT_FALSE(audio_capture_ring_push(&corrupt, "x", 1));
    TEST_ASSERT_EQUAL_UINT32(1, corrupt.truncated_writes);
    TEST_ASSERT_EQUAL_UINT64(1, corrupt.discarded_bytes);
    corrupt.read_position = 8;
    TEST_ASSERT_EQUAL_size_t(0, audio_capture_ring_read(&corrupt, out, 1));
    audio_capture_ring_init(&saturated, storage, sizeof storage);
    saturated.truncated_writes = UINT32_MAX;
    saturated.discarded_bytes = UINT64_MAX;
    TEST_ASSERT_TRUE(audio_capture_ring_push(&saturated, "abcdefgh", 8));
    TEST_ASSERT_FALSE(audio_capture_ring_push(&saturated, "i", 1));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, saturated.truncated_writes);
    TEST_ASSERT_EQUAL_UINT64(UINT64_MAX, saturated.discarded_bytes);
    TEST_ASSERT_EQUAL_size_t(8, audio_capture_ring_read(&saturated, out, 8));
    TEST_ASSERT_EQUAL_MEMORY("abcdefgh", out, 8);
}

static void silent(int16_t *frame) { memset(frame, 0, 320 * sizeof *frame); }
static void above(int16_t *frame)
{
    for (size_t i = 0; i < 320; ++i) frame[i] = i & 1 ? -5000 : 5000;
}
static void below(int16_t *frame)
{
    for (size_t i = 0; i < 320; ++i) frame[i] = i & 1 ? -90 : 90;
}
static void constant(int16_t *frame)
{
    for (size_t i = 0; i < 320; ++i) frame[i] = 15000; /* mean removal rejects DC */
}
static void arming(audio_vad_t *vad)
{
    int16_t frame[320];
    silent(frame);
    for (size_t i = 0; i < 75; ++i) {
        audio_vad_process_frame(vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_DISCARD, vad->last_frame_role);
    }
}
static void open_command(audio_vad_t *vad)
{
    int16_t frame[320];
    above(frame);
    for (size_t i = 0; i < 12; ++i) {
        audio_vad_process_frame(vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_PRE_ROLL, vad->last_frame_role);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_LISTENING, vad->state);
    }
    audio_vad_process_frame(vad, frame); /* 260ms: first COMMAND, not 280ms */
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_CAPTURING, vad->state);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_COMMAND, vad->last_frame_role);
    TEST_ASSERT_EQUAL_UINT16(1, vad->command_frames);
}
static void consume_postroll(audio_vad_t *vad)
{
    int16_t frame[320];
    silent(frame);
    for (size_t i = 0; i < 8; ++i) {
        TEST_ASSERT_FALSE(audio_vad_take_turn_ready(vad)); /* not too early */
        audio_vad_process_frame(vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_POSTROLL, vad->last_frame_role);
    }
    TEST_ASSERT_TRUE(audio_vad_take_turn_ready(vad)); /* post-roll consumed */
    TEST_ASSERT_FALSE(audio_vad_take_turn_ready(vad));
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_COOLDOWN, vad->state);
}
static void skip_cooldown(audio_vad_t *vad)
{
    int16_t frame[320];
    silent(frame);
    for (size_t i = 0; i < AUDIO_DSP_VAD_COOLDOWN_FRAMES -
                          AUDIO_DSP_VAD_POSTROLL_FRAMES - 1; ++i) {
        audio_vad_process_frame(vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_COOLDOWN, vad->state);
    }
    audio_vad_process_frame(vad, frame);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_ARMING, vad->state); /* 25*20 = 500ms */
    arming(vad);
}

static void run_vad_timing_checks(void)
{
    audio_vad_t vad;
    int16_t frame[320];
    silent(frame);
    audio_vad_init(&vad);
    for (size_t i = 0; i < 74; ++i) {
        audio_vad_process_frame(&vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_ARMING, vad.state);
    }
    audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_LISTENING, vad.state); /* 1500ms */
    for (size_t i = 0; i < 249; ++i) {
        audio_vad_process_frame(&vad, frame);
        TEST_ASSERT_FALSE(audio_vad_take_no_speech(&vad));
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_PRE_ROLL, vad.last_frame_role);
    }
    audio_vad_process_frame(&vad, frame); /* 5000ms listening */
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_COOLDOWN, vad.state);
    TEST_ASSERT_TRUE(audio_vad_take_no_speech(&vad));
    TEST_ASSERT_FALSE(audio_vad_take_no_speech(&vad));
    TEST_ASSERT_FALSE(audio_vad_take_turn_ready(&vad));
    audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_DISCARD, vad.last_frame_role);
    TEST_ASSERT_FALSE(audio_vad_take_turn_ready(&vad)); /* no fake postroll */
    for (size_t i = 0; i < 24; ++i) audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_ARMING, vad.state); /* 500ms after cancel */

    arming(&vad);
    open_command(&vad);
    silent(frame);
    for (size_t i = 0; i < 39; ++i) {
        audio_vad_process_frame(&vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_COMMAND, vad.last_frame_role);
    }
    TEST_ASSERT_EQUAL_UINT16(39, vad.silence_frames);
    audio_vad_process_frame(&vad, frame); /* 800ms close */
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_COOLDOWN, vad.state);
    TEST_ASSERT_TRUE(vad.turn_ready == false);
    consume_postroll(&vad); /* 160ms, ready only afterwards */
    for (size_t i = 0; i < 17; ++i) {
        audio_vad_process_frame(&vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_FRAME_DISCARD, vad.last_frame_role);
    }
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_ARMING, vad.state); /* still 500ms overall */

    arming(&vad);
    above(frame);
    for (size_t i = 0; i < 12; ++i) audio_vad_process_frame(&vad, frame);
    below(frame); /* break above-gate run, then prove a fresh 13-frame start */
    audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_LISTENING, vad.state);
    TEST_ASSERT_EQUAL_UINT16(0, vad.speech_frames);
    above(frame);
    open_command(&vad);
    silent(frame);
    for (size_t i = 0; i < 40; ++i) audio_vad_process_frame(&vad, frame);
    consume_postroll(&vad); /* second ordinary turn stays within limit */
    TEST_ASSERT_FALSE(vad.maximum_command_reached);
    TEST_ASSERT_FALSE(audio_vad_take_no_speech(&vad)); /* prior cancel does not leak */
    skip_cooldown(&vad);
}

static void run_vad_limit_checks(void)
{
    audio_vad_t vad;
    int16_t frame[320];
    audio_vad_init(&vad);
    arming(&vad);
    open_command(&vad);
    above(frame);
    for (size_t i = 1; i < 599; ++i) {
        audio_vad_process_frame(&vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_CAPTURING, vad.state);
    }
    TEST_ASSERT_EQUAL_UINT16(599, vad.command_frames);
    TEST_ASSERT_EQUAL_UINT32(11980, vad.command_elapsed_ms);
    TEST_ASSERT_FALSE(vad.maximum_command_reached);
    audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_UINT16(600, vad.command_frames);
    TEST_ASSERT_EQUAL_UINT32(12000, vad.command_elapsed_ms);
    TEST_ASSERT_TRUE(vad.maximum_command_reached);
    consume_postroll(&vad);
    skip_cooldown(&vad);
    open_command(&vad);
    TEST_ASSERT_FALSE(vad.maximum_command_reached);
    silent(frame);
    for (size_t i = 0; i < 40; ++i) audio_vad_process_frame(&vad, frame);
    consume_postroll(&vad);
    TEST_ASSERT_FALSE(vad.maximum_command_reached);
}

static void run_vad_energy_checks(void)
{
    audio_vad_t vad;
    int16_t frame[320];
    audio_vad_init(&vad);
    below(frame);
    for (size_t i = 0; i < 12; ++i) audio_vad_process_frame(&vad, frame);
    audio_vad_restart(&vad);
    arming(&vad);
    constant(frame); /* DC cannot fake voice after mean subtraction. */
    for (size_t i = 0; i < 20; ++i) {
        audio_vad_process_frame(&vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_LISTENING, vad.state);
        TEST_ASSERT_EQUAL_UINT16(0, vad.speech_frames);
    }
    below(frame);
    audio_vad_restart(&vad);
    arming(&vad);
    for (size_t i = 0; i < 12; ++i) audio_vad_process_frame(&vad, frame);
    above(frame);
    open_command(&vad);
    below(frame);
    for (size_t i = 0; i < 15; ++i) {
        audio_vad_process_frame(&vad, frame);
        TEST_ASSERT_EQUAL_INT(AUDIO_VAD_CAPTURING, vad.state);
    }
    above(frame);
    audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_UINT16(0, vad.silence_frames);
    below(frame);
    for (size_t i = 0; i < 39; ++i) audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_CAPTURING, vad.state);
    audio_vad_process_frame(&vad, frame);
    TEST_ASSERT_EQUAL_INT(AUDIO_VAD_COOLDOWN, vad.state);
}

int main(void)
{
    UnityBegin("test_audio_dsp.c");
    RUN_TEST(run_coefficient_checks);
    RUN_TEST(run_slot_contract_checks);
    RUN_TEST(run_converter_exact_checks);
    RUN_TEST(run_low_bit_cache_checks);
    RUN_TEST(run_spectral_checks);
    RUN_TEST(run_ring_checks);
    RUN_TEST(run_vad_timing_checks);
    RUN_TEST(run_vad_limit_checks);
    RUN_TEST(run_vad_energy_checks);
    return UNITY_END(); /* failures must reach CTest's exit status */
}
