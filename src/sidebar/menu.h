#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/theme.h"

// What can be done with the selected files, or with the workspace if none is.
void open_menu(float x, float y);
void close_menu(void);
bool has_menu(void);
// Returns false if the command isn't for the menu.
bool run_in_menu(Command command);
void select_in_menu(float x, float y);
// Does what is selected.
void choose_in_menu(void);
// Does what is there, or closes the menu if the place is beside it.
void click_menu(float x, float y);
void draw_open_menu(Frame *frame, const Theme *theme);
