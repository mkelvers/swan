#include "actions/action.h"
#include "settings/applying.h"

static void use_dark(void) {
    choose_appearance(APPEARANCE_DARK);
}

ACTION(use_dark);
