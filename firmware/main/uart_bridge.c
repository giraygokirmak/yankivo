#include "uart_bridge.h"
#include "log_ring.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "audio.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#if CONFIG_IDF_TARGET_ESP32S3
#include "driver/usb_serial_jtag.h"
#endif

#define COMMAND_BUFFER_SIZE 40
#define HEADER_BYTES 19
#define CRC_BYTES 4
#define RECORD_BANNER "LOG "
#define RECORD_SAMPLES 1
#define RECORD_RESULT 2
#define RECORD_TONE 3
#define RESULT_CAPTURE_DONE 1
#define RESULT_TONE_DONE 2
#define RESULT_LONG_DONE 3
#define LONG_COUNT AUDIO_LONG_RECORDS

static char s_command[COMMAND_BUFFER_SIZE];
static size_t s_command_len;
static bool s_diagnostics_enabled;
static bool s_uart_ready;
static bool s_busy;
static bool s_uart_failed;
#if CONFIG_IDF_TARGET_ESP32S3
static bool s_usj_ready;
#endif

/* UART0 uses the FIFO path. Bound FIFO-progress polling instead of using
 * uart_write_bytes() with its unbounded FIFO waits on an error path. */
static bool write_bounded(const void *data, size_t length)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t offset = 0;
    const int64_t deadline = esp_timer_get_time() + 300000;
    if (s_uart_failed) {
        return false;
    }
    while (offset < length) {
        if (esp_timer_get_time() >= deadline) {
            s_uart_failed = true;
            return false;
        }
        const int count = uart_tx_chars(UART_NUM_0, (const char *)(bytes + offset),
                                       (uint32_t)(length - offset));
        if (count < 0) {
            s_uart_failed = true;
            return false;
        }
        if (count == 0) {
            vTaskDelay(pdMS_TO_TICKS(1));
        } else {
            offset += (size_t)count;
        }
    }
    return true;
}

/* Sending the final byte into the FIFO is not the same as completing its
 * transmission. Treat both stages independently so a drain timeout cannot
 * disappear behind a successful write loop. Every failure latches writes off. */
static bool drain_bounded(TickType_t wait_ticks)
{
    if (s_uart_failed) {
        return false;
    }
    if (uart_wait_tx_done(UART_NUM_0, wait_ticks) != ESP_OK) {
        s_uart_failed = true;
        return false;
    }
    return true;
}

int yankivo_uart_vprintf(const char *format, va_list args)
{
    va_list copy;
    va_copy(copy, args);
    char text[256];
    vsnprintf(text, sizeof(text), format, copy);
    va_end(copy);
    uart_bridge_write_line(text);
    return 0;
}

#if CONFIG_IDF_TARGET_ESP32S3
/* Mirror the human-readable LOG lines to the USB-Serial/JTAG console (COM9)
 * so product logs are visible without the separate UART0 bridge at 1.5 Mbaud.
 * Best-effort and bounded: a disconnected host must never block a caller. */
static void usj_mirror_line(const char *line)
{
    if (!s_usj_ready || line == NULL) return;
    char out[230];
    size_t used = 0U;
    for (const char *p = line; *p != '\0' && used + 3U < sizeof(out); ++p) {
        if (*p == '\r' || *p == '\n') continue;
        out[used++] = *p;
    }
    out[used++] = '\r';
    out[used++] = '\n';
    (void)usb_serial_jtag_write_bytes(out, used, pdMS_TO_TICKS(20));
}
#endif

void uart_bridge_write_line(const char *line)
{
    log_ring_append(line);
#if CONFIG_IDF_TARGET_ESP32S3
    usj_mirror_line(line);
#endif
    if (!s_uart_ready) {
        return;
    }
    const char *continuation = line;
    while (*continuation != '\0') {
        char safe[220];
        const char *start = continuation;
        size_t length = 0;
        while (*continuation != '\0' && *continuation != '\r' && *continuation != '\n' &&
               length < sizeof(safe) - 1) {
            safe[length++] = *continuation++;
        }
        safe[length] = '\0';
        if (length > 0) {
            // The sync bytes can only occur in regulated binary records, never
            // in printable LOG text, even if a library log contains raw data.
            for (size_t i = 0; i + 4 <= length; ++i) {
                if (start[i] == 'Y' && start[i + 1] == 'K' && start[i + 2] == 'H' &&
                    (unsigned char)start[i + 3] == 1) {
                    safe[i] = 'X';
                }
            }
            if (!write_bounded(RECORD_BANNER, strlen(RECORD_BANNER)) ||
                !write_bounded(safe, length) || !drain_bounded(pdMS_TO_TICKS(200))) {
                return;
            }
        }
        if (*continuation == '\0') {
            if (line[0] == '\0' &&
                !write_bounded(RECORD_BANNER, strlen(RECORD_BANNER))) {
                return;
            }
            (void)write_bounded("\r\n", 2);
            (void)drain_bounded(pdMS_TO_TICKS(200));
            break;
        }
        while (*continuation == '\r' || *continuation == '\n') {
            ++continuation;
        }
    }
}

void uart_bridge_logf(const char *format, ...)
{
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    uart_bridge_write_line(line);
}

static uint32_t crc32_update(uint32_t crc, const void *data, size_t length)
{
    const uint8_t *bytes = (const uint8_t *)data;
    while (length-- > 0) {
        crc ^= *bytes++;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320U & (uint32_t) - (int32_t)(crc & 1));
        }
    }
    return crc;
}

static void put_u16(uint8_t *output, uint16_t value)
{
    output[0] = (uint8_t)value;
    output[1] = (uint8_t)(value >> 8);
}

static void put_u32(uint8_t *output, uint32_t value)
{
    output[0] = (uint8_t)value;
    output[1] = (uint8_t)(value >> 8);
    output[2] = (uint8_t)(value >> 16);
    output[3] = (uint8_t)(value >> 24);
}

static bool send_record(uint8_t type, uint32_t sequence, uint32_t timestamp,
                        const void *payload, uint16_t length)
{
    uint8_t header[HEADER_BYTES] = {'Y', 'K', 'H', 1};
    put_u16(header + 4, length + CRC_BYTES);
    header[6] = type;
    put_u32(header + 8, sequence);
    put_u32(header + 12, timestamp);
    put_u16(header + 16, length);
    uint32_t crc = crc32_update(0xffffffffU, header, sizeof(header));
    crc = ~crc32_update(crc, payload, length);
    uint8_t footer[CRC_BYTES];
    put_u32(footer, crc);
    if (!write_bounded(header, sizeof(header)) ||
        !write_bounded(payload, length) ||
        !write_bounded(footer, sizeof(footer))) {
        return false;
    }
    return drain_bounded(pdMS_TO_TICKS(3000));
}

bool uart_bridge_send_samples(uint32_t sequence, uint32_t timestamp,
                              const void *payload, uint16_t length)
{
    return send_record(RECORD_SAMPLES, sequence, timestamp, payload, length);
}

static void send_result(uint8_t outcome, uint32_t sequence, uint32_t value, esp_err_t err)
{
    uint8_t payload[12] = {outcome};
    put_u32(payload + 4, value);
    put_u32(payload + 8, (uint32_t)err);
    if (!send_record(RECORD_RESULT, sequence, (uint32_t)(esp_timer_get_time() / 1000),
                     payload, sizeof(payload))) {
        uart_bridge_logf("H1-I/O: failed to send terminal result");
    }
}

static void capture(void)
{
    const size_t count = audio_raw_capture_block_count();
    uart_bridge_logf("Capturing %u sequential 10 ms blocks; will transfer after capture", (unsigned)count);
    size_t captured = 0;
    esp_err_t err = audio_capture_raw(&captured);
    uint32_t transmitted = 0;
    if (captured > count) {
        err = ESP_ERR_INVALID_SIZE;
        captured = 0;
    } else if (err == ESP_OK && captured == count) {
        const uint8_t *raw = audio_raw_capture_buffer();
        const uint32_t *timestamps = audio_raw_capture_timestamps();
        for (; transmitted < captured; ++transmitted) {
            if (!send_record(RECORD_SAMPLES, transmitted, timestamps[transmitted],
                             raw + transmitted * AUDIO_RAW_BLOCK_BYTES, AUDIO_RAW_BLOCK_BYTES)) {
                err = ESP_FAIL;
                break;
            }
        }
    }
    if (err != ESP_OK) {
        uart_bridge_logf("H1-CAPTURE: error=%d acquired=%u transmitted=%u",
                         (int)err, (unsigned)captured, (unsigned)transmitted);
    }
    send_result(RESULT_CAPTURE_DONE, AUDIO_RAW_BLOCK_COUNT, transmitted, err);
}

static void capture_long(void)
{
    audio_long_capture_report_t report;
    uart_bridge_logf("H1-SPEAK: bounded one-second stereo capture begins now");
    const esp_err_t capture_err = audio_capture_stream(&report);
    esp_err_t err = capture_err;
    const uint32_t sent = report.acquired_count;
    uart_bridge_logf("H1-LONG: acquired=%u sent=%u rx_qovf=%u capture_ms=%u err=%u",
                     (unsigned)report.acquired_count, (unsigned)sent,
                     (unsigned)report.rx_queue_overflow_events,
                     (unsigned)report.capture_ms, (unsigned)err);
    send_result(RESULT_LONG_DONE, LONG_COUNT, sent, err);
}

static void tone(bool enable_amplifier)
{
    audio_tone_report_t report;
    (void)audio_play_tone(3000, enable_amplifier, &report);
    const uint32_t *words = (const uint32_t *)&report;
    uint8_t payload[64];
    for (size_t index = 0; index < 16; ++index) {
        put_u32(payload + index * sizeof(uint32_t), words[index]);
    }
    if (!send_record(RECORD_TONE, 0, (uint32_t)(esp_timer_get_time() / 1000),
                     payload, sizeof(payload))) {
        send_result(RESULT_TONE_DONE, 0, 0, ESP_FAIL);
    } else {
        send_result(RESULT_TONE_DONE, 0, report.dma_drain_complete, report.operation_result);
    }
}

static void command(const char *text)
{
    if (!s_diagnostics_enabled && strcmp(text, "STATUS") != 0) {
        uart_bridge_logf("Only STATUS is accepted in product mode; H1 audio commands are disabled");
    } else if (s_busy) {
        uart_bridge_logf("H1-BUSY: one diagnostic operation at a time");
    } else if (strcmp(text, "SEQUENCE 0") == 0 || strcmp(text, "SEQUENCE 1") == 0) {
        s_busy = true;
        const uint32_t slot = (uint32_t)(text[9] - '0');
        uart_bridge_logf("H1-SEQ: 1 kHz tone 1 s, then 5 s simultaneous stereo slot capture with amplifier OFF, then one 5 s selected-slot replay");
        audio_sequence_report_t report;
        (void)audio_sequence(slot, &report);
        uint8_t payload[64];
        const uint32_t *words = (const uint32_t *)&report.tone;
        for (size_t index = 0; index < 16; ++index) {
            put_u32(payload + index * sizeof(uint32_t), words[index]);
        }
        esp_err_t err = report.operation_result;
        if (!send_record(RECORD_TONE, 0, (uint32_t)(esp_timer_get_time() / 1000),
                         payload, sizeof(payload))) {
            err = ESP_FAIL;
        }
        if (report.capture_samples == AUDIO_SEQUENCE_SECONDS * AUDIO_SEQUENCE_RATE) {
            for (uint32_t block = 0; block < AUDIO_SEQUENCE_BLOCKS; ++block) {
                const uint8_t *data = audio_raw_capture_buffer() + block * AUDIO_SEQUENCE_BLOCK_BYTES;
                if (!uart_bridge_send_samples(block, (uint32_t)(esp_timer_get_time() / 1000),
                                              data, AUDIO_SEQUENCE_BLOCK_BYTES)) {
                    err = ESP_FAIL;
                    break;
                }
            }
        }
        send_result(6, slot, report.replay_blocks, err);
        s_busy = false;
    } else if (strcmp(text, "ECHO 0") == 0 || strcmp(text, "ECHO 1") == 0) {
        uart_bridge_logf("H1-ECHO: refused after acoustic feedback");
    } else if (strcmp(text, "STATUS") == 0) {
        uart_bridge_logf("STATUS audio_ready=%u tx_enabled=%u free_heap=%u largest_free=%u",
                         (unsigned)audio_is_ready(), (unsigned)audio_is_tx_enabled(),
                         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    } else if (!audio_is_ready()) {
        uart_bridge_logf("Audio is not ready; refusing an audio operation");
    } else if (strcmp(text, "CAPTURE RAW") == 0) {
        s_busy = true;
        capture();
        s_busy = false;
    } else if (strcmp(text, "CAPTURE STREAM") == 0) {
        s_busy = true;
        capture_long();
        s_busy = false;
    } else if (strcmp(text, "TONE 3") == 0 || strcmp(text, "TONEOFF 3") == 0) {
        const bool enable_amplifier = strcmp(text, "TONE 3") == 0;
        s_busy = true;
        uart_bridge_logf("Starting bounded 1 kHz tone; amplifier requested %s; paired RX is drained and discarded",
                         enable_amplifier ? "ON" : "OFF");
        tone(enable_amplifier);
        s_busy = false;
    } else {
        uart_bridge_logf("H1-CMD: only STATUS, CAPTURE RAW, CAPTURE STREAM, SEQUENCE 0/1, TONE 3 and TONEOFF 3 are valid");
    }
}

void uart_bridge_init(bool diagnostics_enabled)
{
    log_ring_init();
    s_diagnostics_enabled = diagnostics_enabled;
    const uart_config_t config = {
        .baud_rate = 1500000,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_param_config(UART_NUM_0, &config);
    if (err == ESP_OK) {
        err = uart_driver_install(UART_NUM_0, 2048, 0, 0, NULL, 0);
    }
    s_uart_ready = err == ESP_OK;
#if CONFIG_IDF_TARGET_ESP32S3
    {
        usb_serial_jtag_driver_config_t usj_config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        usj_config.tx_buffer_size = 1024;
        usj_config.rx_buffer_size = 256;
        s_usj_ready = usb_serial_jtag_driver_install(&usj_config) == ESP_OK;
    }
#endif
    esp_log_set_vprintf(yankivo_uart_vprintf);
    uart_bridge_logf(s_diagnostics_enabled
                         ? "H1 diagnostic UART enabled; commands use the shared audio lock"
                         : "Yankivo product UART: STATUS is read-only; H1 audio commands disabled");
    if (err != ESP_OK) {
        uart_bridge_logf("H1-UART: initialization failed");
    }
}

void uart_bridge_poll(void)
{
    if (!s_uart_ready) {
        return;
    }
    uint8_t input;
    while (uart_read_bytes(UART_NUM_0, &input, 1, 0) == 1) {
        if (input == '\r' || input == '\n') {
            if (s_command_len > 0) {
                s_command[s_command_len] = '\0';
                command(s_command);
                s_command_len = 0;
            }
        } else if (input >= 32 && input <= 126 && s_command_len < sizeof(s_command) - 1) {
            s_command[s_command_len++] = (char)input;
        } else if (input != '\r' && input != '\n') {
            s_command_len = 0;
            uart_bridge_logf("Discarded input after overflow/non-printable byte");
        }
    }
}
