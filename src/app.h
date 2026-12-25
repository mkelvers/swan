#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"

// The whole editor, as seen by the system it runs on. The platform layer calls
// these on the main thread in response to what the user does.

// Opens `path`, or an empty document when it is NULL. Offers to bring back work
// left behind by a crash.
void app_start(const char *path);
void app_stop(void);

void app_open(const char *path);

// Whether the window may close now. If not, the app has asked the user or started
// saving, and calls platform_quit() when done.
bool app_may_close(void);

void app_resize(float width, float height, float scale);
void app_set_dark(bool dark);
void app_set_active(bool active);

// The result stays valid until the next call.
const Frame *app_draw(void);

void app_command(Command command);

// Returns whether the key was a shortcut. If not, it is text for the input method.
bool app_key(uint32_t key, unsigned modifiers);

#define NO_REPLACEMENT SIZE_MAX

// Inserts typed text. An input method may replace [start, end) instead of the
// selection; pass NO_REPLACEMENT for both otherwise.
void app_text(const char *text, size_t length, size_t start, size_t end);

// Shows text that is still being composed. Length zero ends the composition.
void app_compose(const char *text, size_t length, size_t cursor);

// The text near the cursor, for input methods. Offsets are within `text`, which
// begins at `base` in the document.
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
void app_mouse_drag(float x, float y);
void app_mouse_up(void);
void app_scroll(float x, float y);

// Whether the pointer at this place would edit text.
bool app_over_text(float x, float y);
