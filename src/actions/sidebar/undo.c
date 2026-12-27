#include "actions/action.h"
#include "sidebar/acting.h"

static void run(void) {
    act(ACT_UNDO);
}

ACTION(run);
