#pragma once
/* One thread, so the test sees a lock that is taken twice, or held while the SDK is called. */
#include <assert.h>
typedef void *SemaphoreHandle_t;
typedef int StaticSemaphore_t;
extern int locked;
#define xSemaphoreCreateMutexStatic(mutex) ((void *)(mutex))
#define xSemaphoreTake(lock, ticks) (assert((lock) && !locked), locked = 1)
#define xSemaphoreGive(lock) (assert((lock) && locked), locked = 0)
