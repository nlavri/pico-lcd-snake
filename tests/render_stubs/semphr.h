#pragma once
#include "FreeRTOS.h"
#define xSemaphoreCreateBinaryStatic(storage) (storage)
#define xSemaphoreGive(handle) (*(handle) = true)
static inline bool xSemaphoreTake(SemaphoreHandle_t handle, unsigned timeout)
{
    assert(timeout==0);
    bool ready = *handle;
    *handle = false;
    return ready;
}
