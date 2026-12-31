// build.sh compiles this in place of each module that keeps data, so that it can read its static variables.
#include MODULE

#include "debug/state.h"

#include <string.h>

#ifdef DETAILS
#include DETAILS
#else
#define module_details NULL
#endif

// A field that isn't in use can hold anything.
__attribute__((no_sanitize("undefined"))) static void describe_module(Json *json) {
#define VARIABLE(name) DUMP(json, name);
#include VARIABLES
}

__attribute__((constructor)) static void add_this_module(void) {
    static Module module = {MODULE, describe_module, module_details, NULL};
    add_module(&module);
}
