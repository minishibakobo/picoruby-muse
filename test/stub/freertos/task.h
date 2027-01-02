#pragma once
extern void wait_ms(int ms);
#define vTaskDelay(ticks) wait_ms(ticks)
