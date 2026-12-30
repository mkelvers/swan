#include "inputs.h"

#import <objc/runtime.h>
#import "platform/mac/window/text_input.h"
#import "platform/mac/window/window.h"

#include "actions/action.h"
#include "app.h"
#include "documents/tabs.h"
#include "editor/text/unicode.h"
#include "language/server/connection.h"
#include "screen.h"
#include "seam.h"
#include "sides.h"
#include "sidebar/sidebar.h"
#include "state.h"
#include "view/scroll.h"

#include <string.h>

static const char *text_of(yyjson_val *input, const char *name) {
    return yyjson_get_str(yyjson_obj_get(input, name));
}

static double number_of(yyjson_val *input, const char *name, double otherwise) {
    yyjson_val *value = yyjson_obj_get(input, name);

    return yyjson_is_num(value) ? yyjson_get_num(value) : otherwise;
}

static NSEventModifierFlags flags_in(const char *text) {
    NSEventModifierFlags flags = 0;
    flags |= text && strstr(text, "command") ? NSEventModifierFlagCommand : 0;
    flags |= text && strstr(text, "shift") ? NSEventModifierFlagShift : 0;
    flags |= text && strstr(text, "option") ? NSEventModifierFlagOption : 0;
    flags |= text && strstr(text, "control") ? NSEventModifierFlagControl : 0;

    return flags;
}

static NSEvent *mouse(NSEventType type, float x, float y, NSEventModifierFlags flags, int clicks) {
    NSPoint place = [window_view() convertPoint:NSMakePoint((CGFloat)x, (CGFloat)y) toView:nil];

    return [NSEvent mouseEventWithType:type
                              location:place
                         modifierFlags:flags
                             timestamp:0
                          windowNumber:0
                               context:nil
                           eventNumber:0
                            clickCount:clicks
                              pressure:1];
}

static bool scrolled;

static void scroll(float x, float y) {
    scrolled = true;
    CGEventRef event = CGEventCreateScrollWheelEvent2(NULL, kCGScrollEventUnitPixel, 2, (int)-y, (int)-x, 0);
    [window_view() scrollWheel:[NSEvent eventWithCGEvent:event]];
    CFRelease(event);
}

static void character_place(size_t offset, float *x, float *y) {
    Box box = view_character(&app.left.view, &app.left.editor, offset);
    *x = app.left.x + box.x + box.width / 2;
    *y = app.left.y + box.y + box.height / 2;
}

static const char *place_of(yyjson_val *target, float *x, float *y) {
    const char *words = text_of(target, "on");
    const char *row = text_of(target, "row");
    const Editor *editor = &app.left.editor;

    if (words) {
        return text_place(words, x, y) ? NULL : "that text isn't on the screen";
    }

    if (row) {
        float top;
        float bottom;
        *x = 40;

        if (!row_place(row, y, &top, &bottom)) {
            return "the sidebar has no such row";
        }

        if (*y < top + 12 || *y > bottom - 12) {
            app_mouse_move(*x, (top + bottom) / 2);
            scroll(0, roundf(*y - (top + bottom) / 2));
            row_place(row, y, &top, &bottom);
        }

        return NULL;
    }

    if (yyjson_obj_get(target, "line") && current_tab()) {
        size_t line = (size_t)number_of(target, "line", 1) - 1;

        if (line >= buffer_line_count(editor->buffer)) {
            return "the text has no such line";
        }

        size_t offset = buffer_line_start(editor->buffer, line) + (size_t)number_of(target, "byte", 0);

        if (offset > buffer_line_end(editor->buffer, line)) {
            return "the line isn't that long";
        }

        character_place(offset, x, y);

        if (*y < app.left.y || *y > app.height) {
            float middle = app.left.y + (app.height - app.left.y) / 2;
            app_mouse_move(app.left.x + 100, middle);
            scroll(0, roundf(*y - middle));
            character_place(offset, x, y);
        }

        return *x < app.left.x || *x > app.width ? "that place is too far to the side" : NULL;
    }

    if (yyjson_obj_get(target, "sidebar_edge")) {
        *x = sidebar_space();
        *y = app.height / 2;
        return NULL;
    }

    if (!yyjson_obj_get(target, "x")) {
        return "it has no place: give x and y, on, row, line or sidebar_edge";
    }

    *x = (float)number_of(target, "x", 0);
    *y = (float)number_of(target, "y", 0);

    return NULL;
}

static const char *open_paths(yyjson_val *input) {
    yyjson_val *paths = yyjson_obj_get(input, "paths");

    if (!paths) {
        const char *path = text_of(input, "path");
        app_open(path ? path : "");
        return path ? NULL : "it has no path";
    }

    size_t count = yyjson_arr_size(paths);
    const char **list = calloc(count + 1, sizeof *list);

    for (size_t i = 0; i < count; i++) {
        list[i] = yyjson_get_str(yyjson_arr_get(paths, i));
    }

    app_open_all(list, count);
    free(list);

    return NULL;
}

@interface Dropped : NSObject
@property NSPasteboard *draggingPasteboard;
@end

@implementation Dropped
@end

static const char *drop(yyjson_val *input) {
    Dropped *dropped = [Dropped new];
    dropped.draggingPasteboard = [NSPasteboard pasteboardWithUniqueName];
    NSMutableArray *urls = [NSMutableArray new];
    size_t i;
    size_t count;
    yyjson_val *path;

    yyjson_arr_foreach(yyjson_obj_get(input, "paths"), i, count, path) {
        [urls addObject:[NSURL fileURLWithPath:@(yyjson_get_str(path))]];
    }

    [dropped.draggingPasteboard writeObjects:urls];
    bool taken = [window_view() performDragOperation:(id<NSDraggingInfo>)dropped];
    [dropped.draggingPasteboard releaseGlobally];

    return taken ? NULL : "the window didn't take it";
}

bool has_turns(yyjson_val *input) {
    const char *name = text_of(input, "do");

    return name && (strcmp(name, "type") == 0 || strcmp(name, "get") == 0 || strcmp(name, "settle") == 0);
}

const char *run_input(yyjson_val *input) {
    const char *name = text_of(input, "do");
    const char *text = text_of(input, "text");
    name = name ? name : "";

    if (strcmp(name, "open") == 0) {
        return open_paths(input);
    } else if (strcmp(name, "drop") == 0) {
        return drop(input);
    } else if (strcmp(name, "settle") == 0) {
        pump(number_of(input, "least", 0));
    } else {
        return "there is no such input";
    }

    return NULL;
}
