// host_test stub: just enough of src/dryos.h for the lvgl_ui module
#ifndef _dryos_h_
#define _dryos_h_

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(x) ((int)(sizeof(x)/sizeof((x)[0])))
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define MAX(a,b) ((a) > (b) ? (a) : (b))

struct semaphore;
#define SEM_CREATE_UNLOCKED 1
struct semaphore *create_named_semaphore(const char *name, int initial);
int take_semaphore(struct semaphore *sem, int timeout);
int give_semaphore(struct semaphore *sem);

void DryosDebugMsg(int class, int level, const char *fmt, ...);

#endif
