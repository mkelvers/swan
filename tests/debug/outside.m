#import "outside.h"

#import <objc/runtime.h>
#import "platform/mac/window/view.h"

#include "events.h"

#include <servers/bootstrap.h>

@implementation Clipboard {
    NSMutableDictionary<NSPasteboardType, NSData *> *_data;
    NSArray<NSURL *> *_files;
}

- (NSInteger)clearContents {
    _data = [NSMutableDictionary new];
    _files = nil;

    return ++_changeCount;
}

- (BOOL)setData:(NSData *)data forType:(NSPasteboardType)type {
    _data[type] = [data copy];

    return data != nil;
}

- (BOOL)setString:(NSString *)string forType:(NSPasteboardType)type {
    return [self setData:[string dataUsingEncoding:NSUTF8StringEncoding] forType:type];
}

- (NSData *)dataForType:(NSPasteboardType)type {
    return _data[type];
}

- (NSString *)stringForType:(NSPasteboardType)type {
    return _data[type] ? [[NSString alloc] initWithData:_data[type] encoding:NSUTF8StringEncoding] : nil;
}

- (BOOL)writeObjects:(NSArray<NSURL *> *)objects {
    _files = [objects copy];

    return YES;
}

- (BOOL)canReadObjectForClasses:(NSArray *)classes options:(NSDictionary *)options {
    return _files.count > 0;
}

- (NSArray<NSURL *> *)readObjectsForClasses:(NSArray *)classes options:(NSDictionary *)options {
    return _files ?: @[];
}

@end

static Clipboard *clipboard;
static const char *last_refused;

bool can_reach_outside(void) {
    // Hiding other programs, the Dock and the display, opening something in another program, and the clipboard.
    static const char *const services[] = {"com.apple.windowserver.active", "com.apple.coreservices.launchservicesd",
                                           "com.apple.pasteboard.1"};

    for (size_t i = 0; i < sizeof services / sizeof *services; i++) {
        mach_port_t port = MACH_PORT_NULL;

        if (bootstrap_look_up(bootstrap_port, services[i], &port) == KERN_SUCCESS) {
            return true;
        }
    }

    return false;
}

const char *what_was_refused(void) {
    const char *refused = last_refused;
    last_refused = NULL;

    return refused;
}

static id refuse(id object, SEL selector) {
    last_refused = sel_getName(selector);
    Event event = event_begin("system.refused");
    json_text(&event.fields, "call", last_refused);
    event_now(&event);

    return nil;
}

static id own_clipboard(id class, SEL selector) {
    return clipboard;
}

// An input method of the user would get these keys, and turn some into others.
static void interpret(id view, SEL selector, NSArray<NSEvent *> *events) {
    NSEvent *event = events.firstObject;
    NSString *text = event.characters;
    unichar first = text.length ? [text characterAtIndex:0] : 0;
    NSEventModifierFlags held = event.modifierFlags & (NSEventModifierFlagControl | NSEventModifierFlagOption);
    bool types = first >= ' ' && first != NSDeleteCharacter && !(first >= 0xF700 && first <= 0xF8FF);

    if (held) {
        refuse(view, selector); // Such as for Mission Control, or a sign that depends on the keyboard.
    } else if (!types) {
        [view doCommandBySelector:@selector(noop:)];
    } else {
        [view insertText:text replacementRange:NSMakeRange(NSNotFound, 0)];
    }
}

// Where the keys are, from code 0 on. The keyboard of the user must not change what a run does.
static NSString *characters_applying(NSEvent *event, SEL selector, NSEventModifierFlags flags) {
    static const char shifted[] = "1!2@3#4$5%6^7&8*9(0)-_=+[{]}\\|;:'\",<.>/?`~";
    NSString *plain = event.charactersIgnoringModifiers;
    const char *key = plain.length == 1 && [plain characterAtIndex:0] < 0x80 ? strchr(shifted, (int)[plain characterAtIndex:0]) : NULL;

    // Every keyboard has other signs with Option, and Swan has no shortcut with one of them.
    if (flags & NSEventModifierFlagOption) {
        return @"\u00a1";
    }

    if (!(flags & NSEventModifierFlagShift)) {
        return plain;
    }

    return key && key[0] && (key - shifted) % 2 == 0 ? [NSString stringWithFormat:@"%c", key[1]] : plain.uppercaseString;
}

// The real one goes through the red button, whose action isn't Swan's own.
static void close_window(NSWindow *window, SEL selector, id sender) {
    if ([window.delegate windowShouldClose:window]) {
        [window close];
    }
}

static void replace(Class class, NSString *name, IMP with) {
    Method method = class_getInstanceMethod(class, NSSelectorFromString(name));

    if (method) {
        method_setImplementation(method, with);
    }
}

void stay_inside(void) {
    clipboard = [Clipboard new];
    method_setImplementation(class_getClassMethod(NSPasteboard.class, @selector(generalPasteboard)), (IMP)own_clipboard);
    replace(NSEvent.class, @"charactersByApplyingModifiers:", (IMP)characters_applying);
    replace(NSView.class, @"interpretKeyEvents:", (IMP)interpret);
    replace(NSView.class, @"keyDown:", (IMP)refuse);
    replace(NSWindow.class, @"performClose:", (IMP)close_window);

    // Nothing here should get this far, because inputs.m only runs what is Swan's own.
    for (NSString *name in @[ @"sendAction:to:from:", @"hide:", @"hideOtherApplications:", @"unhideAllApplications:", @"terminate:",
                              @"activateIgnoringOtherApps:", @"orderFrontStandardAboutPanel:", @"orderFrontCharacterPalette:" ]) {
        replace(NSApplication.class, name, (IMP)refuse);
    }

    for (NSString *name in @[ @"miniaturize:", @"performMiniaturize:", @"zoom:", @"performZoom:", @"toggleFullScreen:" ]) {
        replace(NSWindow.class, name, (IMP)refuse);
    }
}
