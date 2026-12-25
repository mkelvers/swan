// Drives the real window view and renderer, without showing a window: keys and
// input methods go in, and a picture of the result comes out.
//
// Usage: test_mac_view <file to open> <folder for pictures>

#include "test.h"

#import "mac/window.h"

#include "app.h"

#import <Carbon/Carbon.h>
#import <objc/runtime.h>

static Renderer *renderer;

static void write_picture(NSString *path, float width, float height, bool dark) {
    app_resize(width, height, 2);
    app_set_dark(dark);
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:(NSUInteger)width * 2
                                                                                        height:(NSUInteger)height * 2
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModeShared;
    id<MTLTexture> target = [renderer.device newTextureWithDescriptor:descriptor];
    id<MTLCommandBuffer> commands = [renderer.queue commandBuffer];
    [renderer draw:app_draw() into:target with:commands];
    [commands commit];
    [commands waitUntilCompleted];
    CHECK(commands.status == MTLCommandBufferStatusCompleted);

    size_t stride = target.width * 4;
    NSMutableData *pixels = [NSMutableData dataWithLength:stride * target.height];
    [target getBytes:pixels.mutableBytes
         bytesPerRow:stride
          fromRegion:MTLRegionMake2D(0, 0, target.width, target.height)
         mipmapLevel:0];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context =
        CGBitmapContextCreate(pixels.mutableBytes, target.width, target.height, 8, stride, space,
                              (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGImageRef image = CGBitmapContextCreateImage(context);
    NSData *png = [[[NSBitmapImageRep alloc] initWithCGImage:image] representationUsingType:NSBitmapImageFileTypePNG
                                                                                  properties:@{}];
    CHECK([png writeToFile:path atomically:YES]);
    CGImageRelease(image);
    CGContextRelease(context);
    CGColorSpaceRelease(space);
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

    // The emoji takes two units, so removing it checks that both are counted.
    NSUInteger start = view.selectedRange.location - 5;
    [view insertText:@"" replacementRange:NSMakeRange(start, 2)];
    app_command(COMMAND_LINE_END);
    CHECK([line_before_cursor() isEqualToString:@"日本é"]);

    [view keyDown:key(@"\x7F", 51, 0)];
    CHECK([line_before_cursor() isEqualToString:@"日本"]);
    [view keyDown:key(@"a", 0, NSEventModifierFlagControl)];
    CHECK([line_before_cursor() isEqualToString:@""]);
}

// Keys are looked up in one of the system's own layouts, whichever one the user
// has chosen. That choice is never changed.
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

static int interpreted; // How many keys reached the input method.

// Every printable key must be typed, not taken by a shortcut. This covers å, æ and
// ø, dead keys, and signs such as @ { } [ ] \ | that need Option.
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

// Signs move between layouts, so a shortcut follows the sign and not the key.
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

        // [ and ] need Option here. VS Code also wants Control.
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

    // Option types plain letters here, and those must not select the line.
    use_layout(@"Bulgarian");
    press(view, kVK_ANSI_L, command | option);
    CHECK(app_input_context().selection_start == app_input_context().selection_end);
}

// Russian and Greek switch to Latin letters while Command is held, and one Dvorak
// layout switches to QWERTY.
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

// A key that can't take the accent ends it, and must then still do its own work. The
// calls are those the system makes for the Danish ´ key followed by each of these.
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

    // Shortcuts with Command are not reported at all.
    app_command(COMMAND_LINE_END);
    app_compose("´", 2, 2);
    reported = NULL;
    [view keyDown:key(@"\uF702", kVK_LeftArrow, NSEventModifierFlagCommand)];
    CHECK([line_before_cursor() isEqualToString:@""]);

    // Return that only accepts a Japanese word is not reported either.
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

// The system must really ask the view to draw, first when the window appears and
// then after every change.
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
    [window_view().window orderBack:nil];
    wait_for(0.3);
    CHECK(draws > 0);
    draws = 0;
    platform_redraw();
    wait_for(0.3);
    CHECK(draws > 0);
    [window_view().window orderOut:nil];
    method_setImplementation(method, (IMP)original);
}

// Real files, threads and timers: unsaved work reaches the recovery folder, and
// saving writes the document and clears it again.
static void test_saving(NSString *folder, NSString *path) {
    wait_for(1.5);
    CHECK(recovery_files(folder).count == 1);
    app_command(COMMAND_SAVE);
    wait_for(0.5);
    NSString *saved = [NSString stringWithContentsOfFile:path encoding:NSISOLatin1StringEncoding error:NULL];
    NSString *typed = [[NSString alloc] initWithData:[@"日本" dataUsingEncoding:NSUTF8StringEncoding]
                                            encoding:NSISOLatin1StringEncoding];
    CHECK([saved hasPrefix:@"#include"] && [saved hasSuffix:typed]);
    CHECK(!window_view().window.documentEdited && recovery_files(folder).count == 0);
    CHECK(app_may_close());
}

int main(int count, char **arguments) {
    @autoreleasepool {
        CHECK(count > 2);
        NSString *folder = @(arguments[2]);
        NSString *path = [folder stringByAppendingPathComponent:@"sample.c"];
        CHECK([NSFileManager.defaultManager copyItemAtPath:@(arguments[1]) toPath:path error:NULL]);
        setenv("HOME", arguments[2], 1);
        [NSApplication sharedApplication];
        window_open();
        renderer = [window_view() valueForKey:@"renderer"];
        app_start(path.fileSystemRepresentation);
        [window_view() syncWithWindow];
        app_set_active(true);
        test_window_draws();
        write_picture([folder stringByAppendingPathComponent:@"dark.png"], 760, 460, true);
        write_picture([folder stringByAppendingPathComponent:@"light.png"], 760, 460, false);

        app_command(COMMAND_FIND);
        app_text("return", 6, NO_REPLACEMENT, NO_REPLACEMENT);
        write_picture([folder stringByAppendingPathComponent:@"find.png"], 760, 460, true);
        app_text("zz", 2, NO_REPLACEMENT, NO_REPLACEMENT);
        write_picture([folder stringByAppendingPathComponent:@"missing.png"], 420, 260, false);
        app_command(COMMAND_CANCEL);

        test_input_methods(window_view());
        test_layouts(window_view());
        test_dead_keys(window_view());
        test_saving(folder, path);
        app_compose("にほん", 9, 9);
        write_picture([folder stringByAppendingPathComponent:@"composing.png"], 760, 460, true);
        printf("mac view: passed\n");
    }
}
