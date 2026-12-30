#pragma once

#include "events.h"

// Long lists are cut off here, and answer_with has all of them.
void describe_state(Json *json);
// Returns false if there is no such question.
bool answer_with(Json *json, const char *what);

// Only the module itself can read its data, see module.c.
typedef struct Module {
    const char *name;
    void (*describe)(Json *json);
    void (*details)(Json *json); // NULL if state.c describes what its pointers lead to.
    struct Module *next;
} Module;
void add_module(Module *module);
#define DUMP(json, variable)                                                                                           \
    do {                                                                                                               \
        struct {                                                                                                       \
            __typeof__(variable) variable;                                                                             \
        } box;                                                                                                         \
        memcpy(&box, &variable, sizeof box);                                                                           \
        dump_begin();                                                                                                  \
        __builtin_dump_struct(&box, dump_part, json);                                                                  \
    } while (0)
void dump_begin(void);
int dump_part(Json *json, const char *format, ...);

// `y` is the middle of the row, which can be outside `top` and `bottom`, the edges of the visible list. Returns false if
// there is no such row.
bool row_place(const char *path, float *y, float *top, float *bottom);
