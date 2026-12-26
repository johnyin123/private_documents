#include <stdlib.h>
#include "utils.h"
#include "virt_oper.h"
int log_level = LOG_ERR;
const int *trace_level = &log_level;
LIB_INIT static void Initializer() {
    const char* env_val = getenv("TRACE");
    if(env_val) log_level = atoi(env_val);
    log_debug("Library initialized!\n");
}
LIB_DEINIT static void Deinitializer() {
    log_debug("Library deinitialized!\n");
}
