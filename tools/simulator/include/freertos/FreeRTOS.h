#pragma once
/* FreeRTOS base types and macros. Tasks and semaphores are implemented on pthreads (src/freertos_sim.c). */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef uint32_t TickType_t;
typedef int32_t BaseType_t;
typedef uint32_t UBaseType_t;

#define pdTRUE   ((BaseType_t)1)
#define pdFALSE  ((BaseType_t)0)
#define pdPASS   pdTRUE
#define pdFAIL   pdFALSE
#define portMAX_DELAY ((TickType_t)0xFFFFFFFFu)
#define portTICK_PERIOD_MS 1
#define configTICK_RATE_HZ 1000
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))

typedef void (*TaskFunction_t)(void *);
typedef struct sim_task *TaskHandle_t;
typedef struct sim_sem *SemaphoreHandle_t;
