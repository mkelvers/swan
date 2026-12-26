#pragma once

#include <assert.h>

typedef struct PanelOption {
    const char *file;
    void (*run)(void);
    char name[64];
    struct PanelOption *next;
} PanelOption;
// Makes the file an option of the command panel, named after its folder and itself: src/panel/workspace/reload.c is
// "workspace: reload", and an underscore becomes a space. Nothing else has to list it.
#define PANEL_OPTION(action)                                                                                           \
    static PanelOption option = {.file = __FILE__, .run = action};                                                     \
    __attribute__((constructor)) static void add_to_panel(void) {                                                      \
        add_option(&option);                                                                                           \
    }                                                                                                                  \
    static_assert(1, "")
void add_option(PanelOption *option);
// All of them by name. Each leads to the next.
const PanelOption *first_option(void);
