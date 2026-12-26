#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"
#include "view/theme.h"

// The command panel. While it is open, the keyboard goes to its field. It finds and runs actions, and what they do is up to them.
void start_panel(void);
void toggle_panel(void);
void close_panel(void);
bool has_panel(void);
Editor *panel_field(void);
// Returns false if the command isn't for the panel.
bool run_in_panel(Command command, bool extend);
void type_in_panel(const char *text, size_t length, size_t start, size_t end);
void compose_in_panel(const char *text, size_t length, size_t cursor);
bool over_panel(float x, float y);
bool over_panel_field(float x, float y);
// Selects the action that is there. Returns false if there is none.
bool select_in_panel(float x, float y);
// Closes the panel and runs the selected action.
void run_selected(void);
void click_panel_field(float x, int clicks, bool extend);
void drag_in_panel_field(float x);
Box panel_cursor(void);
void draw_open_panel(Frame *frame, const Theme *theme, bool cursor_visible);
void stop_panel(void);
