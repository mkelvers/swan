
#include "examples.h"
#include "screen.h"

#import "platform/mac/window/start_view.h"
#import "platform/mac/window/text_input.h"
#import "platform/mac/window/window.h"

#include "app.h"
#include "documents/changes.h"
#include "documents/listing.h"
#include "documents/tabs.h"
#include "git/committed.h"
#include "git/comparison.h"
#include "language/references.h"
#include "sides.h"
#include "sidebar/tracking.h"
#include "view/draw.h"
#include "platform/mac/window/characters.h"
#include "view/file_icons.h"
#include "view/file_list.h"
#include "settings/theming.h"
#include "view/theme.h"

#import <Carbon/Carbon.h>
#import <objc/runtime.h>

static Renderer *renderer;

static NSMutableData *pixels_of(Renderer *drawing, const Frame *frame, size_t width, size_t height) {
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:width
                                                                                        height:height
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModeShared;
    id<MTLTexture> target = [drawing.device newTextureWithDescriptor:descriptor];
    id<MTLCommandBuffer> commands = [drawing.queue commandBuffer];
    [drawing draw:frame into:target with:commands];
    [commands commit];
    [commands waitUntilCompleted];
    CHECK(commands.status == MTLCommandBufferStatusCompleted);

    size_t stride = width * 4;
    NSMutableData *pixels = [NSMutableData dataWithLength:stride * height];
    [target getBytes:pixels.mutableBytes
         bytesPerRow:stride
          fromRegion:MTLRegionMake2D(0, 0, width, height)
         mipmapLevel:0];

    return pixels;
}

static void write_picture(NSString *path, float width, float height, bool dark) {
    // A picture takes many megabytes, which would stay until the program ends.
    @autoreleasepool {
        app_resize(width, height, 2);
        app_set_dark(dark);
        size_t columns = (size_t)width * 2;
        size_t rows = (size_t)height * 2;
        size_t stride = columns * 4;
        NSMutableData *pixels = pixels_of(renderer, app_draw(), columns, rows);
        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef context =
            CGBitmapContextCreate(pixels.mutableBytes, columns, rows, 8, stride, space,
                                  (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
        CGImageRef image = CGBitmapContextCreateImage(context);
        NSData *png = [[[NSBitmapImageRep alloc] initWithCGImage:image] representationUsingType:NSBitmapImageFileTypePNG
                                                                                      properties:@{}];
        CHECK([png writeToFile:path atomically:YES]);
        CGImageRelease(image);
        CGContextRelease(context);
        CGColorSpaceRelease(space);
    }
}

static NSString *line_before_cursor(void) {
    InputContext context = app_input_context();

    return [[NSString alloc] initWithBytes:context.text length:context.selection_start encoding:NSUTF8StringEncoding];
}

static NSEvent *key(NSString *characters, unsigned short code, NSEventModifierFlags flags) {
    return [NSEvent keyEventWithType:NSEventTypeKeyDown
                            location:NSZeroPoint
                       modifierFlags:flags
                           timestamp:0
                        windowNumber:0
                             context:nil
                          characters:characters
         charactersIgnoringModifiers:characters
                           isARepeat:NO
                             keyCode:code];
}

static void test_input_methods(EditorView *view) {
    app_command(COMMAND_DOCUMENT_END);
    app_command(COMMAND_NEWLINE);
    NSRange none = NSMakeRange(NSNotFound, 0);

    // Japanese: typed letters turn into kana, then into the chosen word.
    [view insertText:@"👍" replacementRange:none];
    [view setMarkedText:@"にほ" selectedRange:NSMakeRange(2, 0) replacementRange:none];
    CHECK(view.hasMarkedText && view.markedRange.length == 2);
    CHECK(view.selectedRange.location == view.markedRange.location + 2);
    CHECK([line_before_cursor() isEqualToString:@"👍"]);
    [view insertText:@"日本" replacementRange:none];
    CHECK(!view.hasMarkedText && [line_before_cursor() isEqualToString:@"👍日本"]);

    // Holding a key: the accent replaces the letter before the cursor.
    [view insertText:@"e" replacementRange:none];
    NSRange letter = NSMakeRange(view.selectedRange.location - 1, 1);
    CHECK([[view attributedSubstringForProposedRange:letter actualRange:NULL].string isEqualToString:@"e"]);
    [view insertText:@"é" replacementRange:letter];
    CHECK([line_before_cursor() isEqualToString:@"👍日本é"]);

    // The emoji takes two units, so this checks that both are counted.
    NSUInteger start = view.selectedRange.location - 5;
    [view insertText:@"" replacementRange:NSMakeRange(start, 2)];
    app_command(COMMAND_LINE_END);
    CHECK([line_before_cursor() isEqualToString:@"日本é"]);

    [view keyDown:key(@"\x7F", 51, 0)];
    CHECK([line_before_cursor() isEqualToString:@"日本"]);
    [view keyDown:key(@"a", 0, NSEventModifierFlagControl)];
    CHECK([line_before_cursor() isEqualToString:@""]);
}

static NSData *layout;

static void use_layout(NSString *name) {
    NSString *identifier = [@"com.apple.keylayout." stringByAppendingString:name];
    NSDictionary *wanted = @{(__bridge NSString *)kTISPropertyInputSourceID : identifier};
    NSArray *sources = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)wanted, true));
    CHECK(sources.count == 1);
    TISInputSourceRef source = (__bridge TISInputSourceRef)sources.firstObject;
    layout = (__bridge NSData *)TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData);
    CHECK(layout);
}

static NSString *layout_characters(unsigned short code, NSEventModifierFlags flags) {
    UInt32 modifiers = 0;
    modifiers |= flags & NSEventModifierFlagShift ? shiftKey : 0;
    modifiers |= flags & NSEventModifierFlagControl ? controlKey : 0;
    modifiers |= flags & NSEventModifierFlagOption ? optionKey : 0;
    modifiers |= flags & NSEventModifierFlagCommand ? cmdKey : 0;
    UInt32 dead = 0;
    UniCharCount length = 0;
    UniChar characters[8];
    UCKeyTranslate(layout.bytes, code, kUCKeyActionDown, modifiers >> 8, LMGetKbdType(), kUCKeyTranslateNoDeadKeysMask,
                   &dead, 8, &length, characters);

    return [NSString stringWithCharacters:characters length:length];
}

static void press(EditorView *view, unsigned short code, NSEventModifierFlags flags) {
    [view keyDown:key(layout_characters(code, flags), code, flags)];
}

static int interpreted;

static void test_typing_on_layouts(EditorView *view) {
    NSEventModifierFlags shift = NSEventModifierFlagShift;
    NSEventModifierFlags option = NSEventModifierFlagOption;
    NSEventModifierFlags held[] = {0, shift, option, shift | option};

    for (NSString *name in @[ @"Danish", @"Norwegian", @"Swedish-Pro", @"Finnish", @"Icelandic", @"Faroese" ]) {
        use_layout(name);

        for (int i = 0; i < 4; i++) {
            for (unsigned short code = 0; code <= kVK_ANSI_Grave; code++) {
                if (code == kVK_Return || code == kVK_Tab) {
                    continue;
                }

                interpreted = 0;
                press(view, code, held[i]);
                CHECK(interpreted == 1);
            }
        }
    }
}

static void test_signs_on_layouts(EditorView *view) {
    app_command(COMMAND_LINE_END);
    NSEventModifierFlags command = NSEventModifierFlagCommand;
    NSEventModifierFlags option = NSEventModifierFlagOption;
    NSEventModifierFlags control = NSEventModifierFlagControl;

    for (NSString *name in @[ @"Danish", @"Norwegian", @"Swedish-Pro", @"Finnish" ]) {
        use_layout(name);
        app_command(COMMAND_ZOOM_RESET);
        float height = app_cursor_box().height;
        press(view, kVK_ANSI_Minus, command); // The + key.
        CHECK(app_cursor_box().height > height);
        press(view, kVK_ANSI_0, command);
        CHECK(app_cursor_box().height == height);
        press(view, kVK_ANSI_Slash, command); // The - key.
        CHECK(app_cursor_box().height < height);
        press(view, kVK_ANSI_0, command);

        // This layout needs Option for [ and ]. VS Code also wants Control.
        NSString *line = line_before_cursor();
        press(view, kVK_ANSI_9, command | option);
        CHECK(line_before_cursor().length > line.length);
        press(view, kVK_ANSI_8, command | option);
        CHECK([line_before_cursor() isEqualToString:line]);
        press(view, kVK_ANSI_9, command | option | control);
        CHECK(line_before_cursor().length > line.length);
        press(view, kVK_ANSI_8, command | option | control);
        CHECK([line_before_cursor() isEqualToString:line]);
    }

    // This layout types plain letters with Option, and those must not select the line.
    use_layout(@"Bulgarian");
    press(view, kVK_ANSI_L, command | option);
    CHECK(app_input_context().selection_start == app_input_context().selection_end);
}

static void test_letters_on_layouts(EditorView *view) {
    for (NSString *name in @[ @"Russian", @"Greek", @"DVORAK-QWERTYCMD" ]) {
        use_layout(name);
        app_command(COMMAND_LINE_END);
        NSString *line = line_before_cursor();
        press(view, kVK_ANSI_A, NSEventModifierFlagControl);
        CHECK(line_before_cursor().length == 0);
        press(view, kVK_ANSI_RightBracket, NSEventModifierFlagCommand);
        app_command(COMMAND_LINE_END);
        CHECK(line_before_cursor().length > line.length);
        press(view, kVK_ANSI_LeftBracket, NSEventModifierFlagCommand);
        CHECK([line_before_cursor() isEqualToString:line]);
    }
}

static void test_layouts(EditorView *view) {
    Method characters = class_getInstanceMethod(NSEvent.class, @selector(charactersByApplyingModifiers:));
    Method interpret = class_getInstanceMethod(EditorView.class, @selector(interpretKeyEvents:));
    IMP characters_before =
        method_setImplementation(characters, imp_implementationWithBlock(^(NSEvent *event, NSEventModifierFlags flags) {
                                     return layout_characters(event.keyCode, flags);
                                 }));
    IMP interpret_before =
        method_setImplementation(interpret, imp_implementationWithBlock(^(id self, NSArray<NSEvent *> *events) {
                                     interpreted++;
                                 }));
    test_typing_on_layouts(view);
    test_signs_on_layouts(view);
    test_letters_on_layouts(view);
    method_setImplementation(characters, characters_before);
    method_setImplementation(interpret, interpret_before);
}

static void test_dead_keys(EditorView *view) {
    __block SEL reported;
    Method interpret = class_getInstanceMethod(EditorView.class, @selector(interpretKeyEvents:));
    IMP before = method_setImplementation(
        interpret, imp_implementationWithBlock(^(EditorView *self, NSArray<NSEvent *> *events) {
            [self insertText:@"´" replacementRange:NSMakeRange(NSNotFound, 0)];

            if (reported) {
                [self doCommandBySelector:reported];
            }
        }));
    app_command(COMMAND_DOCUMENT_END);
    app_command(COMMAND_NEWLINE);

    app_compose("´", 2, 2);
    reported = @selector(deleteBackward:);
    [view keyDown:key(@"\x7F", kVK_Delete, 0)];
    CHECK([line_before_cursor() isEqualToString:@""]);

    app_compose("´", 2, 2);
    reported = @selector(moveLeft:);
    [view keyDown:key(@"\uF702", kVK_LeftArrow, 0)];
    CHECK([line_before_cursor() isEqualToString:@""]);

    app_command(COMMAND_LINE_END);
    app_compose("´", 2, 2);
    reported = NULL;
    [view keyDown:key(@"\uF702", kVK_LeftArrow, NSEventModifierFlagCommand)];
    CHECK([line_before_cursor() isEqualToString:@""]);

    app_command(COMMAND_LINE_END);
    app_compose("´", 2, 2);
    [view keyDown:key(@"\r", kVK_Return, 0)];
    CHECK([line_before_cursor() isEqualToString:@"´´´"]);

    app_command(COMMAND_DELETE_LINE_LEFT);
    app_command(COMMAND_DELETE_LEFT);
    method_setImplementation(interpret, before);
}

static NSArray<NSString *> *recovery_files(NSString *folder) {
    NSString *path = [folder stringByAppendingPathComponent:@"Library/Application Support/Swan/Recovery"];
    NSArray *names = [NSFileManager.defaultManager contentsOfDirectoryAtPath:path error:NULL];

    return [names filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"self ENDSWITH '.txt'"]];
}

static void wait_for(double seconds) {
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

static bool soon(bool (^condition)(void)) {
    for (int i = 0; i < 1000 && !condition(); i++) {
        wait_for(0.01);
    }

    return condition();
}

static bool asked_to_draw;

static void note_request(id view, SEL selector, BOOL needed) {
    asked_to_draw |= needed;
}

static void test_window_draws(void) {
    static int draws;
    Method method = class_getInstanceMethod(Renderer.class, @selector(draw:into:with:));
    typedef void (*Draw)(id, SEL, const Frame *, id, id);
    Draw original = (Draw)method_getImplementation(method);
    IMP counting = imp_implementationWithBlock(^(id self, const Frame *frame, id target, id commands) {
        draws++;
        original(self, @selector(draw:into:with:), frame, target, commands);
    });
    method_setImplementation(method, counting);
    [window_view() displayIfNeeded];
    CHECK(draws == 1);
    method_setImplementation(method, (IMP)original);

    // Without a screen, AppKit itself never forgets that a view needs to be drawn.
    Method request = class_getInstanceMethod(NSView.class, @selector(setNeedsDisplay:));
    CHECK(class_addMethod(EditorView.class, @selector(setNeedsDisplay:), (IMP)note_request, method_getTypeEncoding(request)));
    platform_redraw();
    CHECK(asked_to_draw);
    class_replaceMethod(EditorView.class, @selector(setNeedsDisplay:), method_getImplementation(request),
                        method_getTypeEncoding(request));
}

static StartView *start_view(void) {
    for (NSView *view in window_view().subviews) {
        if ([view isKindOfClass:StartView.class]) {
            return (StartView *)view;
        }
    }

    return nil;
}

@interface StartView (Animation)
- (void)animate:(CADisplayLink *)link;
@end

@interface Tick : NSObject
@property(readonly) CFTimeInterval duration;
@end

@implementation Tick
- (CFTimeInterval)duration {
    return 1.0 / 60;
}
@end

static bool lifts_to(StartView *start, double lift) {
    return soon(^bool {
        // Without a screen, nothing ticks.
        if ([start valueForKey:@"animation"]) {
            [start animate:(CADisplayLink *)[Tick new]];
        }

        return [[start valueForKey:@"lift"] doubleValue] == lift && ![start valueForKey:@"animation"];
    });
}

static bool panel_opened;

@interface Panel : NSObject
@property BOOL canChooseDirectories;
@end

@implementation Panel
- (NSModalResponse)runModal {
    panel_opened = true;
    CHECK(self.canChooseDirectories);

    return NSModalResponseCancel;
}
@end

static id open_panel(id class, SEL selector) {
    return [Panel new];
}

static void test_start_view(NSString *folder) {
    NSWindow *window = window_view().window;
    StartView *start = start_view();
    CHECK(start && window.titleVisibility == NSWindowTitleHidden);
    CHECK([start.accessibilityLabel isEqualToString:@"Open"]);
    CHECK([[start valueForKey:@"shapes"] count] == 5);
    CHECK(window.firstResponder == window_view());
    CHECK([window.backgroundColor isEqual:color_from(theme_for(is_dark())->background)]);

    NSSize sizes[] = {{900, 640}, {360, 172}, {900, 640}};

    for (int i = 0; i < 3; i++) {
        [window setContentSize:sizes[i]];
        NSRect bounds = window_view().bounds;
        CHECK(NSContainsRect(bounds, start.frame) && fabs(NSMidX(start.frame) - NSMidX(bounds)) <= 1);
    }

    bool still = NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
    [start mouseEntered:[NSEvent new]];
    CHECK(still || [[start valueForKey:@"lift"] doubleValue] < 1);
    CHECK(lifts_to(start, 1));

    [start mouseExited:[NSEvent new]];
    CHECK(lifts_to(start, 0));

    Method panel = class_getClassMethod(NSOpenPanel.class, @selector(openPanel));
    IMP before = method_setImplementation(panel, (IMP)open_panel);
    [start performClick:nil];
    method_setImplementation(panel, before);
    CHECK(panel_opened && start_view());

    app_open(folder.fileSystemRepresentation);
    CHECK(!start_view() && window.titleVisibility == NSWindowTitleVisible);
    CHECK([window.backgroundColor isEqual:color_from(theme_for(is_dark())->title_bar)]);
    CHECK([window.title isEqualToString:folder.lastPathComponent]);
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@"" action:@selector(runCommand:) keyEquivalent:@""];
    item.tag = COMMAND_SAVE;
    CHECK(![(id)window_view() validateMenuItem:item]);
    item.tag = COMMAND_OPEN;
    CHECK([(id)window_view() validateMenuItem:item]);
}

static void change(NSString *folder, const char *script);

static void write_settings(NSString *folder, NSString *text) {
    NSString *path = [folder stringByAppendingPathComponent:@".swan/settings.toml"];
    CHECK([text writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
}

static bool becomes_dark(bool dark) {
    for (int i = 0; i < 100 && is_dark() != dark; i++) {
        wait_for(0.05);
    }

    uint32_t color = theme_for(dark)->background;

    return is_dark() == dark &&
           [window_view().window.backgroundColor isEqual:color_from(color)];
}

static bool becomes(NSString *path, NSString *text) {
    return soon(^bool {
        NSString *saved = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL];

        return [saved isEqualToString:text];
    });
}

static bool shows_colors(uint32_t background, uint32_t title_bar) {
    return soon(^bool {
        NSColor *behind = app_has_start() ? color_from(background) : color_from(title_bar);

        return app_draw()->background == background && [window_view().window.backgroundColor isEqual:behind];
    });
}

static void test_themes(NSString *folder) {
    bool dark = is_dark();
    uint32_t background = theme_for(dark)->background;
    uint32_t title_bar = theme_for(dark)->title_bar;
    NSString *themes = [folder stringByAppendingPathComponent:@".swan/themes"];
    NSString *path = [themes stringByAppendingPathComponent:@"night.toml"];
    write_settings(folder, @"theme = \"Night\"\nappearance = \"light\"\n");
    CHECK([NSFileManager.defaultManager createDirectoryAtPath:themes
                                  withIntermediateDirectories:YES
                                                   attributes:nil
                                                        error:NULL]);
    CHECK([@"name = \"Night\"\n[dark]\nwindow.background = \"#010203\"\n" writeToFile:path
                                                                          atomically:YES
                                                                            encoding:NSUTF8StringEncoding
                                                                               error:NULL]);
    CHECK(shows_colors(0x010203FF, theme_for(true)->title_bar) && is_dark());
    // Both have to be right in the same frame, before the system tells the view.
    preview_theme("Swan");
    CHECK(app_draw()->background == own_theme()->light.background && !is_dark());
    preview_theme(NULL);
    CHECK(app_draw()->background == 0x010203FF && is_dark());
    CHECK([@"name = \"Night\"\n[dark]\nwindow.background = \"#030201\"\n" writeToFile:path
                                                                          atomically:YES
                                                                            encoding:NSUTF8StringEncoding
                                                                               error:NULL]);
    CHECK(shows_colors(0x030201FF, theme_for(true)->title_bar));
    CHECK([NSFileManager.defaultManager removeItemAtPath:themes error:NULL]);
    CHECK([NSFileManager.defaultManager removeItemAtPath:[folder stringByAppendingPathComponent:@".swan/settings.toml"]
                                                   error:NULL]);
    CHECK(shows_colors(background, title_bar) && is_dark() == dark);
}

// The file changes as if another program saved it.
static void test_settings(NSString *folder) {
    bool dark = is_dark();
    write_settings(folder, @"appearance = \"dark\"\n");
    CHECK(becomes_dark(true));
    write_settings(folder, @"appearance = \"light\"\nfont_size = 20\n");
    CHECK(becomes_dark(false) && app.font_size == 20);
    app_command(COMMAND_ZOOM_RESET);
    NSString *path = [folder stringByAppendingPathComponent:@".swan/settings.toml"];
    CHECK(becomes(path, @"appearance = \"light\"\nfont_size = 13\n"));

    NSString *elsewhere = [folder stringByAppendingPathComponent:@"elsewhere"];
    change(folder, "mkdir \"$1/elsewhere\" && mv \"$1/.swan/settings.toml\" \"$1/elsewhere/mine.toml\" && "
                   "ln -s ../elsewhere/mine.toml \"$1/.swan/settings.toml\"");
    wait_for(1);
    NSString *mine = [elsewhere stringByAppendingPathComponent:@"mine.toml"];
    CHECK([@"appearance = \"dark\"\n" writeToFile:mine atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
    CHECK(becomes_dark(true));
    app_command(COMMAND_ZOOM_IN);
    CHECK(becomes(mine, @"appearance = \"dark\"\nfont_size = 14\n"));
    CHECK([NSFileManager.defaultManager destinationOfSymbolicLinkAtPath:path error:NULL]);
    app_command(COMMAND_ZOOM_RESET);
    CHECK(becomes(mine, @"appearance = \"dark\"\nfont_size = 13\n"));
    CHECK([NSFileManager.defaultManager removeItemAtPath:path error:NULL]);

    for (int i = 0; i < 100 && NSApp.appearance; i++) {
        wait_for(0.05);
    }

    CHECK(!NSApp.appearance && becomes_dark(dark));
}

static void click(float x, float y) {
    NSWindow *window = window_view().window;
    NSEvent *event = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                        location:[window_view() convertPoint:NSMakePoint(x, y) toView:nil]
                                   modifierFlags:0
                                       timestamp:0
                                    windowNumber:window.windowNumber
                                         context:nil
                                     eventNumber:0
                                      clickCount:1
                                        pressure:1];
    // The window isn't on screen, so it would ignore the event.
    [window_view() mouseDown:event];
    [window_view() mouseUp:event];
}

static NSString *current_name(void) {
    return @(app.left.path ?: "").lastPathComponent;
}

static void test_tab_clicks(NSString *folder) {
    NSWindow *window = window_view().window;
    [window_view() syncWithWindow];
    NSString *other = [folder stringByAppendingPathComponent:@"other.txt"];
    CHECK([@"text\n" writeToFile:other atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
    app_open(other.fileSystemRepresentation);
    CHECK([current_name() isEqualToString:@"other.txt"]);

    // The × of the first tab is at its end, which is where the second one begins.
    float cell = [renderer loadFont:13 scale:2].cell_width;
    float width = ceilf(8 * cell) + 2 * (ceilf(cell) + 14);
    float left = app.left.x;
    CHECK(left > 0);
    click(left + width / 2, 15);
    CHECK([current_name() isEqualToString:@"sample.c"]);
    click(left + width + width / 2, 15);
    CHECK([current_name() isEqualToString:@"other.txt"]);
    click(left + width + ceilf(9 * cell) + 2 * (ceilf(cell) + 14) - 10, 15);
    CHECK([current_name() isEqualToString:@"sample.c"] && app_close_tab());
    CHECK([window.title isEqualToString:folder.lastPathComponent]);
}

static NSEvent *mouse_event(NSEventType type, float x, float y) {
    return [NSEvent mouseEventWithType:type
                              location:[window_view() convertPoint:NSMakePoint(x, y) toView:nil]
                         modifierFlags:0
                             timestamp:0
                          windowNumber:window_view().window.windowNumber
                               context:nil
                           eventNumber:0
                            clickCount:1
                              pressure:1];
}

static float middle_of_row(int row) {
    float height = file_row_height(&app.left.view);

    return FILE_LIST_PADDING + ((float)row + 0.5f) * height;
}

static void drag_back(float edge) {
    app_mouse_down(app.left.x, 200, 1, false);
    app_mouse_drag(edge, 200);
    app_mouse_up();
}

static void test_undo_during_drag(void) {
    EditorView *view = window_view();
    app_command(COMMAND_NEW);
    [view syncWithWindow];
    [view insertText:@"abcdefgh" replacementRange:NSMakeRange(NSNotFound, 0)];
    CHECK([line_before_cursor() isEqualToString:@"abcdefgh"]);
    Box box = app_cursor_box();
    float y = box.y + box.height / 2;
    [view mouseDown:mouse_event(NSEventTypeLeftMouseDown, box.x + 1, y)];
    [view keyDown:key(@"z", kVK_ANSI_Z, NSEventModifierFlagCommand)];
    CHECK([line_before_cursor() isEqualToString:@""]);
    [view mouseDragged:mouse_event(NSEventTypeLeftMouseDragged, box.x - 20, y)];
    [view mouseDragged:mouse_event(NSEventTypeLeftMouseDragged, box.x - 20, 5000)];
    wait_for(0.1);
    [view insertText:@"x" replacementRange:NSMakeRange(NSNotFound, 0)];
    CHECK([line_before_cursor() isEqualToString:@"x"]);
    [view mouseUp:mouse_event(NSEventTypeLeftMouseUp, box.x - 20, y)];
    app_command(COMMAND_UNDO);
    CHECK(app_close_tab());
}

static NSString *make_project(NSString *folder) {
    NSString *project = [folder stringByAppendingPathComponent:@"lighthouse"];
    NSArray *names = @[
        @".gitignore", @"docs/guide.md", @"docs/plans/lamp.md", @"README.md", @"src/lamp/lamp.c",
        @"src/lamp/lamp.h", @"src/main.c", @"src/a much longer name than there is room for.c", @"tests/test_lamp.c",
        @"justfile", @"Ærø 灯台.txt", @"zig-out/lamp.o", @"trace.log"
    ];

    for (NSString *name in names) {
        NSString *path = [project stringByAppendingPathComponent:name];
        NSString *text = [name hasSuffix:@".h"] ? @"#pragma once\n\nvoid light(int turns);\n"
                                                : @"#include \"lamp/lamp.h\"\n\nint main(void) {\n    light(3);\n}\n";
        text = [name isEqualToString:@".gitignore"] ? @"/zig-out\n*.log\n" : text;
        CHECK([NSFileManager.defaultManager createDirectoryAtPath:path.stringByDeletingLastPathComponent
                                      withIntermediateDirectories:YES
                                                       attributes:nil
                                                            error:NULL]);
        CHECK([text writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
    }

    const char *path = project.fileSystemRepresentation;
    CHECK(platform_run((const char *const[]){"git", "init", "--quiet", path, NULL}));
    CHECK(platform_run((const char *const[]){"git", "-C", path, "add", "--all", NULL}));
    CHECK(platform_run((const char *const[]){"git", "-C", path, "-c", "user.name=test", "-c",
                                             "user.email=test@example.com", "-c", "commit.gpgsign=false", "commit",
                                             "--quiet", "--message=test", NULL}));

    CHECK([@"#include \"lamp/lamp.h\"\n\nint main(void) {\n    light(4);\n    return 0;\n}\n"
          writeToFile:[project stringByAppendingPathComponent:@"src/main.c"]
           atomically:YES
             encoding:NSUTF8StringEncoding
                error:NULL]);
    CHECK([@"" writeToFile:[project stringByAppendingPathComponent:@"src/new.c"]
                atomically:YES
                  encoding:NSUTF8StringEncoding
                     error:NULL]);

    return project;
}

static bool has_row_in(uint32_t color) {
    const Frame *frame = app_draw();

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];

        if (item->text_length > 0 && item->x < app.left.x && item->color == color) {
            return true;
        }
    }

    return false;
}

static void wait_for_row_in(uint32_t color) {
    for (int i = 0; i < 100 && !has_row_in(color); i++) {
        wait_for(0.05);
    }

    CHECK(has_row_in(color));
}

static void test_sidebar(NSString *folder) {
    NSString *project = make_project(folder);
    app_open(project.fileSystemRepresentation);
    [window_view() syncWithWindow];
    app_set_dark(false);

    wait_for_row_in(theme_for(false)->muted);
    // The rows are docs, src, tests and zig-out, and then the files.
    float row = file_row_height(&app.left.view);
    click(30, FILE_LIST_PADDING + 1.5f * row);
    write_picture([folder stringByAppendingPathComponent:@"sidebar empty.png"], 900, 420, true);
    [window_view() syncWithWindow];
    click(60, FILE_LIST_PADDING + 2.5f * row);
    // Now lamp.c, lamp.h and the long name are above main.c.
    click(60, FILE_LIST_PADDING + 6.5f * row);
    CHECK([current_name() isEqualToString:@"main.c"]);
    CHECK([window_view().window.title isEqualToString:@"lighthouse"]);
    click(60, middle_of_row(3));
    CHECK([current_name() isEqualToString:@"lamp.c"]);
    click(60, middle_of_row(6));
    CHECK([current_name() isEqualToString:@"main.c"]);

    float edge = app.left.x;
    [window_view() mouseMoved:mouse_event(NSEventTypeMouseMoved, edge, 200)];
    CHECK(NSCursor.currentCursor == NSCursor.resizeLeftRightCursor);
    [window_view() mouseDown:mouse_event(NSEventTypeLeftMouseDown, edge, 200)];
    [window_view() mouseDragged:mouse_event(NSEventTypeLeftMouseDragged, edge + 60, 200)];
    [window_view() mouseUp:mouse_event(NSEventTypeLeftMouseUp, edge + 60, 200)];
    CHECK(app.left.x == edge + 60);
    [window_view() mouseMoved:mouse_event(NSEventTypeMouseMoved, edge, 200)];
    CHECK(NSCursor.currentCursor == NSCursor.arrowCursor);
    drag_back(edge);

    app_mouse_move(60, middle_of_row(4));
    app_set_dark(false);
    wait_for_row_in(theme_for(false)->added);
    write_picture([folder stringByAppendingPathComponent:@"sidebar dark.png"], 900, 420, true);
    write_picture([folder stringByAppendingPathComponent:@"sidebar light.png"], 900, 420, false);
    app_mouse_leave();
    write_picture([folder stringByAppendingPathComponent:@"sidebar narrow.png"], 360, 200, true);

    app_open(folder.fileSystemRepresentation);
    [window_view() syncWithWindow];
}

static void change(NSString *folder, const char *script) {
    CHECK(platform_run((const char *const[]){"sh", "-c", script, "sh", folder.fileSystemRepresentation, NULL}));
}

static void test_line_marks(NSString *folder) {
    NSString *project = [folder stringByAppendingPathComponent:@"marks"];
    change(project, "mkdir \"$1\" && cd \"$1\" && seq -f 'int line_%g;' 200 > a.c && git init --quiet && git add a.c && "
                    "git -c user.name=test -c user.email=test@example.com -c commit.gpgsign=false commit --quiet "
                    "--message=test && awk 'NR == 9 || (NR >= 120 && NR <= 150) { next } "
                    "NR == 4 || NR == 5 || (NR >= 170 && NR <= 180) { sub(\"int\", \"long\") } { print } "
                    "NR == 12 { print \"int new;\\nint newer;\" }' a.c > b.c && mv b.c a.c");
    app_open(project.fileSystemRepresentation);
    app_open([project stringByAppendingPathComponent:@"a.c"].fileSystemRepresentation);
    [window_view() syncWithWindow];
    app_draw();
    wait_for(0.5);
    app_mouse_leave();
    write_picture([folder stringByAppendingPathComponent:@"marks light.png"], 700, 420, false);
    write_picture([folder stringByAppendingPathComponent:@"marks dark.png"], 700, 420, true);
    float bar = app.left.y + view_line_top(&app.left.view, 3) + 2;
    app_mouse_down(app.left.x + 2, bar, 1, false);
    app_mouse_up();
    app_draw();
    app_mouse_leave();
    CHECK(app.left.view.gap_rows == 2);
    write_picture([folder stringByAppendingPathComponent:@"old lines light.png"], 700, 420, false);
    write_picture([folder stringByAppendingPathComponent:@"old lines dark.png"], 700, 420, true);
    change(project, "cd \"$1\" && printf 'int main(void) {\\n    return 0; // new\\n}\\n' > new.c");
    show_changes(SINCE_COMMIT);
    CHECK(soon(^bool { return current_listing(); }));
    app_mouse_leave();
    write_picture([folder stringByAppendingPathComponent:@"changes light.png"], 700, 520, false);
    write_picture([folder stringByAppendingPathComponent:@"changes dark.png"], 700, 520, true);
    app_open(folder.fileSystemRepresentation);
    [window_view() syncWithWindow];
}

static Listing *made;

static void take_list(Listing *list) {
    made = list;
}

static Listing *list_uses(NSString *project, size_t first, size_t count) {
    static const char *const names[] = {"boiler.c", "burner.c", "engine.c", "kettle.c", "whistle.c"};
    static const char name[] = "open_valve";
    ReferenceList list = {
        .places = calloc(count * 4, sizeof(Reference)), .paths = calloc(count, sizeof(char *)), .path_count = count,
    };

    for (size_t i = 0; i < count; i++) {
        NSString *path = [project stringByAppendingPathComponent:@(names[first + i])];
        NSString *text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
        list.paths[i] = strdup(path.fileSystemRepresentation);
        size_t line = 0;

        for (NSString *row in [text componentsSeparatedByString:@"\n"]) {
            NSUInteger start = [row rangeOfString:@(name)].location;

            if (start != NSNotFound) {
                CHECK(list.count < count * 4);
                Position from = {line, start};
                Position to = {line, start + sizeof name - 1};
                list.places[list.count++] = (Reference){list.paths[i], from, to, false};
            }

            line++;
        }
    }

    made = NULL;
    Buffer *notes = buffer_new(NULL, 0);
    list_references(name, [project stringByAppendingPathComponent:@"notes.txt"].fileSystemRepresentation, notes, list,
                    take_list);
    CHECK(soon(^bool { return made; }));
    buffer_free(notes);

    return made;
}

static void test_growing_list(NSString *folder) {
    NSString *project = [folder stringByAppendingPathComponent:@"uses"];
    change(project, "mkdir \"$1\" && cd \"$1\" && for name in boiler burner engine kettle whistle; do printf '"
                    "#include \"valve.h\"\n\nvoid start_%s(Valve *valve, int pressure) {\n    int limit = 40;\n\n"
                    "    if (pressure > limit) {\n        open_valve(valve, pressure - limit); // Lets the steam out.\n"
                    "    }\n}\n\nvoid stop_%s(Valve *valve) {\n    open_valve(valve, 0);\n}\n' $name $name > $name.c; done && "
                    "touch notes.txt");
    app_open(project.fileSystemRepresentation);
    app_open([project stringByAppendingPathComponent:@"notes.txt"].fileSystemRepresentation);
    [window_view() syncWithWindow];
    app_resize(700, 620, 2);
    show_listing(list_uses(project, 2, 2));
    mark_listing(true);
    app_command(COMMAND_DOWN);
    app_mouse_leave();
    write_picture([folder stringByAppendingPathComponent:@"uses unfinished light.png"], 700, 620, false);
    write_picture([folder stringByAppendingPathComponent:@"uses unfinished dark.png"], 700, 620, true);
    float height = app_cursor_box().y;
    renew_listing(list_uses(project, 0, 5));
    mark_listing(false);
    app_draw();
    CHECK(app_cursor_box().y == height && app.left.view.scroll_y > 0);
    write_picture([folder stringByAppendingPathComponent:@"uses in place light.png"], 700, 620, false);
    write_picture([folder stringByAppendingPathComponent:@"uses in place dark.png"], 700, 620, true);
    app_command(COMMAND_DOCUMENT_END);
    write_picture([folder stringByAppendingPathComponent:@"uses finished light.png"], 700, 620, false);
    write_picture([folder stringByAppendingPathComponent:@"uses finished dark.png"], 700, 620, true);
    app_open(folder.fileSystemRepresentation);
    [window_view() syncWithWindow];
}

static NSPasteboard *own_clipboard;

static NSPasteboard *give_own_clipboard(id self, SEL selector) {
    return own_clipboard;
}

static void test_text_clipboard(void) {
    static const char damaged[] = "caf\xE9 é漢😀 \xE2\x82 end";
    platform_copy(damaged, sizeof damaged - 1);
    NSString *copied = [own_clipboard stringForType:NSPasteboardTypeString];
    CHECK([copied isEqualToString:@"caf\uFFFD é漢😀 \uFFFD\uFFFD end"]);
    size_t length;
    char *pasted = platform_paste(&length);
    CHECK(length == sizeof damaged - 1 && memcmp(pasted, damaged, length) == 0);
    free(pasted);

    platform_copy("é", 2);
    pasted = platform_paste(&length);
    CHECK(length == 2 && memcmp(pasted, "é", 2) == 0);
    free(pasted);

    static const char *const marked[] = {"\xEF\xBB\xBF" "two\n", "\xEF\xBB\xBF", "\xEF\xBB\xBF\xEF\xBB\xBF" "é",
                                         "\xEF\xBB\xBF\xE9"};

    for (size_t i = 0; i < sizeof marked / sizeof *marked; i++) {
        platform_copy(marked[i], strlen(marked[i]));
        pasted = platform_paste(&length);
        CHECK(length == strlen(marked[i]) && memcmp(pasted, marked[i], length) == 0);
        free(pasted);
    }
}

static void test_file_clipboard(NSString *folder) {
    NSString *file = [folder stringByAppendingPathComponent:@"ærø 漢字 #1?.txt"];
    CHECK([@"text" writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
    size_t count;
    bool cut;
    CHECK(!platform_has_files() && !platform_paste_files(&count, &cut));
    const char *paths[] = {file.fileSystemRepresentation, folder.fileSystemRepresentation};
    platform_copy_files(paths, 2, true);
    CHECK(platform_has_files());
    char **pasted = platform_paste_files(&count, &cut);
    CHECK(pasted && count == 2 && cut && strcmp(pasted[0], paths[0]) == 0 && strcmp(pasted[1], paths[1]) == 0);
    free(pasted[0]);
    free(pasted[1]);
    free(pasted);

    [own_clipboard clearContents];
    [own_clipboard writeObjects:@[ [NSURL fileURLWithPath:file] ]];
    pasted = platform_paste_files(&count, &cut);
    CHECK(pasted && count == 1 && !cut);
    free(pasted[0]);
    free(pasted);
    platform_copy("text", 4);
    CHECK(!platform_has_files());
    platform_copy_files(NULL, 0, false);
    CHECK(!platform_has_files() && !platform_paste_files(&count, &cut));

    char *where;
    char error[ERROR_LIMIT];
    CHECK(platform_trash(file.fileSystemRepresentation, &where, error));
    CHECK(![NSFileManager.defaultManager fileExistsAtPath:file] && platform_stamp(where).size == 4);
    // The trash is the user's own, so the test takes its file out again.
    CHECK(platform_rename(where, file.fileSystemRepresentation, error));
    free(where);
    CHECK([NSFileManager.defaultManager removeItemAtPath:file error:NULL]);
    CHECK(!platform_trash(file.fileSystemRepresentation, &where, error) && *error);
    change(file, "mkdir \"$1\" && touch \"$1/inside\"");
    CHECK(platform_trash(file.fileSystemRepresentation, &where, error) && platform_is_folder(where));
    CHECK(platform_rename(where, file.fileSystemRepresentation, error));
    free(where);
    CHECK([NSFileManager.defaultManager fileExistsAtPath:[file stringByAppendingPathComponent:@"inside"]]);
}

static void test_clipboard(NSString *folder) {
    // The user keeps what they have copied.
    own_clipboard = [NSPasteboard pasteboardWithUniqueName];
    Method general = class_getClassMethod(NSPasteboard.class, @selector(generalPasteboard));
    IMP before = method_setImplementation(general, (IMP)give_own_clipboard);
    test_file_clipboard(folder);
    test_text_clipboard();
    method_setImplementation(general, before);
    [own_clipboard releaseGlobally];
}

static void right_click(float x, float y) {
    [window_view() rightMouseDown:mouse_event(NSEventTypeRightMouseDown, x, y)];
}

static void test_changing_files(NSString *folder) {
    NSString *project = [folder stringByAppendingPathComponent:@"changing"];
    change(project, "mkdir -p \"$1/docs\" \"$1/src\" && cd \"$1\" && touch src/app.c src/app.h README.md Makefile");
    app_open(project.fileSystemRepresentation);
    app_resize(700, 420, 2); // Another size would close the menu later.
    click(30, middle_of_row(1));
    right_click(60, middle_of_row(1));
    [window_view() keyDown:key(@"\uF701", 125, 0)];
    write_picture([folder stringByAppendingPathComponent:@"menu dark.png"], 700, 420, true);
    write_picture([folder stringByAppendingPathComponent:@"menu light.png"], 700, 420, false);
    [window_view() keyDown:key(@"\r", 36, 0)];
    app_text("hello.c", 7, NO_REPLACEMENT, NO_REPLACEMENT);
    write_picture([folder stringByAppendingPathComponent:@"name dark.png"], 700, 420, true);
    app_command(COMMAND_SELECT_ALL);
    app_text("app.c", 5, NO_REPLACEMENT, NO_REPLACEMENT);
    write_picture([folder stringByAppendingPathComponent:@"name taken dark.png"], 700, 420, true);
    write_picture([folder stringByAppendingPathComponent:@"name taken light.png"], 700, 420, false);
    app_command(COMMAND_SELECT_ALL);
    app_text("hello.c", 7, NO_REPLACEMENT, NO_REPLACEMENT);
    [window_view() syncWithWindow];
    [window_view() keyDown:key(@"\r", 36, 0)];
    CHECK([current_name() isEqualToString:@"hello.c"]);
    CHECK([NSFileManager.defaultManager fileExistsAtPath:[project stringByAppendingPathComponent:@"src/hello.c"]]);

    app_follow(60, middle_of_row(2));
    app_follow(60, middle_of_row(3));
    [window_view() mouseDown:mouse_event(NSEventTypeLeftMouseDown, 60, middle_of_row(2))];
    [window_view() mouseDragged:mouse_event(NSEventTypeLeftMouseDragged, 80, middle_of_row(0))];
    write_picture([folder stringByAppendingPathComponent:@"files dragged dark.png"], 700, 420, true);
    write_picture([folder stringByAppendingPathComponent:@"files dragged light.png"], 700, 420, false);
    [window_view() syncWithWindow];
    [window_view() mouseUp:mouse_event(NSEventTypeLeftMouseUp, 80, middle_of_row(0))];
    CHECK([NSFileManager.defaultManager fileExistsAtPath:[project stringByAppendingPathComponent:@"docs/app.c"]]);
    [window_view() keyDown:key(@"z", 6, NSEventModifierFlagCommand)];
    CHECK([NSFileManager.defaultManager fileExistsAtPath:[project stringByAppendingPathComponent:@"src/app.c"]]);
    app_open(folder.fileSystemRepresentation);
    [window_view() syncWithWindow];
}

static bool lists_soon(const char *name, uint32_t color) {
    for (int i = 0; i < 100; i++) {
        const Frame *frame = app_draw();
        size_t length = strlen(name);

        for (size_t j = 0; j + length <= frame->count; j++) {
            size_t matched = 0;

            while (matched < length && frame->items[j + matched].text_length == 1 &&
                   frame->items[j + matched].color == color && frame->items[j + matched].x < app.left.x &&
                   frame->text[frame->items[j + matched].text] == name[matched]) {
                matched++;
            }

            if (matched == length) {
                return true;
            }
        }

        wait_for(0.05);
    }

    return false;
}

static void test_watching(NSString *folder) {
    NSString *project = [folder stringByAppendingPathComponent:@"wätched"];
    NSString *link = [folder stringByAppendingPathComponent:@"link"];
    change(project, "mkdir -p \"$1/sub\" && git init --quiet \"$1\" && touch \"$1/first\"");
    CHECK([NSFileManager.defaultManager createSymbolicLinkAtPath:link withDestinationPath:project error:NULL]);

    // For a link, the system reports other paths than those that were opened.
    for (NSString *path in @[ project, link ]) {
        app_open(path.fileSystemRepresentation);
        [window_view() syncWithWindow];
        app_set_dark(false);
        app_mouse_leave();
        change(project, "rm -f \"$1/.gitignore\" \"$1/second\" \"$1/sub/third\"");
        CHECK(lists_soon("first", theme_for(false)->added));
        wait_for(0.5);
        change(project, "touch \"$1/second\"");
        CHECK(lists_soon("second", theme_for(false)->added));
        change(project, "echo second > \"$1/.gitignore\"");
        CHECK(lists_soon("second", theme_for(false)->muted));
        click(30, middle_of_row(0));
        app_mouse_leave();
        change(project, "touch \"$1/sub/third\"");
        CHECK(lists_soon("third", theme_for(false)->added));
    }

    change(project, "rm -rf \"$1\" && sleep 0.3 && mkdir \"$1\" && touch \"$1/fourth\"");
    CHECK(lists_soon("fourth", theme_for(false)->file_name));
    app_open(folder.fileSystemRepresentation);
    [window_view() syncWithWindow];
}

static void remember_folder(void *context, const char *path) {
    // Git gives an object that it needs again a new time, and Swan leaves out what is that deep.
    if (!strstr(path, "/objects")) {
        [(__bridge NSMutableArray *)context addObject:@(path)];
    }
}

// All changes before the marker have then been reported too.
static void pass_marker(NSString *folder, NSMutableArray *reported) {
    NSString *marker = [folder stringByAppendingPathComponent:@"marker"];
    change(marker, "touch \"$1/a\" && rm \"$1/a\"");
    CHECK(soon(^bool { return [reported containsObject:marker]; }));
    [reported removeObject:marker];
}

// Swan looks again when something changes in the folder of Git, so a look that changes something there would never end.
static void test_unnoticed_looks(NSString *folder) {
    NSString *place = [folder stringByAppendingPathComponent:@"unnoticed"];
    change(place, "mkdir -p \"$1/marker\" && cd \"$1\" && for kind in plain sparse; do "
                  "git init --quiet $kind && mkdir $kind/in $kind/out && "
                  "for file in a.c in/a.c out/a.c; do echo old > $kind/$file; done && git -C $kind add . && "
                  "git -C $kind -c user.name=test -c user.email=test@example.com -c commit.gpgsign=false commit "
                  "--quiet --message=test || exit 1; done && "
                  "git -C sparse sparse-checkout set --cone --sparse-index in && "
                  "git -C plain worktree add --quiet --detach ../linked && "
                  "for kind in plain sparse linked; do echo new > $kind/a.c && git -C $kind config core.autocrlf true && "
                  "git -C $kind add a.c && echo newer > $kind/a.c && echo old > $kind/in/a.c || exit 1; done");
    NSMutableArray *reported = [NSMutableArray new];
    PlatformWatch *watch = platform_watch(place.fileSystemRepresentation, remember_folder, (__bridge void *)reported);
    pass_marker(place, reported);

    for (NSString *kind in @[ @"plain", @"sparse", @"linked" ]) {
        // The last ones can still be reported twice.
        [reported removeAllObjects];
        NSString *project = [place stringByAppendingPathComponent:kind];
        Comparison comparison;
        CHECK(compare_files(project.fileSystemRepresentation, SINCE_COMMIT, &comparison) == COMPARED);
        CHECK(comparison.count == 1);
        comparison_free(&comparison);
        Tree tree = {0};
        char error[ERROR_LIMIT];
        CHECK(tree_read(&tree, project.fileSystemRepresentation, error));
        track_rows(&tree, project.fileSystemRepresentation);
        tree_free(&tree);
        char *text;
        size_t length;
        Endings endings;
        CHECK(committed_text([project stringByAppendingPathComponent:@"a.c"].fileSystemRepresentation, &text, &length,
                             &endings));
        free(text);
        pass_marker(place, reported);

        if (reported.count > 0) {
            NSLog(@"%@: %@", kind, reported);
            CHECK(!"unnoticed");
        }
    }

    platform_unwatch(watch);
}

static size_t looks_in(NSString *log) {
    NSString *text = [NSString stringWithContentsOfFile:log encoding:NSUTF8StringEncoding error:NULL];

    return [text componentsSeparatedByString:@" status "].count;
}

static void test_looks_settle(NSString *folder) {
    NSString *place = [folder stringByAppendingPathComponent:@"settling"];
    NSString *log = [place stringByAppendingPathComponent:@"git/log"];
    change(place, "mkdir -p \"$1/git\" && cd \"$1\" && git init --quiet whole && echo old > whole/a.c && "
                  "git -C whole add . && git -C whole -c user.name=test -c user.email=test@example.com "
                  "-c commit.gpgsign=false commit --quiet --message=test && "
                  "git -C whole worktree add --quiet --detach ../linked && "
                  "printf '#!/bin/sh\\necho \"$*\" >> \"%s\"\\nexec \"%s\" \"$@\"\\n' \"$1/git/log\" "
                  "\"$(command -v git)\" > git/git && chmod +x git/git");
    char *paths = strdup(getenv("PATH"));
    NSString *counted = [NSString stringWithFormat:@"%@/git:%s", place, paths];
    CHECK(setenv("PATH", counted.fileSystemRepresentation, 1) == 0);

    for (NSString *kind in @[ @"whole", @"linked" ]) {
        NSString *project = [place stringByAppendingPathComponent:kind];
        app_open(project.fileSystemRepresentation);
        app_open([project stringByAppendingPathComponent:@"a.c"].fileSystemRepresentation);
        [window_view() syncWithWindow];
        show_changes(SINCE_COMMIT);
        CHECK(soon(^bool { return current_listing(); }));
        size_t before = looks_in(log);
        change(project, "echo new > \"$1/a.c\"");
        CHECK(soon(^bool { return looks_in(log) > before; }));

        // More than one look can come from opening the project. The next one would be about a second after the last.
        for (size_t quiet = 0, last = before; quiet < 25; quiet++) {
            wait_for(0.1);
            size_t looks = looks_in(log);
            quiet = looks == last ? quiet : 0;
            last = looks;
            CHECK(looks <= before + 5);
        }

        app_close_tab();
        app_close_tab();
    }

    CHECK(setenv("PATH", paths, 1) == 0);
    free(paths);
    app_open(folder.fileSystemRepresentation);
    [window_view() syncWithWindow];
}

static bool is_empty(Characters *characters, const char *icon) {
    Slot slot;
    CHECK([characters findIcon:icon length:strlen(icon) cells:2 slot:&slot]);
    unsigned char pixels[128 * 64];
    CHECK(slot.width <= 128 && characters.cellHeight <= 64);
    [characters.masks getBytes:pixels
                   bytesPerRow:slot.width
                    fromRegion:MTLRegionMake2D(slot.x, slot.y, slot.width, characters.cellHeight)
                   mipmapLevel:0];

    for (size_t i = 0; i < (size_t)slot.width * characters.cellHeight; i++) {
        if (pixels[i] > 128) {
            return false;
        }
    }

    return true;
}

static void check_icons(Characters *characters, NSString *project, NSString *list) {
    NSData *json = [NSData dataWithContentsOfFile:[@"build/icons" stringByAppendingPathComponent:list]];
    NSDictionary *lists = [NSJSONSerialization JSONObjectWithData:json options:0 error:NULL];
    NSMutableSet *drawn = [NSMutableSet new];

    for (NSString *key in @[@"fileNames", @"fileExtensions"]) {
        CHECK([lists[key] count] > 0);

        for (NSString *name in lists[key]) {
            @autoreleasepool {
                NSString *file = [key isEqual:@"fileNames"] ? name : [@"a." stringByAppendingString:name];
                NSString *icon = @(file_icon(file.UTF8String));
                CHECK(!is_empty(characters, icon.UTF8String));
                // For some names the icon also needs a folder, which Swan doesn't look at.
                CHECK([name containsString:@"/"] || [lists[key][name] isEqual:@"file"] || ![icon isEqual:@"file.svg"]);

                if (![name containsString:@"/"] && ![drawn containsObject:icon]) {
                    [drawn addObject:icon];
                    CHECK([NSData.data writeToFile:[project stringByAppendingPathComponent:file] atomically:NO]);
                }
            }
        }
    }
}

static void test_file_icons(NSString *folder) {
    NSString *project = [folder stringByAppendingPathComponent:@"icons"];
    CHECK([NSFileManager.defaultManager createDirectoryAtPath:project
                                  withIntermediateDirectories:YES
                                                   attributes:nil
                                                        error:NULL]);
    Characters *characters = [[Characters alloc] initWithDevice:renderer.device];
    [characters loadFont:13 scale:2];
    check_icons(characters, project, @"material-icons.json");
    check_icons(characters, project, @"more.json");
    CHECK(!is_empty(characters, "file.svg") && !is_empty(characters, "arrow_down.svg"));
    CHECK(!is_empty(characters, "arrow_right.svg") && is_empty(characters, "unheard-of.svg"));
    app_open(project.fileSystemRepresentation);
    [window_view() syncWithWindow];
    write_picture([folder stringByAppendingPathComponent:@"icons.png"], 300, 7000, true);
}

enum { COLUMNS = 80 };

static void fill_frame(Frame *frame, FontSize font, const uint32_t *characters, size_t first, size_t count) {
    frame_begin(frame, 0x000000FF);

    for (size_t i = first; i < first + count; i++) {
        NSString *text = [[NSString alloc] initWithBytes:&characters[i] length:4 encoding:NSUTF32LittleEndianStringEncoding];
        const char *bytes = text.UTF8String;
        float width = font.cell_width * 2;
        frame_character(frame, (float)(i % COLUMNS) * width, (float)(i / COLUMNS) * font.line_height, width,
                        font.line_height, 0xFFFFFFFF, bytes, strlen(bytes));
    }
}

static id<MTLTexture> texture_of(Renderer *drawing, NSString *name) {
    return [(Characters *)[drawing valueForKey:@"characters"] valueForKey:name];
}

static void check_screen(const uint32_t *characters, size_t count, NSString *texture) {
    enum { FEW = COLUMNS * 5 };
    Renderer *whole = [Renderer new];
    FontSize font = [whole loadFont:13 scale:2];
    size_t width = (size_t)(font.cell_width * 2 * 2 * COLUMNS);
    size_t line = (size_t)(font.line_height * 2) * width * 4;
    size_t height = (count + COLUMNS - 1) / COLUMNS * (size_t)(font.line_height * 2);
    Frame frame = {0};
    fill_frame(&frame, font, characters, 0, count);
    NSData *pixels = pixels_of(whole, &frame, width, height);
    id<MTLTexture> before = texture_of(whole, texture);
    CHECK([pixels_of(whole, &frame, width, height) isEqualToData:pixels] && texture_of(whole, texture) == before);

    for (size_t i = 0; i < count; i += FEW) {
        @autoreleasepool {
            Renderer *part = [Renderer new];
            [part loadFont:13 scale:2];
            size_t some = MIN(count - i, (size_t)FEW);
            fill_frame(&frame, font, characters, i, some);
            NSRange rows = NSMakeRange(i / COLUMNS * line, (some + COLUMNS - 1) / COLUMNS * line);
            NSData *expected = [pixels_of(part, &frame, width, height) subdataWithRange:rows];
            CHECK([[pixels subdataWithRange:rows] isEqualToData:expected]);
        }
    }

    frame_free(&frame);
}

static void test_many_characters(void) {
    enum { CHINESE = 5000, EMOJI = 0x1F650 - 0x1F300 };
    uint32_t characters[CHINESE];

    for (uint32_t i = 0; i < CHINESE; i++) {
        characters[i] = 0x4E00 + i;
    }

    check_screen(characters, CHINESE, @"masks");

    for (uint32_t i = 0; i < EMOJI; i++) {
        characters[i] = 0x1F300 + i;
    }

    check_screen(characters, EMOJI, @"colors");
}

static NSData *pixels_of_text_on(const char *text, uint32_t background, uint32_t color) {
    Renderer *drawing = [Renderer new];
    FontSize font = [drawing loadFont:13 scale:2];
    Frame frame = {0};
    frame_begin(&frame, background);
    frame_character(&frame, 8, 0, font.cell_width, font.line_height, color, text, strlen(text));
    NSData *pixels = pixels_of(drawing, &frame, 64, 64);
    frame_free(&frame);

    return pixels;
}

static NSData *pixels_of_text(const char *text) {
    return pixels_of_text_on(text, 0xFFFFFFFF, 0x000000FF);
}

static void test_emoji_font_without_color(void) {
    NSData *nothing = pixels_of_text(" ");

    for (const char *digit = "0123456789#*"; *digit; digit++) {
        NSData *plain = pixels_of_text([NSString stringWithFormat:@"%c\uFE0E", *digit].UTF8String);
        CHECK(![plain isEqualToData:nothing]);
        CHECK([pixels_of_text([NSString stringWithFormat:@"%c\uFE0F", *digit].UTF8String) isEqualToData:plain]);
        CHECK([pixels_of_text([NSString stringWithFormat:@"%c\u200D", *digit].UTF8String) isEqualToData:plain]);
        CHECK(![pixels_of_text([NSString stringWithFormat:@"%c\uFE0F\u20E3", *digit].UTF8String) isEqualToData:plain]);
    }

    static const char *const others[] = {"🇩", "🇩🇰", "♀️", "⚕\u200D", "1\u0301\u200D", "👩", "❤️"};

    for (size_t i = 0; i < sizeof others / sizeof *others; i++) {
        CHECK(![pixels_of_text(others[i]) isEqualToData:nothing]);
    }
}

static void test_letter_beside_color(void) {
    static const uint32_t backgrounds[] = {0xFFFFFFFF, 0x000000FF};

    for (size_t i = 0; i < 2; i++) {
        uint32_t color = backgrounds[1 - i];
        NSData *one = pixels_of_text_on("1🏻", backgrounds[i], color);
        CHECK(![one isEqualToData:pixels_of_text_on("8🏻", backgrounds[i], color)]);
    }
}

// It needs the most room with the largest text that the settings allow.
static void test_emoji_on_largest_screen(void) {
    enum { WIDTH = 7680, HEIGHT = 4320, EMOJI = 0x1F650 - 0x1F300 };
    Renderer *drawing = [Renderer new];
    FontSize font = [drawing loadFont:40 scale:2];
    float width = font.cell_width * 2;
    size_t columns = (size_t)(WIDTH / 2 / width);
    size_t count = columns * (size_t)(HEIGHT / 2 / font.line_height);
    Frame frame = {0};
    frame_begin(&frame, 0x000000FF);

    for (size_t i = 0; i < count; i++) {
        // An accent makes another character of it.
        uint32_t characters[] = {(uint32_t)(0x1F300 + i % EMOJI), (uint32_t)(0x300 + i / EMOJI)};
        NSString *text = [[NSString alloc] initWithBytes:characters length:8 encoding:NSUTF32LittleEndianStringEncoding];
        const char *bytes = text.UTF8String;
        frame_character(&frame, (float)(i % columns) * width, (float)(i / columns) * font.line_height, width,
                        font.line_height, 0xFFFFFFFF, bytes, strlen(bytes));
    }

    pixels_of(drawing, &frame, 64, 64);
    Characters *kept = [drawing valueForKey:@"characters"];
    CHECK(kept.colors.height > kept.masks.height && !kept.full && kept.count == count);
    frame_free(&frame);
}

// The letters are so big that the largest texture can't hold them all.
static void test_too_many_characters(void) {
    enum { COUNT = 400 };
    uint32_t characters[COUNT];

    for (uint32_t i = 0; i < COUNT; i++) {
        characters[i] = 0x4E00 + i;
    }

    Renderer *drawing = [Renderer new];
    FontSize font = [drawing loadFont:200 scale:2];
    Frame frame = {0};
    fill_frame(&frame, font, characters, 0, COUNT);
    pixels_of(drawing, &frame, 64, 64);
    id<MTLTexture> before = texture_of(drawing, @"masks");
    pixels_of(drawing, &frame, 64, 64);
    CHECK(texture_of(drawing, @"masks") == before);

    fill_frame(&frame, font, characters, COUNT - 4, 4);
    pixels_of(drawing, &frame, 64, 64);
    Characters *kept = [drawing valueForKey:@"characters"];
    Slot slot;
    CHECK(texture_of(drawing, @"masks") != before);

    for (uint32_t i = COUNT - 4; i < COUNT; i++) {
        const char *text = [NSString stringWithFormat:@"%C", (unichar)characters[i]].UTF8String;
        CHECK([kept find:text length:strlen(text) cells:2 bold:NO slot:&slot]);
    }

    frame_free(&frame);
}

static void test_language_loads(void) {
    app_resize(760, 460, 2);
    app_set_dark(true);
    const Frame *frame = app_draw();
    size_t keywords = 0;

    for (size_t i = 0; i < frame->count; i++) {
        keywords += frame->items[i].color == theme_for(true)->kinds[KIND_KEYWORD];
    }

    CHECK(keywords > 20);
}

static void test_saving(NSString *folder, NSString *path) {
    CHECK(soon(^bool { return recovery_files(folder).count == 1; }));
    app_command(COMMAND_SAVE);
    wait_for(0.5);
    NSString *saved = [NSString stringWithContentsOfFile:path encoding:NSISOLatin1StringEncoding error:NULL];
    NSString *typed = [[NSString alloc] initWithData:[@"日本" dataUsingEncoding:NSUTF8StringEncoding]
                                            encoding:NSISOLatin1StringEncoding];
    CHECK([saved hasPrefix:@"#include"] && [saved hasSuffix:typed]);
    CHECK(!window_view().window.documentEdited && recovery_files(folder).count == 0);
    CHECK(app_may_close());
}

@interface Drop : NSObject
@property NSPasteboard *draggingPasteboard;
@end

@implementation Drop
@end

static bool drop(NSArray<id<NSPasteboardWriting>> *items) {
    Drop *drop = [Drop new];
    drop.draggingPasteboard = [NSPasteboard pasteboardWithUniqueName];
    [drop.draggingPasteboard writeObjects:items];
    bool taken = [window_view() performDragOperation:(id<NSDraggingInfo>)drop];
    [drop.draggingPasteboard releaseGlobally];

    return taken;
}

static void test_dropping_files(NSString *folder) {
    size_t before = tab_count();
    NSMutableArray<NSURL *> *urls = [NSMutableArray arrayWithObject:[NSURL fileURLWithPath:folder]];

    for (NSString *name in @[ @"first ærø #1?.txt", @"second.txt" ]) {
        NSString *file = [folder stringByAppendingPathComponent:name];
        CHECK([@"text\n" writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
        [urls addObject:[NSURL fileURLWithPath:file]];
    }

    CHECK(drop(urls) && tab_count() == before + 2 && [current_name() isEqualToString:@"second.txt"]);
    CHECK(drop(@[ urls[1] ]) && tab_count() == before + 2 && [current_name() isEqualToString:@"first ærø #1?.txt"]);
    CHECK(!drop(@[ @"text" ]) && tab_count() == before + 2);

    // The system can hand over an address that isn't a file.
    size_t count;
    NSURL *mail = [NSURL URLWithString:@"mailto:somebody"];
    const char **paths = paths_of(@[ mail, urls[1], [NSURL URLWithString:@"file:"] ], &count);
    CHECK(count == 1 && strcmp(paths[0], urls[1].fileSystemRepresentation) == 0);
    free(paths);
    free(paths_of(@[ mail ], &count));
    CHECK(count == 0);
}

int main(int count, char **arguments) {
    @autoreleasepool {
        CHECK(!can_reach_screen());

        // These need much memory, so they get a process of their own that ends soon.
        if (count == 2 && strcmp(arguments[1], "characters") == 0) {
            test_many_characters();
            test_emoji_font_without_color();
            test_letter_beside_color();
            test_too_many_characters();
            test_emoji_on_largest_screen();
            printf("mac view: characters passed\n");
            return 0;
        }

        CHECK(count > 2);
        NSString *folder = @(arguments[2]);
        NSString *path = [folder stringByAppendingPathComponent:@"sample.c"];
        CHECK([NSFileManager.defaultManager copyItemAtPath:@(arguments[1]) toPath:path error:NULL]);
        use_c(arguments[2]);
        [NSApplication sharedApplication];
        window_open();
        // macOS keeps the frame of a window with such a name in the preferences of whoever runs this.
        CHECK(window_view().window.frameAutosaveName.length == 0);
        renderer = [window_view() valueForKey:@"renderer"];
        app_start(NULL, 0);
        [window_view() syncWithWindow];
        app_set_active(true);
        test_settings(folder);
        test_themes(folder);
        test_start_view(folder);
        app_open(path.fileSystemRepresentation);
        CHECK(!start_view());
        test_window_draws();
        test_language_loads();
        test_tab_clicks(folder);
        test_undo_during_drag();
        test_file_icons(folder);
        test_sidebar(folder);
        test_line_marks(folder);
        test_growing_list(folder);
        test_watching(folder);
        test_unnoticed_looks(folder);
        test_looks_settle(folder);
        test_clipboard(folder);
        test_changing_files(folder);
        app_open(path.fileSystemRepresentation);
        write_picture([folder stringByAppendingPathComponent:@"dark.png"], 760, 460, true);
        write_picture([folder stringByAppendingPathComponent:@"light.png"], 760, 460, false);

        NSString *other = [folder stringByAppendingPathComponent:@"notes from the meeting.txt"];
        CHECK([@"text\n" writeToFile:other atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
        app_open(other.fileSystemRepresentation);
        app_command(COMMAND_NEW);
        app_command(COMMAND_FIRST_TAB);
        app_mouse_move(app.left.x + 200, 15);
        write_picture([folder stringByAppendingPathComponent:@"tabs dark.png"], 760, 260, true);
        write_picture([folder stringByAppendingPathComponent:@"tabs light.png"], 760, 260, false);
        write_picture([folder stringByAppendingPathComponent:@"tabs narrow.png"], 360, 200, true);
        app_mouse_down(app.left.x + 40, 15, 1, false);
        app_mouse_drag(app.left.x + 170, 15);
        write_picture([folder stringByAppendingPathComponent:@"tabs dragged dark.png"], 760, 260, true);
        write_picture([folder stringByAppendingPathComponent:@"tabs dragged light.png"], 760, 260, false);
        app_key(KEY_ESCAPE, 0);
        app_mouse_up();
        app_mouse_leave();
        app_command(COMMAND_FIRST_TAB + 2);
        app_close_tab();
        app_close_tab();

        app_command(COMMAND_FIND);
        app_text("return", 6, NO_REPLACEMENT, NO_REPLACEMENT);
        write_picture([folder stringByAppendingPathComponent:@"find.png"], 760, 460, true);
        app_text("zz", 2, NO_REPLACEMENT, NO_REPLACEMENT);
        write_picture([folder stringByAppendingPathComponent:@"missing.png"], 420, 260, false);
        app_command(COMMAND_CANCEL);

        app_command(COMMAND_PANEL);
        write_picture([folder stringByAppendingPathComponent:@"panel.png"], 900, 460, false);
        app_command(COMMAND_PANEL);

        test_input_methods(window_view());
        test_layouts(window_view());
        test_dead_keys(window_view());
        test_saving(folder, path);
        app_compose("にほん", 9, 9);
        write_picture([folder stringByAppendingPathComponent:@"composing.png"], 760, 460, true);
        test_dropping_files(folder);
        printf("mac view: passed\n");
    }
}
