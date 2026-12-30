#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"

// Call it before the window is made, as its work goes on in the background meanwhile.
void app_prepare(void);
void app_start(const char *const *paths, size_t count);
void app_stop(void);
void app_open(const char *path);
// Opens each file in a tab and shows the last one. A folder would replace the tabs, so it only opens if there are no
// files.
void app_open_all(const char *const *paths, size_t count);
bool app_may_close(void);
// Closes the command panel. Returns false if it isn't open.
bool app_close_panel(void);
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
// Goes to the definition of the name or file name that is there. The cursor stays if there is none.
void app_follow(float x, float y);
// While it is held, what the mouse is on becomes a link if it leads to a definition.
void app_hold_command(bool held);
bool app_over_link(void);
// Opens the menu for the files that are there.
void app_right_click(float x, float y);
void app_mouse_drag(float x, float y);
void app_mouse_up(void);
void app_mouse_move(float x, float y);
void app_mouse_leave(void);
void app_scroll(float x, float y);
bool app_over_text(float x, float y);
// The line beside the sidebar, which can be dragged sideways.
bool app_over_edge(float x, float y);
