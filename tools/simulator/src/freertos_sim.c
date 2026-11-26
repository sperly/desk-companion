/*
 * FreeRTOS tasks, task notifications and mutexes on POSIX threads.
 * Only the calls used by the firmware are implemented. Tick = 1 ms.
 */
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

struct sim_task {
    pthread_mutex_t m;
    pthread_cond_t c;
    uint32_t notify;
    TaskFunction_t fn;
    void *arg;
};

struct sim_sem {
    pthread_mutex_t m;
    pthread_cond_t c;
    int count;
};

static pthread_key_t s_self_key;
static pthread_once_t s_once = PTHREAD_ONCE_INIT;

static void key_init(void) { pthread_key_create(&s_self_key, NULL); }

static void task_init(struct sim_task *t)
{
    pthread_mutex_init(&t->m, NULL);
    pthread_cond_init(&t->c, NULL);
}

/* The calling task (the main thread gets an entry on first use). */
static struct sim_task *self(void)
{
    pthread_once(&s_once, key_init);
    struct sim_task *t = pthread_getspecific(s_self_key);
    if (!t) {
        t = calloc(1, sizeof(*t));
        task_init(t);
        pthread_setspecific(s_self_key, t);
    }
    return t;
}

/* Absolute deadline `ms` from now, for pthread_cond_timedwait. */
static void deadline(struct timespec *ts, TickType_t ms)
{
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += ms / 1000;
    ts->tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_sec++;
        ts->tv_nsec -= 1000000000L;
    }
}

/* Wait on cond until pred() is true or ticks run out. Returns false on timeout. Mutex held. */
#define WAIT_WHILE(cond, mutex, ticks, pred)                                   \
    ({                                                                         \
        bool ok_ = true;                                                       \
        while (pred) {                                                         \
            if ((ticks) == portMAX_DELAY) {                                    \
                pthread_cond_wait(&(cond), &(mutex));                          \
            } else {                                                           \
                struct timespec ts_;                                           \
                deadline(&ts_, (ticks));                                       \
                if (pthread_cond_timedwait(&(cond), &(mutex), &ts_) == ETIMEDOUT) { \
                    ok_ = !(pred);                                             \
                    break;                                                     \
                }                                                              \
            }                                                                  \
        }                                                                      \
        ok_;                                                                   \
    })

static void *trampoline(void *p)
{
    struct sim_task *t = p;
    pthread_setspecific(s_self_key, t);
    t->fn(t->arg);
    return NULL;
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack_bytes, void *arg,
                       UBaseType_t priority, TaskHandle_t *out)
{
    (void)name; (void)stack_bytes; (void)priority;
    pthread_once(&s_once, key_init);
    struct sim_task *t = calloc(1, sizeof(*t));
    if (!t) {
        return pdFAIL;
    }
    task_init(t);
    t->fn = fn;
    t->arg = arg;

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 512 * 1024);      /* TLS and JSON parsing need more than the ESP stacks */
    pthread_t th;
    const int rc = pthread_create(&th, &attr, trampoline, t);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        free(t);
        return pdFAIL;
    }
    if (out) {
        *out = t;
    }
    return pdPASS;
}

void vTaskDelete(TaskHandle_t task)
{
    (void)task;                 /* the firmware only deletes the calling task, which ends the thread */
    pthread_exit(NULL);
}

void vTaskDelay(TickType_t ticks)
{
    usleep((useconds_t)ticks * 1000u);
}

TickType_t xTaskGetTickCount(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (TickType_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

BaseType_t xTaskNotifyGive(TaskHandle_t task)
{
    if (!task) {
        return pdFAIL;
    }
    pthread_mutex_lock(&task->m);
    task->notify++;
    pthread_cond_signal(&task->c);
    pthread_mutex_unlock(&task->m);
    return pdPASS;
}

uint32_t ulTaskNotifyTake(BaseType_t clear_on_exit, TickType_t ticks)
{
    struct sim_task *t = self();
    pthread_mutex_lock(&t->m);
    WAIT_WHILE(t->c, t->m, ticks, t->notify == 0);
    uint32_t value = t->notify;
    if (value > 0) {
        t->notify = clear_on_exit ? 0 : value - 1;
    }
    pthread_mutex_unlock(&t->m);
    return value;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    struct sim_sem *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    pthread_mutex_init(&s->m, NULL);
    pthread_cond_init(&s->c, NULL);
    s->count = 1;
    return s;
}

void vSemaphoreDelete(SemaphoreHandle_t sem)
{
    if (sem) {
        pthread_mutex_destroy(&sem->m);
        pthread_cond_destroy(&sem->c);
        free(sem);
    }
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t ticks)
{
    if (!sem) {
        return pdFAIL;
    }
    pthread_mutex_lock(&sem->m);
    const bool ok = WAIT_WHILE(sem->c, sem->m, ticks, sem->count == 0);
    if (ok) {
        sem->count--;
    }
    pthread_mutex_unlock(&sem->m);
    return ok ? pdTRUE : pdFALSE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t sem)
{
    if (!sem) {
        return pdFAIL;
    }
    pthread_mutex_lock(&sem->m);
    if (sem->count < 1) {
        sem->count = 1;         /* binary semantics, as a FreeRTOS mutex */
        pthread_cond_signal(&sem->c);
    }
    pthread_mutex_unlock(&sem->m);
    return pdTRUE;
}
