#ifndef APP_SCHEDULER_H
#define APP_SCHEDULER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SCHED_MAX_TASKS = 12 };

typedef void (*sched_fn_t)(uint32_t now);

typedef struct
{
  const char *name;
  sched_fn_t fn;
  uint32_t period_ms; /* 0 = run every scheduler pass (event/poll task) */
  uint32_t next_run;
  uint32_t runs;
  uint32_t last_us;
  uint32_t max_us;
  uint64_t total_us;
  bool enabled;
} sched_task_t;

void sched_init(void);
int sched_add(const char *name, sched_fn_t fn, uint32_t period_ms);
void sched_tick(uint32_t now);
unsigned sched_task_count(void);
const sched_task_t *sched_task_info(unsigned idx);
uint32_t sched_window_ms(uint32_t now);
void sched_reset_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_SCHEDULER_H */
