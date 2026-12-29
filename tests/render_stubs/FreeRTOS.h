#pragma once
// Cooperative host harness. The test drives one worker turn at a time.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
typedef unsigned StaticTask_t;
typedef uint32_t StackType_t;
typedef bool StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
typedef void (*TaskHandle_t)(void *);
#define portMAX_DELAY UINT32_MAX
#define pdTRUE 1
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
