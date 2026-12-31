#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"

// Call it first. Its work goes on in the background.
void app_prepare(void);
void app_start(const char *const *paths, size_t count);
void app_stop(void);
void app_open(const char *path);
// Folders are left out if there are files too, because opening one would replace the tabs.
void app_open_all(const char *const *paths, size_t count);
bool app_may_close(void);
bool app_close_panel(void);
// Asks about unsaved changes first. Returns false if there is no tab.
bool app_close_tab(void);
void app_resize(float width, float height, float scale);
void app_set_dark(bool dark);
void app_set_active(bool active);
// Valid until the next call.
const Frame *app_draw(void);
bool app_has_start(void);
void app_command(Command command);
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
    size_t base; // Where the text begins in the whole one.
    const Composition *composition;
} InputContext;
// Has only the text around the cursor. Valid until the next call.
InputContext app_input_context(void);
Box app_cursor_box(void);
void app_mouse_down(float x, float y, int clicks, bool extend);
void app_follow(float x, float y);
void app_hold_command(bool held);
bool app_over_link(void);
void app_right_click(float x, float y);
void app_mouse_drag(float x, float y);
void app_mouse_up(void);
void app_mouse_move(float x, float y);
void app_mouse_leave(void);
void app_scroll(float x, float y);
bool app_over_text(float x, float y);
bool app_over_edge(float x, float y);
