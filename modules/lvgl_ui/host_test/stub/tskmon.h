// host_test: only what lvgl_prof.c uses; host_test.c has stubs
#include <stdint.h>
#define TSKMON_MAX_TASKS 0x80
typedef struct
{
    uint32_t absolute;
    uint32_t relative;
    uint32_t absolute_avg;
    uint32_t relative_avg;
    uint32_t microseconds;
} taskload_t;
int tskmon_update_loads(taskload_t *task_loads);
