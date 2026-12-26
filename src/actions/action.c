#include "action.h"

#include <stdio.h>
#include <string.h>

static Action *first;

static void set_name(Action *action) {
    const char *file = strrchr(action->file, '/');
    assert(file && file > action->file);
    const char *section = file;

    while (section > action->file && section[-1] != '/') {
        section--;
    }

    const char *end = strrchr(file, '.');
    snprintf(action->name, sizeof action->name, "%.*s: %.*s", (int)(file - section), section, (int)(end - file - 1),
             file + 1);

    for (char *c = action->name; *c; c++) {
        *c = *c == '_' ? ' ' : *c;
    }
}

void add_action(Action *action) {
    set_name(action);
    Action **link = &first;

    while (*link && strcmp((*link)->name, action->name) < 0) {
        link = &(*link)->next;
    }

    action->next = *link;
    *link = action;
}

const Action *first_action(void) {
    return first;
}
