#include "actions/action.h"
#include "sidebar/acting.h"

static void run(void) {
    act(ACT_NEW_FILE);
}

ACTION(run);
