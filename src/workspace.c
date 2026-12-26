#include "workspace.h"

#include "editor/text/allocate.h"
#include "sides.h"

static char *current;

void open_workspace(const char *folder) {
    char *own = duplicate(folder);
    size_t length = strlen(own);

    while (length > 1 && own[length - 1] == '/') {
        own[--length] = 0;
    }

    free(current);
    current = own;
}

const char *workspace_folder(void) {
    return current;
}

const char *workspace_name(void) {
    if (!current) {
        return NULL;
    }

    // The top folder has no other name.
    return strcmp(current, "/") == 0 ? current : name_of(current);
}

void stop_workspace(void) {
    free(current);
    current = NULL;
}
