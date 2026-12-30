// Compiled once for each module of Swan that keeps data, in place of the module itself. The build names the module, the
// list of its variables and its file in details/, if it has one.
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
