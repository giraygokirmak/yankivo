#ifndef YANKIVO_LOG_RING_H
#define YANKIVO_LOG_RING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bounded in-memory mirror of the UART log lines for the optional Web UI log
 * panel. Logging never waits for a reader; old bytes are overwritten. */
void log_ring_init(void);
void log_ring_append(const char *line);
/* Copy bytes newer than *cursor (a monotonically increasing write sequence).
 * When *cursor is older than the retained window the oldest retained bytes are
 * returned and *truncated is set. *cursor is advanced past the returned bytes. */
size_t log_ring_read_since(uint64_t *cursor, char *output, size_t capacity,
                           bool *truncated);
uint64_t log_ring_oldest_seq(void);
uint64_t log_ring_total_seq(void);

#endif
