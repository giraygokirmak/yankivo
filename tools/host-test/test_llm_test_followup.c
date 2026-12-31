/* HOST-UNIT shared start-of-speech policy. No microphone/speaker/provider I/O.
 * The capture callback and its main constants are the generated verbatim
 * production extraction; the minimal local contracts mirror the surrounding
 * capture structs. Completion ordering is additionally asserted by the extractor.
 */
#include "llm_test_config.h"
#include "cJSON.h"

#include "stt_test_support.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

#define AUDIO_PRODUCT_BLOCK_SAMPLES 160U
#define STT_RECORD_BYTES_PER_MS 32U
typedef struct {
    bool speech;
    float volume_dbfs;
    int trigger_channel;
} ykv_afe_frame_info_t;
#define STT_RECORD_LEVEL_FLOOR 130
#define STT_RECORD_PEAK_LEVEL 1500
#define STT_RECORD_END_LEVEL 90
#define STT_RECORD_NOISE_START 60
#define STT_RECORD_SPEECH_BLOCKS 5U
#define STT_RECORD_WARMUP_MS 150U
#define STT_RECORD_VOICED_MS 200U

typedef enum {
    STT_RECORD_END_NONE = 0,
    STT_RECORD_END_SILENCE,
    STT_RECORD_END_NO_SPEECH,
} stt_record_end_t;

typedef struct {
    bool followup;
    stt_ring_t ring;
    int64_t capture_call_us;
    int64_t first_block_us;
    unsigned captured;
    unsigned trimmed;
    unsigned dropped;
    unsigned active_ms;
    unsigned silence_ms;
    unsigned silence_limit_ms;
    unsigned no_speech_limit_ms;
    volatile unsigned active_blocks;
    int noise;
    int max_level;
    int peak;
    bool speech;
    stt_record_end_t ended;
    size_t budget_wav_bytes;
    size_t budget_pcm_bytes;
    volatile bool budget_exhausted;
} stt_capture_t;

typedef struct {
    volatile unsigned captured;
    volatile unsigned elapsed_ms;
    volatile unsigned dropped;
    volatile bool speech;
} stt_record_status_t;

static stt_record_status_t s_record;
static int64_t s_successful_playback_us;
static uint8_t s_ring_data[1200U * AUDIO_PRODUCT_BLOCK_SAMPLES * sizeof(int16_t)];
static SemaphoreHandle_t s_ring_lock;

static bool stt_ring_push(stt_ring_t *ring, const uint8_t *source, size_t length)
{
    if (ring->lock != s_ring_lock || length > sizeof(s_ring_data) - ring->used) {
        return false;
    }
    memcpy(s_ring_data + ring->used, source, length);
    ring->used += length;
    return true;
}

static int64_t esp_timer_get_time(void)
{
    return 1000000;
}

static void uart_bridge_logf(const char *format, ...)
{
    (void)format;
}

SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    return YKV_HOST_SEMAPHORE;
}

int xSemaphoreTake(SemaphoreHandle_t semaphore, unsigned ticks)
{
    (void)semaphore;
    (void)ticks;
    return 1;
}

int xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
    return 1;
}

void vSemaphoreDelete(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
    s_ring_lock = NULL;
}

#include "followup_timing.inc"

#ifndef STT_RECORD_NO_SPEECH_MS
#error "Extraction must supply the single production no-speech timeout"
#endif

static const char legacy[] =
    "{\"base_url\":\"https://api.example.com/v1\","
    "\"model_id\":\"whisper-1\",\"language\":\"tr\",\"headers\":["
    "{\"name\":\"Authorization\",\"value\":\"Bearer host-test-token\"}]}";

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                     \
            (void)fprintf(stderr, "follow-up policy failed at line %d\n",     \
                          __LINE__);                                            \
            goto cleanup;                                                       \
        }                                                                      \
    } while (false)

static void init_capture(stt_capture_t *ctx, bool followup, unsigned silence_ms)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->followup = followup;
    ctx->ring.lock = s_ring_lock;
    ctx->ring.used = 0U;
    ctx->noise = STT_RECORD_NOISE_START;
    ctx->silence_limit_ms = silence_ms;
    ctx->no_speech_limit_ms = STT_RECORD_NO_SPEECH_MS;
    memset(&s_record, 0, sizeof(s_record));
    (void)xSemaphoreTake(s_ring_lock, portMAX_DELAY);
    (void)xSemaphoreGive(s_ring_lock);
}

static bool run_blocks(stt_capture_t *ctx, int16_t value, unsigned count)
{
    int16_t samples[AUDIO_PRODUCT_BLOCK_SAMPLES];
    for (unsigned i = 0U; i < AUDIO_PRODUCT_BLOCK_SAMPLES; ++i) samples[i] = value;
    static const ykv_afe_frame_info_t no_afe_vad = {0};
    for (unsigned i = 0U; i < count; ++i) {
        if (!stt_record_block(samples, AUDIO_PRODUCT_BLOCK_SAMPLES,
                              &no_afe_vad, ctx)) return false;
    }
    return true;
}

int main(void)
{
    int result = 1;
    ykv_llm_test_config_t config;
    ykv_config_input_error_t error = {0};
    stt_capture_t ctx;
    char *backup = NULL;
    ykv_llm_test_defaults(&config);
    s_ring_lock = xSemaphoreCreateBinary();
    CHECK(s_ring_lock != NULL);

    for (unsigned initial = 0U; initial <= 1U; ++initial) {
        init_capture(&ctx, initial == 0U, 1000U);
        CHECK(ctx.no_speech_limit_ms == 6000U);
        CHECK(run_blocks(&ctx, 0, 599U));
        CHECK(!ctx.speech && ctx.ended == STT_RECORD_END_NONE);
        CHECK(ctx.captured == 5990U * STT_RECORD_BYTES_PER_MS);
        CHECK(!run_blocks(&ctx, 0, 1U));
        CHECK(ctx.ended == STT_RECORD_END_NO_SPEECH);
        CHECK(ctx.captured == 6000U * STT_RECORD_BYTES_PER_MS);
        CHECK(s_record.elapsed_ms == 6000U && !s_record.speech);
    }

    /* A full silent 6000 ms follow-up cannot overflow the 40 KiB ring: the
     * waiting reader trims only older leading silence to the 1152 ms pre-roll,
     * preserving the tail of the window and never signaling speech/upload. */
    {
        uint8_t bytes[STT_RECORD_RING_BYTES];
        stt_ring_t ring = {.data = bytes, .capacity = sizeof(bytes),
                           .head = 40000U, .tail = 40000U,
                           .used = STT_RECORD_RING_BYTES, .lock = s_ring_lock};
        const size_t discarded =
            stt_ring_trim(&ring, STT_RECORD_FOLLOWUP_PREROLL_BYTES);
        CHECK(discarded == STT_RECORD_RING_BYTES -
                                STT_RECORD_FOLLOWUP_PREROLL_BYTES);
        CHECK(ring.capacity == STT_RECORD_RING_BYTES);
        CHECK(ring.used == STT_RECORD_FOLLOWUP_PREROLL_BYTES);
        CHECK(ring.tail == (40000U + 4096U) % STT_RECORD_RING_BYTES);
        CHECK(ring.head == 40000U);
        CHECK((ring.tail + ring.used) % ring.capacity == ring.head);
    }
    /* Pre-roll keeps room for the current unconfirmed active run, so the
     * five-block speech gate cannot lose its onset to trimming. */
    {
        uint8_t bytes[STT_RECORD_RING_BYTES];
        const size_t pre_roll = STT_RECORD_FOLLOWUP_PREROLL_BYTES;
        const size_t block = AUDIO_PRODUCT_BLOCK_SAMPLES * sizeof(int16_t);
        const size_t pending = 4U;
        stt_ring_t ring = {.data = bytes, .capacity = sizeof(bytes),
                           .head = 32000U, .tail = 32000U,
                           .used = STT_RECORD_RING_BYTES, .lock = s_ring_lock};
        const size_t keep = pre_roll + pending * block;
        CHECK(stt_ring_trim(&ring, keep) == STT_RECORD_RING_BYTES - keep);
        CHECK(ring.used == keep);
        CHECK((ring.tail + ring.used) % ring.capacity == ring.head);
    }

    /* A natural 1000 ms pause after physical TTS completion no longer hits the
     * old 600 ms cut-off. Only accepted speech switches the upload gate on. */
    for (unsigned repeated = 0U; repeated < 3U; ++repeated) {
        /* No configuration field enters capture setup, on any repeated turn. */
        init_capture(&ctx, true, 1000U);
        CHECK(run_blocks(&ctx, 0, 100U));
        CHECK(!ctx.speech && ctx.captured == 32000U);
        CHECK(run_blocks(&ctx, 400, 25U));
        CHECK(ctx.speech);
        CHECK(!run_blocks(&ctx, 0, 100U));
        CHECK(ctx.ended == STT_RECORD_END_SILENCE);
        CHECK(ctx.silence_ms == 1000U);
        CHECK(ctx.active_ms >= STT_RECORD_VOICED_MS);
        CHECK(ctx.captured == (1000U + 250U + 1000U) * STT_RECORD_BYTES_PER_MS);
        CHECK(ctx.captured == (1000U + 250U + 1000U) * STT_RECORD_BYTES_PER_MS);
    }

    /* Speech already started: the shared no-speech timer must never truncate a
     * longer utterance at 6000 ms; the existing release rule closes later. */
    init_capture(&ctx, true, 1000U);
    CHECK(run_blocks(&ctx, 400, 700U));
    CHECK(ctx.speech && ctx.ended == STT_RECORD_END_NONE);
    CHECK(!run_blocks(&ctx, 0, 100U));
    CHECK(ctx.ended == STT_RECORD_END_SILENCE);
    CHECK(ctx.silence_ms == 1000U);
    CHECK(ctx.captured == 8000U * STT_RECORD_BYTES_PER_MS);

    ykv_llm_test_defaults(&config);
    const char removed_setting[] = "{\"followup_ms\":600}";
    CHECK(ykv_llm_test_apply_json(&config, legacy, strlen(legacy), false,
                                  &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(ykv_llm_test_apply_json(&config, removed_setting,
                                  strlen(removed_setting), false,
                                  &config, &error) != YKV_CONFIG_INPUT_OK);
    CHECK(strcmp(error.field, "unknown") == 0);

    const char old_record[] =
        "{\"base_url\":\"https://old.invalid/v1\",\"model_id\":\"old-model\","
        "\"language\":\"tr\",\"silence_ms\":1000,\"followup_ms\":15000,"
        "\"headers\":[{\"name\":\"Authorization\",\"value\":\"Bearer host-test-token\"}]}";
    CHECK(ykv_llm_test_apply_stored_json(&config, old_record, strlen(old_record),
                                         false, &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.silence_ms == 1000U);
    CHECK(strcmp(config.model_id, "old-model") == 0);
    CHECK(strcmp(config.base_url, "https://old.invalid/v1") == 0);
    char stored[YKV_LLM_TEST_JSON_MAX];
    CHECK(ykv_llm_test_encode_json(&config, stored, sizeof(stored)));
    CHECK(strstr(stored, "\"silence_ms\":1000") != NULL);
    CHECK(strstr(stored, "\"followup_ms\"") == NULL);
    CHECK(ykv_llm_test_apply_stored_json(&config, stored, strlen(stored), false,
                                         &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.silence_ms == 1000U);

    /* appcfg schema is untouched: stttest is an independent inner document.
     * Old backup payloads restore real fields without a new timeout knob. */
    const char appcfg[] =
        "{\"schema\":4,\"wifi\":{\"ssid\":\"host\",\"password\":\"password1\","
        "\"device_name\":\"yankivo\",\"allow_insecure_http\":false}}";
    const ykv_backup_parts_t parts = {
        .appcfg_json = appcfg, .appcfg_length = strlen(appcfg),
        .stttest_json = stored, .stttest_length = strlen(stored),
    };
    const size_t backup_size = ykv_backup_json_size(&parts);
    CHECK(backup_size > 0U && backup_size <= YKV_BACKUP_JSON_MAX);
    backup = (char *)malloc(backup_size);
    CHECK(backup != NULL);
    CHECK(ykv_backup_json(&parts, backup, backup_size));
    ykv_backup_document_t document;
    CHECK(ykv_backup_parse_json(backup, backup_size - 1U, &document, &error));
    CHECK(document.stttest_length == strlen(stored));
    CHECK(ykv_llm_test_apply_stored_json(&config, document.stttest,
                                         document.stttest_length, true,
                                         &config, &error) == YKV_CONFIG_INPUT_OK);
    CHECK(config.silence_ms == 1000U);
    result = 0;

cleanup:
    free(backup);
    ykv_llm_test_wipe(&config);
    if (s_ring_lock != NULL) vSemaphoreDelete(s_ring_lock);
    if (result == 0) {
        puts("Shared 6000 ms no-speech/delayed speech/silence/removed setting: PASS");
    }
    return result;
}
