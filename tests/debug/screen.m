#include "screen.h"

#import "platform/mac/window/window.h"

#include "app.h"
#include "colouring.h"
#include "documents/tabs.h"
#include "inputs.h"
#include "seam.h"
#include "sides.h"
#include "view/theme.h"

#include <math.h>
#include <string.h>

enum { SCALE = 2 };

static const Frame *frame;
static id<MTLTexture> picture;
static id<MTLCommandBuffer> drawing;

void show_window_for_debugging(float width, float height) {
    EditorView *view = window_view();
    [view.window setContentSize:NSMakeSize((CGFloat)width, (CGFloat)height)];
    app_resize(width, height, SCALE);
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:(NSUInteger)width * SCALE
                                                                                        height:(NSUInteger)height * SCALE
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModeShared;
    Renderer *renderer = [view valueForKey:@"renderer"];
    picture = [renderer.device newTextureWithDescriptor:descriptor];
}

void draw_now(void) {
    pending.dirty = false;
    Event event = event_begin("window.drawn");
    Turn turn = turn_begin(cause);
    @autoreleasepool {
        Renderer *renderer = [window_view() valueForKey:@"renderer"];
        frame = app_draw();
        drawing = [renderer.queue commandBuffer];
        [renderer draw:frame into:picture with:drawing];
        [drawing commit];
    }
    turn_end(turn, "draw");
    json_number(&event.fields, "items", (double)frame->count);
    event_end(&event);
}

static NSData *pixels(void) {
    draw_now();
    [drawing waitUntilCompleted];
    NSMutableData *data = [NSMutableData dataWithLength:picture.width * 4 * picture.height];
    [picture getBytes:data.mutableBytes
          bytesPerRow:picture.width * 4
           fromRegion:MTLRegionMake2D(0, 0, picture.width, picture.height)
          mipmapLevel:0];

    return data;
}

bool write_picture(const char *path) {
    NSData *data = pixels();
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate((void *)data.bytes, picture.width, picture.height, 8,
                                                 picture.width * 4, space,
                                                 (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGImageRef image = CGBitmapContextCreateImage(context);
    NSData *png = [[[NSBitmapImageRep alloc] initWithCGImage:image] representationUsingType:NSBitmapImageFileTypePNG
                                                                                  properties:@{}];
    CGImageRelease(image);
    CGContextRelease(context);
    CGColorSpaceRelease(space);

    return [png writeToFile:@(path) atomically:YES];
}

static const Theme *theme(void) {
    return theme_for(frame->background == theme_for(true)->background);
}

static const char *color_name(uint32_t color, bool of_text) {
    const Theme *now = theme();
    const struct {
        const char *name;
        uint32_t color;
    } names[] = {
#include "theme_colors.h"
    };

    for (size_t i = 0; of_text && i < KIND_COUNT; i++) {
        if (now->kinds[i] == color) {
            return kind_name((Kind)i);
        }
    }

    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (names[i].color == color) {
            return names[i].name;
        }
    }

    return NULL;
}

// Characters that touch, or have only spaces between them.
static size_t run_end(size_t first, char *text, size_t room, float *right) {
    const DrawItem *items = frame->items;
    size_t length = 0;
    size_t i = first;
    *right = items[first].x;

    for (; i < frame->count; i++) {
        const DrawItem *item = &items[i];
        float gap = item->x - *right;

        if (item->text_length == 0 || item->icon || item->y != items[first].y || item->color != items[first].color ||
            gap < -1 || gap > 1.5f * item->width || length + item->text_length + 2 > room) {
            break;
        }

        if (gap > 0.5f * item->width) {
            text[length++] = ' ';
        }

        memcpy(text + length, frame->text + item->text, item->text_length);
        length += item->text_length;
        *right = item->x + item->width;
    }

    text[length] = 0;

    return i;
}

static void add_screen(Json *json) {
    char text[4096];
    float right;
    json_open(json, "kinds", '{');

    // Several can have the same colour, and then a text has the name of the first.
    for (size_t i = 0; i < KIND_COUNT; i++) {
        json_text(json, kind_name((Kind)i), color_name(theme()->kinds[i], true));
    }

    json_close(json, '}');
    json_open(json, "texts", '[');

    for (size_t i = 0; i < frame->count;) {
        const DrawItem *item = &frame->items[i];

        if (item->text_length == 0 || item->icon) {
            i++;
            continue;
        }

        size_t end = run_end(i, text, sizeof text, &right);
        json_open(json, NULL, '{');
        json_number(json, "x", item->x);
        json_number(json, "y", item->y);
        json_number(json, "width", right - item->x);
        json_text(json, "text", text);
        json_text(json, "color", color_name(item->color, true));
        json_close(json, '}');
        i = end > i ? end : i + 1;
    }

    json_close(json, ']');
    json_open(json, "icons", '[');

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->icon) {
            json_open(json, NULL, '{');
            json_number(json, "x", item->x);
            json_number(json, "y", item->y);
            json_bytes(json, "name", frame->text + item->text, item->text_length);
            json_close(json, '}');
        }
    }

    json_close(json, ']');
    json_open(json, "boxes", '[');

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->text_length == 0) {
            json_open(json, NULL, '{');
            json_number(json, "x", item->x);
            json_number(json, "y", item->y);
            json_number(json, "width", item->width);
            json_number(json, "height", item->height);
            json_text(json, "color", color_name(item->color, false));
            json_close(json, '}');
        }
    }

    json_close(json, ']');
}

static bool has_ink(const uint32_t *data, const DrawItem *item) {
    size_t left = (size_t)(item->x * SCALE);
    size_t top = (size_t)(item->y * SCALE);
    const uint32_t *corner = data + top * picture.width + left;

    for (size_t y = 0; y < (size_t)(item->height * SCALE); y++) {
        for (size_t x = 0; x < (size_t)(item->width * SCALE); x++) {
            if (corner[y * picture.width + x] != *corner) {
                return true;
            }
        }
    }

    return false;
}

// Such as the text of a tab that goes on under the button beside it.
static bool covered(size_t index) {
    const DrawItem *item = &frame->items[index];
    float x = item->x + item->width / 2;
    float y = item->y + item->height / 2;

    for (size_t i = index + 1; i < frame->count; i++) {
        const DrawItem *other = &frame->items[i];

        if (other->text_length == 0 && (other->color & 0xFF) == 0xFF && x >= other->x && x < other->x + other->width &&
            y >= other->y && y < other->y + other->height) {
            return true;
        }
    }

    return false;
}

// What was drawn, but can't be seen.
static void add_blank(Json *json) {
    NSData *data = pixels();
    size_t checked = 0;
    size_t blank = 0;
    json_open(json, "blank", '[');

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        bool visible = item->x >= 0 && item->y >= 0 && item->x + item->width <= app.width &&
                       item->y + item->height <= app.height;

        if (item->text_length == 0 || !visible) {
            continue;
        }

        checked++;

        if (!has_ink(data.bytes, item) && !covered(i)) {
            blank++;

            if (blank <= 200) {
                json_open(json, NULL, '{');
                json_number(json, "x", item->x);
                json_number(json, "y", item->y);
                json_bytes(json, "text", frame->text + item->text, item->text_length);
                json_flag(json, "icon", item->icon);
                json_close(json, '}');
            }
        }
    }

    json_close(json, ']');
    json_number(json, "blank_count", (double)blank);
    json_number(json, "checked", (double)checked);
}

static void add_menus(Json *json) {
    json_open(json, "menus", '[');

    for (NSMenuItem *menu in NSApp.mainMenu.itemArray) {
        for (NSMenuItem *item in menu.submenu.itemArray) {
            if (item.separatorItem) {
                continue;
            }

            json_open(json, NULL, '{');
            json_text(json, "name", [NSString stringWithFormat:@"%@ > %@", menu.submenu.title, item.title].UTF8String);
            json_text(json, "key", item.keyEquivalent.UTF8String);
            NSEventModifierFlags flags = item.keyEquivalentModifierMask;
            json_flag(json, "command", item.keyEquivalent.length && flags & NSEventModifierFlagCommand);
            json_flag(json, "shift", flags & NSEventModifierFlagShift);
            json_flag(json, "control", flags & NSEventModifierFlagControl);
            json_flag(json, "option", flags & NSEventModifierFlagOption);
            json_flag(json, "enabled", !why_not(item));
            json_text(json, "why_not", why_not(item));
            json_close(json, '}');
        }
    }

    json_close(json, ']');
}

bool answer_from_screen(Json *json, const char *what) {
    if (strcmp(what, "screen") == 0) {
        // Another frame could have what is missing in the one that stays in the window.
        if (!frame || pending.dirty) {
            draw_now();
        }

        json_number(json, "sidebar_cell_width", app.left.view.font.cell_width);
        add_screen(json);
    } else if (strcmp(what, "blank") == 0) {
        add_blank(json);
    } else if (strcmp(what, "menus") == 0) {
        add_menus(json);
    } else if (strcmp(what, "colors") == 0 && current_tab()) {
        describe_colors(json, app.left.syntax, app.left.path, buffer_length(app.left.editor.buffer));
    } else {
        return false;
    }

    return true;
}

bool text_place(const char *words, float *x, float *y) {
    char text[4096];
    float right;
    draw_now();

    // What was drawn last is on top, such as a menu over the sidebar.
    for (size_t i = frame->count; i-- > 0;) {
        const DrawItem *item = &frame->items[i];

        // From every character on, so that words in the middle of a line are found too.
        if (item->text_length > 0 && !item->icon && !covered(i)) {
            run_end(i, text, sizeof text, &right);

            if (strncmp(text, words, strlen(words)) == 0) {
                *x = item->x + item->width / 2;
                *y = item->y + item->height / 2;
                return true;
            }
        }
    }

    return false;
}
