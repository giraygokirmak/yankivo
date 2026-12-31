#include "log_ring.h"

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <stdio.h>
#include <string.h>

#define LOG_RING_BYTES (64U * 1024U)

static char *s_buffer;
static size_t s_capacity;
static size_t s_head;       /* next write position */
static size_t s_used;       /* retained bytes */
static uint64_t s_written;  /* total bytes ever appended (monotonic) */
static SemaphoreHandle_t s_lock;
static volatile bool s_ready;

void log_ring_init(void)
{
    if (s_ready) return;
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) return;
    s_buffer = (char *)heap_caps_malloc(LOG_RING_BYTES,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_buffer == NULL) {
        s_buffer = (char *)heap_caps_malloc(LOG_RING_BYTES, MALLOC_CAP_8BIT);
    }
    if (s_buffer == NULL) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        return;
    }
    s_capacity = LOG_RING_BYTES;
    s_ready = true;
}

void log_ring_append(const char *line)
{
    if (!s_ready || line == NULL) return;
    /* Never block the logging caller: if another producer currently owns the
     * short copy lock, drop this line instead of delaying audio/network work. */
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) return;
    char entry[288];
    const unsigned long uptime_ms = (unsigned long)(esp_timer_get_time() / 1000);
    size_t used = 0U;
    const int prefix = snprintf(entry, sizeof(entry), "[%lu] ", uptime_ms);
    if (prefix > 0 && (size_t)prefix < sizeof(entry)) used = (size_t)prefix;
    for (const char *p = line; *p != '\0' && used + 2U < sizeof(entry); ++p) {
        if (*p == '\r' || *p == '\n') continue;
        entry[used++] = *p;
    }
    entry[used++] = '\n';
    for (size_t i = 0U; i < used; ++i) {
        s_buffer[s_head] = entry[i];
        s_head = (s_head + 1U) % s_capacity;
    }
    s_used += used;
    if (s_used > s_capacity) s_used = s_capacity;
    s_written += used;
    (void)xSemaphoreGive(s_lock);
}

static size_t ring_copy(const char *buffer, size_t capacity, size_t start,
                        size_t available, char *output, size_t output_capacity)
{
    if (available > output_capacity) available = output_capacity;
    if (available == 0U) return 0U;
    const size_t first = capacity - start;
    const size_t part = available < first ? available : first;
    memcpy(output, buffer + start, part);
    if (available > part) memcpy(output + part, buffer, available - part);
    return available;
}

size_t log_ring_read_since(uint64_t *cursor, char *output, size_t capacity,
                           bool *truncated)
{
    if (truncated != NULL) *truncated = false;
    if (!s_ready || cursor == NULL || output == NULL || capacity == 0U) return 0U;
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) return 0U;
    const uint64_t oldest = s_written - s_used;
    uint64_t from = *cursor;
    if (from < oldest) {
        from = oldest;
        if (truncated != NULL) *truncated = true;
    }
    if (from > s_written) from = s_written;
    const size_t offset = (size_t)(from - oldest);
    size_t available = s_used > offset ? s_used - offset : 0U;
    const size_t start = (s_head + s_capacity - s_used + offset) % s_capacity;
    const size_t copied = ring_copy(s_buffer, s_capacity, start, available,
                                    output, capacity);
    *cursor = from + copied;
    (void)xSemaphoreGive(s_lock);
    return copied;
}

uint64_t log_ring_oldest_seq(void)
{
    if (!s_ready) return 0U;
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) return 0U;
    const uint64_t oldest = s_written - s_used;
    (void)xSemaphoreGive(s_lock);
    return oldest;
}

uint64_t log_ring_total_seq(void)
{
    if (!s_ready) return 0U;
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) return 0U;
    const uint64_t total = s_written;
    (void)xSemaphoreGive(s_lock);
    return total;
}
