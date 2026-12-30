#pragma once
#include "FreeRTOS.h"
#define xTaskCreateStaticAffinitySet(fn,name,depth,arg,priority,stack,storage,mask) \
    ((void)(stack),(void)(storage),assert((mask)==2u), (fn))
void xTaskNotifyGive(TaskHandle_t worker);
void ulTaskNotifyTake(int clear, uint32_t timeout);
void vTaskDelay(unsigned ticks);
