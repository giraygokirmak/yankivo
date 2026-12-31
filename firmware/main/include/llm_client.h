#ifndef YANKIVO_LLM_CLIENT_H
#define YANKIVO_LLM_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "audio.h"
#include "app_config.h"
#include "llm_test_config.h"
#include "esp_err.h"

#define YKV_HTTP_RESPONSE_MAX (16U * 1024U)
#define YKV_STT_RESPONSE_MAX (8U * 1024U)
#define YKV_TTS_RESPONSE_MAX 196608U
#define YKV_TTS_DECODE_BUFFER_BYTES 1024U
/* Upload, streaming STT and browser-upload limits are live session budgets
 * (25% of free heap, capped at 30 s, see stt_budget.h); no compile-time WAV cap
 * remains. */

#ifndef YKV_TEXT_DELTA_FN_DEFINED
#define YKV_TEXT_DELTA_FN_DEFINED
typedef bool (*ykv_text_delta_fn)(const char *text, size_t length, void *ctx);
#endif
typedef struct ykv_llm_stream_request_s ykv_llm_stream_request_t;
typedef struct ykv_tts_stream_request_s ykv_tts_stream_request_t;
typedef struct ykv_stt_stream_s ykv_stt_stream_request_t;

esp_err_t ykv_direct_transcribe(const ykv_app_config_t *config,
                               const uint8_t *wav, size_t wav_length,
                               size_t max_wav_bytes,
                               char *text, size_t text_size);
esp_err_t ykv_direct_chat(const ykv_app_config_t *config,
                         const char *system_prompt, const char *text,
                         char *answer, size_t answer_size);
/* Local Voice HAT playback gain (percent, 100 = unity) is applied while the
 * streamed WAV is decoded into 48 kHz stereo 32-bit I2S frames. */
esp_err_t ykv_direct_speak(const ykv_app_config_t *config, const char *answer,
                           uint16_t playback_gain_percent,
                           esp_err_t (*start_playback)(void *ctx),
                           esp_err_t (*write_playback)(void *ctx, const uint8_t *data,
                                                       size_t length),
                           esp_err_t (*finish_playback)(void *ctx), void *ctx);

/* Portal test-panel call: OpenAI-compatible /chat/completions using the saved
 * test endpoint and its custom headers. status_out receives the upstream HTTP
 * status when headers were fetched. Never logs or returns header values.
 * allow_insecure_http is a legacy compatibility parameter and is ignored:
 * both http:// and https:// base URLs are accepted. */
esp_err_t ykv_llm_test_chat(const ykv_llm_test_config_t *config,
                            bool allow_insecure_http, const char *input,
                            char *answer, size_t answer_size, int *status_out);

/* TTS test-panel streaming call: POST {base_url}/audio/speech with
 * response_format:"pcm" and stream:true, and forward the incoming stream to
 * start()/write() without retaining the full audio in RAM. OpenAI raw PCM
 * (24 kHz mono PCM16 LE, audio/pcm) is wrapped in one synthetic unknown-length
 * WAV header; a WAV body from a provider that ignores stream:true is also
 * accepted. start() is invoked after a 2xx status and the first audio bytes are
 * available, so pre-start failures can still be reported as JSON. */
/* STT test-panel streaming call: POST a multipart/form-data body to
 * {base_url}/audio/transcriptions while reading the WAV bytes incrementally
 * from read_audio(), so the recording is never buffered on the device. The
 * callback returns up to capacity bytes in *received and false on transport
 * failure. status_out receives the upstream HTTP status once headers arrive. */
esp_err_t ykv_stt_test_transcribe(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes, size_t wav_length,
    bool (*read_audio)(void *ctx, uint8_t *buffer, size_t capacity,
                       size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out);

/* Streaming variant for a capture whose final length is unknown when the
 * request starts: the multipart body is chunked and the WAV header declares
 * 0xFFFFFFFF sizes. read_pcm() blocks for the next PCM block and returns false
 * when the capture has ended. pcm_bytes_out receives the streamed PCM length
 * even when the upstream call fails. */
esp_err_t ykv_stt_test_transcribe_stream(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes,
    bool (*read_pcm)(void *ctx, uint8_t *buffer, size_t capacity,
                     size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    size_t *pcm_bytes_out);

/* Delta-callback variants: the callback receives each newly appended
 * transcript/answer fragment before the provider stream ends. */
esp_err_t ykv_stt_test_transcribe_ex(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes, size_t wav_length,
    bool (*read_audio)(void *ctx, uint8_t *buffer, size_t capacity,
                       size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    ykv_text_delta_fn on_delta, void *delta_ctx);
esp_err_t ykv_stt_test_transcribe_stream_ex(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    size_t max_wav_bytes,
    bool (*read_pcm)(void *ctx, uint8_t *buffer, size_t capacity,
                     size_t *received),
    void *read_ctx, char *text, size_t text_size, int *status_out,
    size_t *pcm_bytes_out, ykv_text_delta_fn on_delta, void *delta_ctx);
esp_err_t ykv_llm_test_chat_ex(const ykv_llm_test_config_t *config,
                               bool allow_insecure_http, const char *input,
                               char *answer, size_t answer_size,
                               int *status_out, ykv_text_delta_fn on_delta,
                               void *delta_ctx);

esp_err_t ykv_tts_test_stream(
    const ykv_llm_test_config_t *config, bool allow_insecure_http,
    const char *input, int *status_out,
    esp_err_t (*start)(void *ctx),
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length),
    void *ctx);

/* Early pipeline streaming: the first STT SSE delta opens the LLM request
 * body (chunked stream:true), the first LLM SSE content delta opens the TTS
 * request body (stream:true SSE); the final JSON tail of each body is written
 * before that provider's response is read. */
ykv_stt_stream_request_t *ykv_stt_stream_begin(
    const ykv_llm_test_config_t *config, int *status_out);
void ykv_stt_stream_free(ykv_stt_stream_request_t *stream);
esp_err_t ykv_stt_stream_run(
    ykv_stt_stream_request_t *stream, const char *wav_bytes, size_t wav_length,
    char *text, size_t text_size, ykv_text_delta_fn on_delta, void *ctx);

ykv_llm_stream_request_t *ykv_llm_stream_begin(
    const ykv_llm_test_config_t *config, const char *transcript,
    int *status_out, ykv_text_delta_fn on_delta, void *ctx);
void ykv_llm_stream_free(ykv_llm_stream_request_t *stream);
esp_err_t ykv_llm_stream_text(ykv_llm_stream_request_t *stream,
                              const char *text, size_t length);
esp_err_t ykv_llm_stream_run(ykv_llm_stream_request_t *stream,
                             char *answer, size_t answer_size,
                             ykv_text_delta_fn on_delta, void *ctx);

ykv_tts_stream_request_t *ykv_tts_stream_begin(
    const ykv_llm_test_config_t *config, int *status_out,
    esp_err_t (*start)(void *ctx),
    esp_err_t (*write)(void *ctx, const uint8_t *data, size_t length),
    void *ctx);
void ykv_tts_stream_free(ykv_tts_stream_request_t *stream);
esp_err_t ykv_tts_stream_text(ykv_tts_stream_request_t *stream,
                              const char *text, size_t length);
esp_err_t ykv_tts_stream_run(ykv_tts_stream_request_t *stream);

esp_err_t ykv_pipeline_llm_tts_stream(
    const ykv_llm_test_config_t *llm_config,
    const ykv_tts_stream_request_t *tts_template,
    const char *transcript, char *answer, size_t answer_size,
    int *llm_status_out, ykv_text_delta_fn on_llm_delta, void *llm_ctx,
    ykv_tts_stream_request_t *tts_stream);

/* Optional cooperative cancellation hook for in-flight HTTP streams (used
 * when an AirPlay ANNOUNCE preempts an active turn). Checked between socket
 * reads; it must not block. */
void ykv_http_set_abort_check(bool (*check)(void));
#endif
