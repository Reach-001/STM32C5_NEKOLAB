#include "scheduler.h"
#include "stm32c5xx.h"
#include "stm32c5xx_hal.h"

#include <stddef.h>
#include <string.h>

static sched_task_t tasks[SCHED_MAX_TASKS];
static unsigned task_count;
static uint32_t stats_since_ms;
static bool dwt_ok;

void sched_init(void)
{
  memset(tasks, 0, sizeof(tasks));
  task_count = 0U;
  stats_since_ms = HAL_GetTick();

  DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  const uint32_t c0 = DWT->CYCCNT;
  __NOP();
  __NOP();
  dwt_ok = (DWT->CYCCNT != c0);
}

int sched_add(const char *name, sched_fn_t fn, uint32_t period_ms)
{
  if (fn == NULL || task_count >= SCHED_MAX_TASKS) return -1;
  sched_task_t *t = &tasks[task_count];
  memset(t, 0, sizeof(*t));
  t->name = (name != NULL) ? name : "task";
  t->fn = fn;
  t->period_ms = period_ms;
  t->next_run = HAL_GetTick();
  t->enabled = true;
  return (int)(task_count++);
}

void sched_tick(uint32_t now)
{
  const uint32_t cycles_per_us = SystemCoreClock / 1000000U;
  for (unsigned i = 0; i < task_count; ++i)
  {
    sched_task_t *t = &tasks[i];
    if (!t->enabled) continue;
    if (t->period_ms > 0U && (int32_t)(now - t->next_run) < 0) continue;

    if (t->period_ms > 0U)
    {
      t->next_run = now + t->period_ms;
    }

    const uint32_t start = dwt_ok ? DWT->CYCCNT : 0U;
    t->fn(now);
    const uint32_t elapsed_us = (dwt_ok && cycles_per_us > 0U)
                                  ? ((uint32_t)(DWT->CYCCNT - start) / cycles_per_us)
                                  : 0U;

    ++t->runs;
    t->last_us = elapsed_us;
    t->total_us += elapsed_us;
    if (elapsed_us > t->max_us) t->max_us = elapsed_us;
  }
}

unsigned sched_task_count(void)
{
  return task_count;
}

const sched_task_t *sched_task_info(unsigned idx)
{
  return idx < task_count ? &tasks[idx] : NULL;
}

uint32_t sched_window_ms(uint32_t now)
{
  const uint32_t dt = now - stats_since_ms;
  return dt > 0U ? dt : 1U;
}

void sched_reset_stats(void)
{
  for (unsigned i = 0; i < task_count; ++i)
  {
    tasks[i].runs = 0U;
    tasks[i].last_us = 0U;
    tasks[i].max_us = 0U;
    tasks[i].total_us = 0U;
  }
  stats_since_ms = HAL_GetTick();
}
