#pragma once

#include "events.h"

// What Swan keeps, as JSON. Long lists are cut off here, and answer_with has all of them.
void describe_state(Json *json);
// Returns false if there is no such question.
bool answer_with(Json *json, const char *what);

// Each module that keeps data describes it by itself, as only it can read it. See module.c.
typedef struct Module {
    const char *name;
    void (*describe)(Json *json); // Its variables, whatever they are.
    void (*details)(Json *json);  // What its pointers lead to. NULL if that is in state.c.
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

// Where a row of the sidebar is, and where the rows show. Returns false if there is no such row.
bool row_place(const char *path, float *y, float *top, float *bottom);
