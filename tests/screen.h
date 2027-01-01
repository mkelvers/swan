#pragma once

#include <servers/bootstrap.h>
#include <stdbool.h>

static inline bool can_reach_screen(void) {
    mach_port_t port = MACH_PORT_NULL;

    return bootstrap_look_up(bootstrap_port, "com.apple.windowserver.active", &port) == KERN_SUCCESS;
}
