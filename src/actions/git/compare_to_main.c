#include "actions/action.h"
#include "documents/changes.h"

static void compare(void) {
    show_changes(SINCE_BRANCH);
}

ACTION(compare);
