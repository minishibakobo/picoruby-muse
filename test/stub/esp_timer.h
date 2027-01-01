#pragma once
/* The test moves the clock. */
#include <stdint.h>
typedef void *esp_timer_handle_t;
typedef struct {
  void (*callback)(void *);
  const char *name;
} esp_timer_create_args_t;
extern int64_t clock_us;
static inline int64_t esp_timer_get_time(void) { return clock_us; }
static inline int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *timer) { *timer = (void *)args; return 0; }
static inline int esp_timer_stop(esp_timer_handle_t timer) { return 0; }
static inline int esp_timer_start_once(esp_timer_handle_t timer, uint64_t us) { return 0; }
