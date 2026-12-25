#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"

void app_start(const char *path);
void app_stop(void);
void app_open(const char *path);
bool app_may_close(void);
// Closes the source on the right if the keyboard goes there. Returns false if it does not.
bool app_close_right(void);
void app_resize(float width, float height, float scale);
void app_set_dark(bool dark);
void app_set_active(bool active);
const Frame *app_draw(void);
void app_command(Command command);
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
// Goes to the definition of what is there. Another file opens on the right.
void app_follow(float x, float y);
void app_mouse_drag(float x, float y);
void app_mouse_up(void);
void app_mouse_move(float x, float y);
void app_scroll(float x, float y);
bool app_over_text(float x, float y);
