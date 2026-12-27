#include "actions/action.h"
#include "sidebar/acting.h"

static void run(void) {
    act(ACT_NEW_FOLDER);
}

ACTION(run);
