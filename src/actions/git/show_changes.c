#include "actions/action.h"
#include "documents/changes.h"

static void show(void) {
    show_changes(SINCE_COMMIT);
}

ACTION(show);
