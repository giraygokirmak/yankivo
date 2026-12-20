/* Host-only malloc/realloc/calloc/free accounting used to reproduce the
 * board's limited largest-free-block pressure without hardware. Link with
 * -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free on
 * GNU ld. When wrapping is unavailable the functions become no-ops. */
#ifndef YKV_HOST_ALLOC_BUDGET_H
#define YKV_HOST_ALLOC_BUDGET_H

#include <stddef.h>

void ykv_alloc_budget_reset(void);
void ykv_alloc_budget_begin(size_t limit_bytes);
void ykv_alloc_budget_end(void);
size_t ykv_alloc_budget_peak(void);
size_t ykv_alloc_budget_live(void);

#endif
