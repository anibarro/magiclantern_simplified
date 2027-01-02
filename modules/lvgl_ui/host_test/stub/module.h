// host_test stub: just enough of src/module.h for lvgl_menu.c
#ifndef _module_h_
#define _module_h_

typedef struct
{
    unsigned int (*init)();
    unsigned int (*deinit)();
} host_module_info_t;

#define MODULE_INFO_START() host_module_info_t host_module_info = {
#define MODULE_INIT(func)   .init = &func,
#define MODULE_DEINIT(func) .deinit = &func,
#define MODULE_INFO_END()   };

#endif
