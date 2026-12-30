#include "inputs.h"

#import <objc/message.h>
#import <objc/runtime.h>
#import "outside.h"
#import "platform/mac/window/text_input.h"
#import "platform/mac/window/window.h"

#include "actions/action.h"
#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "documents/tabs.h"
#include "editor/text/unicode.h"
#include "language/server/connection.h"
#include "screen.h"
#include "seam.h"
#include "sidebar/naming.h"
#include "sidebar/sidebar.h"
#include "sides.h"
#include "state.h"
#include "view/scroll.h"

#include <math.h>
#include <string.h>

static const char *text_of(yyjson_val *input, const char *name) {
    return yyjson_get_str(yyjson_obj_get(input, name));
}

static double number_of(yyjson_val *input, const char *name, double otherwise) {
    yyjson_val *value = yyjson_obj_get(input, name);

    return yyjson_is_num(value) ? yyjson_get_num(value) : otherwise;
}

// Such as "command+shift".
static bool flags_in(const char *text, size_t length, NSEventModifierFlags *flags) {
    static const struct {
        const char *name;
        NSEventModifierFlags flag;
    } known[] = {
        {"command", NSEventModifierFlagCommand},
        {"shift", NSEventModifierFlagShift},
        {"option", NSEventModifierFlagOption},
        {"control", NSEventModifierFlagControl},
    };
    *flags = 0;

    for (size_t i = 0; i < length;) {
        size_t size = 0;
        NSEventModifierFlags flag = 0;

        while (i + size < length && text[i + size] != '+') {
            size++;
        }

        for (size_t j = 0; j < sizeof known / sizeof *known; j++) {
            bool same = strlen(known[j].name) == size && strncmp(known[j].name, text + i, size) == 0;
            flag = same ? known[j].flag : flag;
        }

        if (!flag) {
            return false;
        }

        *flags |= flag;
        i += size + 1;
    }

    return true;
}

static const char no_modifier[] = "the modifiers are command, shift, option and control";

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
        double number = number_of(target, "line", 1);

        if (number < 1 || number > (double)buffer_line_count(editor->buffer)) {
            return "the text has no such line";
        }

        size_t line = (size_t)number - 1;
        size_t offset = buffer_line_start(editor->buffer, line);
        double byte = number_of(target, "byte", 0);

        if (byte < 0 || byte > (double)(buffer_line_end(editor->buffer, line) - offset)) {
            return "the line isn't that long";
        }

        offset += (size_t)byte;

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

        if (path) {
            app_open(path);
        }

        return path ? NULL : "it has no path";
    }

    size_t count = yyjson_arr_size(paths);

    if (count == 0) {
        return "it has no path";
    }

    const char **list = calloc(count + 1, sizeof *list);

    for (size_t i = 0; i < count; i++) {
        list[i] = yyjson_get_str(yyjson_arr_get(paths, i));
    }

    app_open_all(list, count);
    free(list);

    return NULL;
}

@interface Dropped : NSObject
@property Clipboard *draggingPasteboard;
@end

@implementation Dropped
@end

static const char *drop(yyjson_val *input) {
    Dropped *dropped = [Dropped new];
    dropped.draggingPasteboard = [Clipboard new];
    NSMutableArray *urls = [NSMutableArray new];
    size_t i;
    size_t count;
    yyjson_val *path;

    yyjson_arr_foreach(yyjson_obj_get(input, "paths"), i, count, path) {
        [urls addObject:[NSURL fileURLWithPath:@(yyjson_get_str(path))]];
    }

    if (text_of(input, "path")) {
        [urls addObject:[NSURL fileURLWithPath:@(text_of(input, "path"))]];
    }

    [dropped.draggingPasteboard writeObjects:urls];
    bool taken = [window_view() performDragOperation:(id<NSDraggingInfo>)dropped];

    return taken ? NULL : "the window didn't take it";
}

// By their code, from 0 on.
static const char plain_keys[] = "asdfhgzxcv\0bqweryt123465=97-80]ou[ip\rlj'k;\\,/nm.\t `";

// Swan has written it, and not AppKit, which gives every view some of its own.
static bool is_swans(SEL action) {
    return class_getMethodImplementation(EditorView.class, action) !=
           class_getMethodImplementation(class_getSuperclass(EditorView.class), action);
}

const char *why_not(NSMenuItem *item) {
    bool quits = item.action == @selector(terminate:); // It asks Swan first.

    return !quits && !is_swans(item.action)                         ? "macOS does this one, and a run never reaches macOS"
           : !quits && ![(id)window_view() validateMenuItem:item] ? "its menu item is disabled"
                                                                    : NULL;
}

static const char *run_item(NSMenuItem *item) {
    const char *problem = why_not(item);

    if (!problem && item.action == @selector(terminate:)) {
        seen_platform_quit();
    } else if (!problem) {
        ((void (*)(id, SEL, id))objc_msgSend)(window_view(), item.action, item);
    }

    return problem;
}

static const char *press(const char *name) {
    static const struct {
        const char *name;
        unsigned short code;
        unichar character;
    } special[] = {
        {"left", 123, NSLeftArrowFunctionKey},   {"right", 124, NSRightArrowFunctionKey},
        {"down", 125, NSDownArrowFunctionKey},   {"up", 126, NSUpArrowFunctionKey},
        {"home", 115, NSHomeFunctionKey},        {"end", 119, NSEndFunctionKey},
        {"page_up", 116, NSPageUpFunctionKey},   {"page_down", 121, NSPageDownFunctionKey},
        {"backspace", 51, 0x7F},                 {"delete", 117, NSDeleteFunctionKey},
        {"enter", 36, '\r'},                     {"tab", 48, '\t'},
        {"escape", 53, 0x1B},                    {"f8", 100, NSF8FunctionKey},
        {"f12", 111, NSF12FunctionKey},          {"space", 49, ' '},
    };
    const char *plus = strrchr(name, '+');
    const char *last = plus && plus > name && plus[1] ? plus + 1 : name;
    NSEventModifierFlags flags;
    unsigned short code = 0;
    NSString *characters = nil;

    if (!flags_in(name, last > name ? (size_t)(last - name) - 1 : 0, &flags)) {
        return no_modifier;
    }

    for (size_t i = 0; i < sizeof special / sizeof *special; i++) {
        if (strcmp(special[i].name, last) == 0) {
            code = special[i].code;
            characters = [NSString stringWithFormat:@"%C", special[i].character];
        }
    }

    const char *found = strlen(last) == 1 ? memchr(plain_keys, last[0], sizeof plain_keys - 1) : NULL;

    if (!characters && !found) {
        return "there is no such key";
    }

    if (!characters) {
        code = (unsigned short)(found - plain_keys);
        characters = @(last);
    }

    // The menu sees a key before the window does.
    for (NSMenuItem *menu in NSApp.mainMenu.itemArray) {
        for (NSMenuItem *item in menu.submenu.itemArray) {
            if ([item.keyEquivalent isEqualToString:characters] && item.keyEquivalentModifierMask == flags) {
                return run_item(item);
            }
        }
    }

    if (flags & NSEventModifierFlagCommand && [window_view() hasMarkedText]) {
        return "only an input method knows what this does while text is composed, so finish that with type";
    }

    NSEvent *(^make)(NSString *) = ^(NSString *typed) {
        return [NSEvent keyEventWithType:NSEventTypeKeyDown
                                location:NSZeroPoint
                           modifierFlags:flags
                               timestamp:0
                            windowNumber:0
                                 context:nil
                              characters:typed
             charactersIgnoringModifiers:characters
                               isARepeat:NO
                                 keyCode:code];
    };
    what_was_refused();
    [window_view() keyDown:make([make(characters) charactersByApplyingModifiers:flags])];

    return what_was_refused() ? "Swan has no such shortcut, and a run never gives a key to macOS" : NULL;
}

// NSString leaves out a byte order mark at the start, so there must be something before it.
static NSString *exact_string(const char *text, size_t length) {
    NSMutableData *data = [NSMutableData dataWithBytes:" " length:1];
    [data appendBytes:text length:length];

    return [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] substringFromIndex:1];
}

static const char *type(yyjson_val *input) {
    const char *text = text_of(input, "text");
    size_t length = text ? yyjson_get_len(yyjson_obj_get(input, "text")) : 0;
    bool whole = yyjson_get_bool(yyjson_obj_get(input, "at_once"));

    if (!text) {
        return "it has no text";
    }

    if (!has_panel() && !is_naming() && !current_tab()) {
        return "there is nowhere to type";
    }

    for (size_t i = 0; i < length;) {
        size_t size = whole ? length : unicode_cluster(text + i, length - i);
        Turn turn = turn_begin(cause);

        if (!whole && (text[i] == '\n' || text[i] == '\t')) {
            press(text[i] == '\n' ? "enter" : "tab");
        } else {
            [window_view() insertText:exact_string(text + i, size) replacementRange:NSMakeRange(NSNotFound, 0)];
        }

        turn_end(turn, "key");
        pump(0);
        i += size;
    }

    return NULL;
}

static const char *run_menu(const char *name) {
    for (NSMenuItem *menu in NSApp.mainMenu.itemArray) {
        for (NSMenuItem *item in menu.submenu.itemArray) {
            NSString *full = [NSString stringWithFormat:@"%@ > %@", menu.submenu.title, item.title];

            if (name && [full isEqualToString:@(name)]) {
                return run_item(item);
            }
        }
    }

    return "there is no such menu item";
}

static const char *run_command(const char *name) {
    static const struct {
        const char *name;
        Command command;
    } commands[] = {
#include "commands.h"
    };

    for (size_t i = 0; name && i < sizeof commands / sizeof *commands; i++) {
        if (strcasecmp(commands[i].name, name) == 0) {
            bool allowed = app_allows(commands[i].command);
            app_command(commands[i].command);
            return allowed ? NULL : "it isn't allowed now";
        }
    }

    return "there is no such command";
}

static const char *run_action(const char *name) {
    for (const Action *action = first_action(); action; action = action->next) {
        if (name && strcmp(action->name, name) == 0) {
            Event event = event_begin("action.run");
            json_text(&event.fields, "name", name);
            event_now(&event);
            action->run();
            return NULL;
        }
    }

    return "there is no such action";
}

// Why the mouse can't be used there, or NULL. The view gets nothing from outside of it.
static const char *not_swans(float x, float y) {
    NSPoint place = [window_view().superview convertPoint:NSMakePoint((CGFloat)x, (CGFloat)y) fromView:window_view()];
    NSView *there = [window_view() hitTest:place];

    return !there                   ? "that place is outside of Swan's view"
           : there != window_view() ? "a button of the start page is there, so use the command open"
                                    : NULL;
}

static const char *drag(yyjson_val *input) {
    float from_x;
    float from_y;
    float to_x;
    float to_y;
    const char *problem = NULL;

    // Each one scrolls to its place if it has to, which moves the other one.
    for (int i = 0; i < 2 && !problem; i++) {
        scrolled = false;
        problem = place_of(yyjson_obj_get(input, "from"), &from_x, &from_y);
        problem = problem ? problem : place_of(yyjson_obj_get(input, "to"), &to_x, &to_y);
    }

    if (problem || scrolled) {
        return problem ? problem : "the two places don't fit on the screen together";
    } else if (not_swans(from_x, from_y)) {
        return not_swans(from_x, from_y);
    }

    [window_view() mouseDown:mouse(NSEventTypeLeftMouseDown, from_x, from_y, 0, 1)];

    for (int i = 1; i <= 8; i++) {
        float part = (float)i / 8;
        [window_view() mouseDragged:mouse(NSEventTypeLeftMouseDragged, from_x + (to_x - from_x) * part,
                                          from_y + (to_y - from_y) * part, 0, 1)];
        draw_now();
    }

    // An open list or a scrolling edge takes a moment.
    pump(number_of(input, "hold", 0));
    [window_view() mouseUp:mouse(NSEventTypeLeftMouseUp, to_x, to_y, 0, 1)];

    return NULL;
}

static const char *use_mouse(const char *name, yyjson_val *input) {
    float x;
    float y;
    const char *problem = place_of(input, &x, &y);

    if (problem) {
        return problem;
    }

    const char *modifiers = text_of(input, "modifiers");
    NSEventModifierFlags flags;
    int clicks = (int)number_of(input, "clicks", 1);

    if (!flags_in(modifiers, modifiers ? strlen(modifiers) : 0, &flags)) {
        return no_modifier;
    }

    if (not_swans(x, y)) {
        return not_swans(x, y);
    }

    if (clicks < 1 || clicks > 3) {
        return "it can click 1 to 3 times";
    }

    if (strcmp(name, "right_click") == 0) {
        [window_view() rightMouseDown:mouse(NSEventTypeRightMouseDown, x, y, flags, 1)];
    } else if (strcmp(name, "move") == 0) {
        [window_view() mouseMoved:mouse(NSEventTypeMouseMoved, x, y, flags, 0)];
    } else {
        for (int i = 1; i <= clicks; i++) {
            [window_view() mouseDown:mouse(NSEventTypeLeftMouseDown, x, y, flags, i)];
            [window_view() mouseUp:mouse(NSEventTypeLeftMouseUp, x, y, flags, i)];
        }
    }

    return NULL;
}

static const char *resize(yyjson_val *input) {
    double width = number_of(input, "width", 1200);
    double height = number_of(input, "height", 800);
    NSSize smallest = window_view().window.minSize;

    if (width < smallest.width || height < smallest.height || width > 8000 || height > 8000) {
        return "the window can't be that small or large";
    }

    show_window_for_debugging((float)width, (float)height);

    return NULL;
}

static const char *use_clipboard(yyjson_val *input) {
    NSPasteboard *clipboard = NSPasteboard.generalPasteboard;
    const char *text = text_of(input, "text");
    [clipboard clearContents];
    [clipboard setString:text ? @(text) : @"" forType:NSPasteboardTypeString];

    return NULL;
}

static const char *select_text(yyjson_val *input) {
    if (!current_tab()) {
        return "no file is open";
    }

    const Buffer *buffer = app.left.editor.buffer;
    double start = number_of(input, "start", 0);
    double end = number_of(input, "end", start);
    double length = (double)buffer_length(buffer);

    if (start < 0 || end < 0 || start > length || end > length) {
        return "the text isn't that long";
    }

    editor_select(&app.left.editor, (size_t)start, (size_t)end);
    scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_CENTER);
    restart_blink();
    seen_platform_redraw();

    return NULL;
}

static bool write_text(const char *path) {
    const Buffer *buffer = app.left.editor.buffer;
    size_t length = buffer_length(buffer);
    NSMutableData *text = [NSMutableData dataWithLength:length];
    buffer_read(buffer, 0, length, text.mutableBytes);

    return [text writeToFile:@(path) atomically:YES];
}

static const char *get(yyjson_val *input) {
    const char *what = text_of(input, "what");
    const char *to = text_of(input, "to");
    char kind[64];
    snprintf(kind, sizeof kind, "answer.%s", what ? what : "nothing");
    Json fields = {0};
    bool ok = what && (answer_with(&fields, what) || answer_from_screen(&fields, what));

    if (what && to && strcmp(what, "text") == 0) {
        ok = current_tab() && write_text(to);
        json_text(&fields, "path", to);
    } else if (what && to && strcmp(what, "picture") == 0) {
        ok = write_picture(to);
        json_text(&fields, "path", to);
    } else if (what && to && strcmp(what, "clipboard") == 0) {
        NSString *text = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
        ok = [text ?: @"" writeToFile:@(to) atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        json_text(&fields, "path", to);
    }

    Event event = event_begin(kind);
    event.fields = fields;

    if (!ok) {
        event_failed(&event, "there is no such answer now");
    }

    event_now(&event);

    return ok ? NULL : "there is no such answer now";
}

static const char *use_server(yyjson_val *input, void (*use)(PlatformProcess *, const char *, yyjson_val *)) {
    PlatformProcess *process = app.server ? app.server->process : NULL;
    const char *method = text_of(input, "method");

    if (!process || !method) {
        return "no language server runs, or it has no method";
    }

    use(process, method, yyjson_obj_get(input, "params"));

    return NULL;
}

static const char *stand_in(yyjson_val *input) {
    static const char *const kinds[] = {"result", "error"};
    const char *method = text_of(input, "method");
    char *answer = NULL;

    for (size_t i = 0; i < 2; i++) {
        yyjson_val *value = yyjson_obj_get(input, kinds[i]);

        if (value) {
            char *text = yyjson_val_write(value, 0, NULL);
            asprintf(&answer, "\"%s\":%s", kinds[i], text);
            free(text);
        }
    }

    if (!method) {
        return "it has no method";
    }

    answer_instead(method, answer);

    return NULL;
}

static const char *close_tab(void) {
    [(id)window_view() performClose:nil];

    return NULL;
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
    } else if (strcmp(name, "type") == 0) {
        return type(input);
    } else if (strcmp(name, "compose") == 0) {
        NSString *marked = @(text ? text : "");
        [window_view() setMarkedText:marked
                       selectedRange:NSMakeRange(marked.length, 0)
                    replacementRange:NSMakeRange(NSNotFound, 0)];
        // An input method shows its list of words there.
        [window_view() firstRectForCharacterRange:NSMakeRange(0, marked.length) actualRange:NULL];
    } else if (strcmp(name, "key") == 0) {
        return press(text_of(input, "key") ? text_of(input, "key") : "");
    } else if (strcmp(name, "command") == 0) {
        return run_command(text_of(input, "name"));
    } else if (strcmp(name, "action") == 0) {
        return run_action(text_of(input, "name"));
    } else if (strcmp(name, "menu") == 0) {
        return run_menu(text_of(input, "name"));
    } else if (strcmp(name, "click") == 0 || strcmp(name, "right_click") == 0 || strcmp(name, "move") == 0) {
        return use_mouse(name, input);
    } else if (strcmp(name, "drag") == 0) {
        return drag(input);
    } else if (strcmp(name, "leave") == 0) {
        [window_view() mouseExited:mouse(NSEventTypeMouseMoved, -1, -1, 0, 0)];
    } else if (strcmp(name, "scroll") == 0) {
        double x = number_of(input, "x", 0);
        double y = number_of(input, "y", 0);

        if (fabs(x) > 1e6 || fabs(y) > 1e6) {
            return "it can't scroll that far";
        }

        scroll((float)x, (float)y);
    } else if (strcmp(name, "select") == 0) {
        return select_text(input);
    } else if (strcmp(name, "resize") == 0) {
        return resize(input);
    } else if (strcmp(name, "dark") == 0) {
        app_set_dark(yyjson_get_bool(yyjson_obj_get(input, "on")));
    } else if (strcmp(name, "focus") == 0) {
        app_set_active(yyjson_get_bool(yyjson_obj_get(input, "on")));
    } else if (strcmp(name, "clipboard") == 0) {
        return use_clipboard(input);
    } else if (strcmp(name, "close_tab") == 0) {
        return close_tab();
    } else if (strcmp(name, "get") == 0) {
        return get(input);
    } else if (strcmp(name, "ask") == 0) {
        return use_server(input, ask_server);
    } else if (strcmp(name, "say") == 0) {
        return use_server(input, server_says);
    } else if (strcmp(name, "stand_in") == 0) {
        return stand_in(input);
    } else if (strcmp(name, "record_text") == 0) {
        records_text = yyjson_get_bool(yyjson_obj_get(input, "on"));
    } else if (strcmp(name, "quit") == 0) {
        pending.quit = app_may_close();
    } else if (strcmp(name, "settle") == 0) {
        pump(number_of(input, "least", 0));
    } else {
        return "there is no such input";
    }

    return NULL;
}
