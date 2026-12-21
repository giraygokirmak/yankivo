/* Product-owned compatibility wrapper for ESP-SR's MFCC feature allocator.
 *
 * The prebuilt ESP-SR 2.6.2 speech-features code calls
 * heap_caps_aligned_alloc(..., MALLOC_CAP_SPIRAM) when the WakeNet9s MFCC
 * options request PSRAM-first buffers. On this PSRAM-less ESP32 that returns
 * NULL and esp_mel_filter_init() immediately dereferences it. Redirect only
 * SPIRAM-capability aligned allocations to internal 8-bit heap so the same
 * prebuilt WakeNet9s feature extractor can run with its existing buffers. */

#include "esp_heap_caps.h"

#include <stddef.h>
#include <stdint.h>

void *__real_heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps);

__attribute__((used, externally_visible, noinline))
void *__wrap_heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    if ((caps & MALLOC_CAP_SPIRAM) != 0U) {
        caps &= ~((uint32_t)MALLOC_CAP_SPIRAM);
        caps |= (uint32_t)MALLOC_CAP_INTERNAL | (uint32_t)MALLOC_CAP_8BIT;
    }
    return __real_heap_caps_aligned_alloc(alignment, size, caps);
}
