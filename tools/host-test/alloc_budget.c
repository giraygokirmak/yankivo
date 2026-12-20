#include "alloc_budget.h"

#ifdef YKV_TEST_ALLOC_BUDGET_WRAP
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TRACKED_MAX 4096U

typedef struct {
    void *pointer;
    size_t size;
} tracked_t;

static tracked_t s_tracked[TRACKED_MAX];
static bool s_active;
static size_t s_limit;
static size_t s_live;
static size_t s_peak;

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *pointer, size_t size);
void __real_free(void *pointer);
void __wrap_free(void *pointer);

void ykv_alloc_budget_reset(void)
{
    memset(s_tracked, 0, sizeof(s_tracked));
    s_active = false;
    s_limit = 0U;
    s_live = 0U;
    s_peak = 0U;
}

void ykv_alloc_budget_begin(size_t limit_bytes)
{
    ykv_alloc_budget_reset();
    s_active = true;
    s_limit = limit_bytes;
}

void ykv_alloc_budget_end(void)
{
    s_active = false;
}

size_t ykv_alloc_budget_peak(void)
{
    return s_peak;
}

size_t ykv_alloc_budget_live(void)
{
    return s_live;
}

static bool track_find(void *pointer, size_t *size)
{
    for (size_t i = 0U; i < TRACKED_MAX; ++i) {
        if (s_tracked[i].pointer == pointer) {
            if (size != NULL) *size = s_tracked[i].size;
            return true;
        }
    }
    return false;
}

static bool track_add(void *pointer, size_t size)
{
    for (size_t i = 0U; i < TRACKED_MAX; ++i) {
        if (s_tracked[i].pointer == NULL) {
            s_tracked[i].pointer = pointer;
            s_tracked[i].size = size;
            return true;
        }
    }
    return false;
}

static void track_remove(void *pointer)
{
    for (size_t i = 0U; i < TRACKED_MAX; ++i) {
        if (s_tracked[i].pointer == pointer) {
            s_tracked[i].pointer = NULL;
            s_tracked[i].size = 0U;
            return;
        }
    }
}

static bool budget_fits(size_t bytes)
{
    if (!s_active) return true;
    return s_live <= s_limit && bytes <= s_limit - s_live;
}

static void *account(void *pointer, size_t size)
{
    if (pointer == NULL || !s_active) return pointer;
    if (!track_add(pointer, size)) {
        __real_free(pointer);
        return NULL;
    }
    s_live += size;
    if (s_live > s_peak) s_peak = s_live;
    return pointer;
}

void *__wrap_malloc(size_t size)
{
    if (!budget_fits(size)) return NULL;
    return account(__real_malloc(size), size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    if (count != 0U && size > SIZE_MAX / count) return NULL;
    const size_t bytes = count * size;
    if (!budget_fits(bytes)) return NULL;
    return account(__real_calloc(count, size), bytes);
}

void *__wrap_realloc(void *pointer, size_t size)
{
    if (pointer == NULL) return __wrap_malloc(size);
    if (size == 0U) {
        __wrap_free(pointer);
        return NULL;
    }
    size_t previous = 0U;
    const bool tracked = track_find(pointer, &previous);
    if (s_active) {
        const size_t held = tracked && s_live >= previous ? previous : 0U;
        const size_t remaining = s_live - held;
        if (remaining > s_limit || size > s_limit - remaining) return NULL;
    }
    void *resized = __real_realloc(pointer, size);
    if (resized == NULL) return NULL;
    if (tracked) {
        track_remove(pointer);
        if (s_active && s_live >= previous) s_live -= previous;
    }
    if (s_active) return account(resized, size);
    return resized;
}

void __wrap_free(void *pointer)
{
    if (pointer == NULL) return;
    size_t previous = 0U;
    if (track_find(pointer, &previous)) {
        track_remove(pointer);
        if (s_active && s_live >= previous) s_live -= previous;
    }
    __real_free(pointer);
}
#else
void ykv_alloc_budget_reset(void) {}
void ykv_alloc_budget_begin(size_t limit_bytes) { (void)limit_bytes; }
void ykv_alloc_budget_end(void) {}
size_t ykv_alloc_budget_peak(void) { return 0U; }
size_t ykv_alloc_budget_live(void) { return 0U; }
#endif
