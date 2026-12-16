#ifndef YANKIVO_UART_BRIDGE_H
#define YANKIVO_UART_BRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>

int yankivo_uart_vprintf(const char *format, va_list args);
void uart_bridge_init(bool diagnostics_enabled);
void uart_bridge_poll(void);
void uart_bridge_write_line(const char *line);
void uart_bridge_logf(const char *format, ...);
/* Type-1 sample framing is unchanged; variable-length payloads carry their
 * own format/length metadata. Only the synchronous capture task calls this. */
bool uart_bridge_send_samples(uint32_t sequence, uint32_t timestamp,
                              const void *payload, uint16_t length);
bool uart_bridge_send_long_report(uint32_t acquired, uint32_t sent,
                                  uint32_t rx_overflow, uint32_t elapsed_ms);

#endif
