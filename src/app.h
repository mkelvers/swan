#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"

void app_start(const char *path);
void app_stop(void);
void app_open(const char *path);
bool app_may_close(void);
// Closes the command panel, the preview, or the right side if the keyboard goes there. Returns false if there is nothing to close.
bool app_close_source(void);
// Asks about unsaved changes first. Returns false if there is no tab.
bool app_close_tab(void);
void app_resize(float width, float height, float scale);
void app_set_dark(bool dark);
void app_set_active(bool active);
const Frame *app_draw(void);
// Whether the start view shows.
bool app_has_start(void);
void app_command(Command command);
// Only a few commands work while no file is open.
bool app_allows(Command command);
bool app_key(uint32_t key, unsigned modifiers);
#define NO_REPLACEMENT SIZE_MAX
void app_text(const char *text, size_t length, size_t start, size_t end);
void app_compose(const char *text, size_t length, size_t cursor);
typedef struct {
    const char *text;
    size_t length;
    size_t selection_start;
    size_t selection_end;
    size_t base;
    const Composition *composition;
} InputContext;
InputContext app_input_context(void);
Box app_cursor_box(void);
void app_mouse_down(float x, float y, int clicks, bool extend);
// Goes to the definition of the word that is there, or shows it in a preview if it is in another file. The cursor stays
// if there is none.
void app_follow(float x, float y);
void app_mouse_drag(float x, float y);
void app_mouse_up(void);
void app_mouse_move(float x, float y);
void app_mouse_leave(void);
void app_scroll(float x, float y);
bool app_over_text(float x, float y);
// The line beside the sidebar, which can be dragged sideways.
bool app_over_edge(float x, float y);
