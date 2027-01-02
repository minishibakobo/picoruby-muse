#pragma once
/* The commands of Muse.command are not tested here: their queue stays empty. */
typedef void *QueueHandle_t;
typedef int StaticQueue_t;
#define xQueueCreateStatic(length, size, items, queue) ((void)(items), (void *)(queue))
#define xQueueReceive(queue, item, ticks) ((void)(queue), (void)(item), 0)
#define xQueueSend(queue, item, ticks) ((void)(queue), (void)(item), 1)
