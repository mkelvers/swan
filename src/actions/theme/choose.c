#include "actions/action.h"
#include "actions/commanding.h"
#include "settings/applying.h"
#include "settings/theming.h"

static void choose(void) {
    Choices choices = {
        .hint = "Choose a theme",
        .selected = shown_theme(),
        .preview = preview_theme,
        .choose = choose_theme,
    };
    choices.names = theme_names(&choices.count);
    show_choices(choices);
}

ACTION(choose);
