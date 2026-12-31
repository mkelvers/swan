#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"
#include "view/theme.h"

typedef struct {
    char **names;
    size_t count;
    const char *hint;
    const char *selected;
    // Can be NULL. Called with NULL if the panel closes without a choice.
    void (*preview)(const char *name);
    // Called after the panel has closed.
    void (*choose)(const char *name);
} Choices;
void start_panel(void);
void toggle_panel(void);
// Opens the panel with these instead of the actions. Takes the names.
void show_choices(Choices choices);
void close_panel(void);
bool has_panel(void);
Editor *panel_field(void);
bool run_in_panel(Command command, bool extend);
void type_in_panel(const char *text, size_t length, size_t start, size_t end);
void compose_in_panel(const char *text, size_t length, size_t cursor);
bool over_panel(float x, float y);
bool over_panel_field(float x, float y);
bool select_in_panel(float x, float y);
void run_selected(void);
void click_panel_field(float x, int clicks, bool extend);
void drag_in_panel_field(float x);
Box panel_cursor(void);
void draw_open_panel(Frame *frame, const Theme *theme, bool cursor_visible);
void stop_panel(void);
