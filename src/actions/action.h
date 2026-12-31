#pragma once

#include <assert.h>

typedef struct Action {
    const char *file;
    void (*run)(void);
    char name[64];
    struct Action *next;
} Action;
// The action is named after its file: src/actions/workspace/reload.c is "workspace: reload". Nothing else has to list
// it.
#define ACTION(function)                                                                                               \
    static Action action = {.file = __FILE__, .run = function};                                                        \
    __attribute__((constructor)) static void add_this(void) {                                                          \
        add_action(&action);                                                                                           \
    }                                                                                                                  \
    static_assert(1, "")
void add_action(Action *action);
const Action *first_action(void);
