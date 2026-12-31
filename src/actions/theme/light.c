#include "actions/action.h"
#include "settings/applying.h"

static void use_light(void) {
    choose_appearance(APPEARANCE_LIGHT);
}

ACTION(use_light);
