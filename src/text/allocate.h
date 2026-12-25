#pragma once

#include <stdio.h>
#include <stdlib.h>

static inline void *allocate(size_t size) {
    void *memory = malloc(size ? size : 1);
    if (!memory) {
        fputs("swan: out of memory\n", stderr);
        abort();
    }
    return memory;
}
static inline void *reallocate(void *memory, size_t size) {
    void *resized = realloc(memory, size ? size : 1);
    if (!resized) {
        fputs("swan: out of memory\n", stderr);
        abort();
    }
    return resized;
}
