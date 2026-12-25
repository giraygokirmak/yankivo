/* Minimal host contracts for verbatim production capture timing extraction. */
#ifndef YANKIVO_STT_TEST_SUPPORT_H
#define YANKIVO_STT_TEST_SUPPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int *SemaphoreHandle_t;
#define YKV_HOST_SEMAPHORE ((SemaphoreHandle_t)(uintptr_t)1U)
#define portMAX_DELAY 0xffffffffU

SemaphoreHandle_t xSemaphoreCreateBinary(void);
int xSemaphoreTake(SemaphoreHandle_t semaphore, unsigned ticks);
int xSemaphoreGive(SemaphoreHandle_t semaphore);
void vSemaphoreDelete(SemaphoreHandle_t semaphore);

typedef struct {
    uint8_t *data;
    size_t capacity;
    size_t head;
    size_t tail;
    size_t used;
    SemaphoreHandle_t lock;
} stt_ring_t;

#endif
