#include "option.h"

#include <stdio.h>
#include <string.h>

static PanelOption *first;

static void set_name(PanelOption *option) {
    const char *file = strrchr(option->file, '/');
    assert(file && file > option->file);
    const char *section = file;

    while (section > option->file && section[-1] != '/') {
        section--;
    }

    const char *end = strrchr(file, '.');
    snprintf(option->name, sizeof option->name, "%.*s: %.*s", (int)(file - section), section, (int)(end - file - 1),
             file + 1);

    for (char *c = option->name; *c; c++) {
        *c = *c == '_' ? ' ' : *c;
    }
}

void add_option(PanelOption *option) {
    set_name(option);
    PanelOption **link = &first;

    while (*link && strcmp((*link)->name, option->name) < 0) {
        link = &(*link)->next;
    }

    option->next = *link;
    *link = option;
}

const PanelOption *first_option(void) {
    return first;
}
