#include "memory_plan.h"

#include "esp_heap_caps.h"
#include "uart_bridge.h"

#include <string.h>

#define MEMORY_PLAN_INTERNAL_HEADROOM 4096U

void *memory_plan_alloc(size_t bytes, memory_plan_region_t region)
{
    if (bytes == 0U) return NULL;
    if (region != MEMORY_PLAN_INTERNAL_ONLY) {
        void *memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (memory != NULL || region == MEMORY_PLAN_PSRAM_ONLY) return memory;
    }
    return heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void *memory_plan_calloc(size_t count, size_t size, memory_plan_region_t region)
{
    if (count == 0U || size == 0U) return NULL;
    if (size > SIZE_MAX / count) return NULL;
    void *memory = memory_plan_alloc(count * size, region);
    if (memory != NULL) memset(memory, 0, count * size);
    return memory;
}

void *memory_plan_realloc(void *memory, size_t bytes, memory_plan_region_t region)
{
    if (bytes == 0U) {
        heap_caps_free(memory);
        return NULL;
    }
    if (memory == NULL) return memory_plan_alloc(bytes, region);
    if (region != MEMORY_PLAN_INTERNAL_ONLY) {
        void *grown = heap_caps_realloc(memory, bytes,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (grown != NULL) return grown;
        if (region == MEMORY_PLAN_PSRAM_ONLY) return NULL;
    }
    return heap_caps_realloc(memory, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void memory_plan_stats(memory_plan_stats_t *stats)
{
    if (stats == NULL) return;
    memset(stats, 0, sizeof(*stats));
    stats->internal_free = heap_caps_get_free_size(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    stats->internal_largest = heap_caps_get_largest_free_block(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    stats->psram_free = heap_caps_get_free_size(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    stats->psram_largest = heap_caps_get_largest_free_block(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    stats->total_free = heap_caps_get_free_size(MALLOC_CAP_8BIT);
}

void memory_plan_log(const char *stage)
{
    memory_plan_stats_t stats;
    memory_plan_stats(&stats);
    uart_bridge_logf("MEM %s: internal_free=%lu internal_largest=%lu "
                     "psram_free=%lu psram_largest=%lu total_free=%lu",
                     stage != NULL ? stage : "state",
                     (unsigned long)stats.internal_free,
                     (unsigned long)stats.internal_largest,
                     (unsigned long)stats.psram_free,
                     (unsigned long)stats.psram_largest,
                     (unsigned long)stats.total_free);
}

bool memory_plan_internal_room_for(size_t bytes)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >=
           bytes + MEMORY_PLAN_INTERNAL_HEADROOM;
}
