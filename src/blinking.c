#include "blinking.h"

#include "platform/platform.h"

#include <stdint.h>
#include <string.h>

#define BLINK_SECONDS 0.53
#define BLINK_LIMIT 20

static struct {
    unsigned generation;
    int blinks;
    bool active;
    bool typing;
} cursor;

bool cursor_visible(void) {
    return cursor.active && (cursor.blinks % 2 == 0 || cursor.blinks >= BLINK_LIMIT);
}

static void blink(void *generation) {
    if ((uintptr_t)generation != cursor.generation || !cursor.active || cursor.blinks >= BLINK_LIMIT) {
        return;
    }

    cursor.blinks++;
    cursor.typing &= cursor.blinks < 2;
    platform_redraw();
    platform_after(BLINK_SECONDS, blink, generation);
}

void restart_blink(void) {
    cursor.blinks = 0;
    cursor.generation++;
    platform_after(BLINK_SECONDS, blink, (void *)(uintptr_t)cursor.generation);
}

void set_active(bool active) {
    cursor.active = active;
}

bool is_active(void) {
    return cursor.active;
}

void set_typing(bool typing) {
    cursor.typing = typing;
}

bool is_typing(void) {
    return cursor.typing;
}

void stop_blinking(void) {
    unsigned generation = cursor.generation + 1;
    memset(&cursor, 0, sizeof cursor);
    cursor.generation = generation;
}
