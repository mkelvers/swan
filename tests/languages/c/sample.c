// Written to use many parts of C.
#include <stdbool.h>
#include <stdio.h>
#include "shapes.h"

#define LIMIT 1000
#define SQUARE(value) ((value) * (value))

#if defined(__APPLE__) && LIMIT > 0x0F
#pragma once
#else
extern int elsewhere;
#endif

/* A shape has
   an area. */
typedef struct Shape {
    const char *name;
    double radius;
    unsigned is_large : 1;
    union {
        long count;
        char bytes[sizeof(long)];
    };
    double (*area)(const struct Shape *shape);
} Shape;

enum { SMALL, LARGE = 1 << 2 };

static const char greeting[] = "漢字 é \"quoted\" \x41"
                               "over two lines";

static double circle_area(const Shape *shape) {
    return 3.14159 * SQUARE(shape->radius);
}

static int size_of(const Shape *shape) {
    switch (shape->area ? SMALL : LARGE) {
    case SMALL:
        return shape->is_large ? 'l' : '\'';
    default:
        break;
    }

    return -1;
}

int main(int count, char **arguments) {
    Shape shapes[] = {{.name = "round", .radius = 1.5e3f, .area = circle_area}, [2] = {.name = NULL}};
    bool found = false;

    for (int i = 0; i < count && !found; i++) {
        found |= arguments[i][0] == '\n';
    }

    do {
        count--;

        if (count < 0) {
            goto end;
        }
    } while (true);

end:
    printf("%s %.2f %d\n", greeting, shapes[0].area(&shapes[0]), size_of(shapes));

    return (int)(LIMIT & ~1u) == 0;
}
