#ifndef YANKIVO_MEMORY_PLAN_H
#define YANKIVO_MEMORY_PLAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Central memory policy for the ESP32-S3 N16R8 board (512 KiB internal SRAM,
 * 8 MiB octal PSRAM):
 *
 * - Internal RAM is reserved for DMA-visible buffers, task stacks that call
 *   NVS/flash APIs, interrupt/ISR data and small hot state. Flash operations
 *   disable the cache that maps PSRAM, so a task running on a PSRAM stack must
 *   never call NVS/flash code.
 * - Bulk CPU-only buffers (STT/TTS/text rings and HTTP payload buffers) are
 *   allocated PSRAM-first with an internal fallback. They never reserve RAM
 *   before use and are always released when their stage ends.
 * - Large long-lived static buffers use EXT_RAM_BSS_ATTR (PSRAM BSS) so the
 *   internal heap starts with enough contiguous space for the wake/AFE model
 *   and the STT capture/upload stacks.
 */
typedef enum {
    MEMORY_PLAN_PSRAM_PREFERRED = 0, /* PSRAM first, internal fallback */
    MEMORY_PLAN_INTERNAL_ONLY = 1,   /* DMA/stacks/NVS callers */
    MEMORY_PLAN_PSRAM_ONLY = 2,      /* caller reports psram flag/repairs */
} memory_plan_region_t;

void *memory_plan_alloc(size_t bytes, memory_plan_region_t region);
void *memory_plan_calloc(size_t count, size_t size, memory_plan_region_t region);
/* Grow/shrink an allocation made by memory_plan_alloc(); keeps the same
 * region policy and falls back to a fresh copy across regions. */
void *memory_plan_realloc(void *memory, size_t bytes, memory_plan_region_t region);

typedef struct {
    size_t internal_free;
    size_t internal_largest;
    size_t psram_free;
    size_t psram_largest;
    size_t total_free;
} memory_plan_stats_t;

void memory_plan_stats(memory_plan_stats_t *stats);
/* One-line MEM log with internal/PSRAM free and largest counters. */
void memory_plan_log(const char *stage);
/* True when the internal heap has a contiguous block for a task stack or
 * internal-only buffer of `bytes` plus allocator/sync headroom. */
bool memory_plan_internal_room_for(size_t bytes);

#endif
