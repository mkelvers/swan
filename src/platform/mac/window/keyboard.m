#import "text_input.h"

#include "app.h"

static bool reported; // The input method left the last key to the editor.

static uint32_t character_of(NSEvent *event, NSEventModifierFlags flags) {
    NSString *typed = [event charactersByApplyingModifiers:flags].lowercaseString;

    return typed.length ? [typed characterAtIndex:0] : 0;
}

static uint32_t key_of(NSEvent *event) {
    switch (event.keyCode) {
    case 123:
        return KEY_LEFT;
    case 124:
        return KEY_RIGHT;
    case 125:
        return KEY_DOWN;
    case 126:
        return KEY_UP;
    case 115:
        return KEY_HOME;
    case 119:
        return KEY_END;
    case 116:
        return KEY_PAGE_UP;
    case 121:
        return KEY_PAGE_DOWN;
    case 51:
        return KEY_BACKSPACE;
    case 117:
        return KEY_DELETE;
    case 36:
    case 76:
        return KEY_ENTER;
    case 48:
        return KEY_TAB;
    case 53:
        return KEY_ESCAPE;
    case 100:
        return KEY_F8;
    case 111:
        return KEY_F12;
    default: {
        // Some layouts have other letters while Command is held, so that shortcuts
        // work with a Russian or Greek keyboard. Control needs those letters too.
        uint32_t key = character_of(event, event.modifierFlags & NSEventModifierFlagCommand);
        bool foreign = key > 0x7F && event.modifierFlags & NSEventModifierFlagControl;

        return foreign ? character_of(event, NSEventModifierFlagCommand) : key;
    }
    }
}

static uint32_t sign_of(NSEvent *event) {
    NSEventModifierFlags typing = NSEventModifierFlagShift | NSEventModifierFlagOption;
    uint32_t sign = character_of(event, event.modifierFlags & typing);

    return [NSCharacterSet.letterCharacterSet longCharacterIsMember:sign] ? 0 : sign;
}

static unsigned modifiers_of(NSEvent *event) {
    NSEventModifierFlags flags = event.modifierFlags;
    unsigned modifiers = 0;
    modifiers |= flags & NSEventModifierFlagShift ? MODIFIER_SHIFT : 0;
    modifiers |= flags & NSEventModifierFlagControl ? MODIFIER_CONTROL : 0;
    modifiers |= flags & NSEventModifierFlagOption ? MODIFIER_OPTION : 0;
    modifiers |= flags & NSEventModifierFlagCommand ? MODIFIER_COMMAND : 0;

    return modifiers;
}

static bool run_shortcut(NSEvent *event) {
    unsigned modifiers = modifiers_of(event);

    return app_key(key_of(event), modifiers) ||
           (modifiers & MODIFIER_COMMAND && app_key(sign_of(event), MODIFIER_COMMAND));
}

@implementation EditorView (Keyboard)

- (void)runCommand:(NSMenuItem *)item {
    app_command((Command)item.tag);
}

- (BOOL)validateMenuItem:(NSMenuItem *)item {
    return item.action == @selector(performClose:) || app_allows((Command)item.tag);
}

// Close in the menu comes here before it reaches the window. The red button doesn't.
- (void)performClose:(id)sender {
    if (!app_close_source() && !app_close_tab()) {
        [self.window performClose:sender];
    }
}

- (void)undo:(id)sender {
    app_command(COMMAND_UNDO);
}

- (void)redo:(id)sender {
    app_command(COMMAND_REDO);
}

- (void)cut:(id)sender {
    app_command(COMMAND_CUT);
}

- (void)copy:(id)sender {
    app_command(COMMAND_COPY);
}

- (void)paste:(id)sender {
    app_command(COMMAND_PASTE);
}

- (void)selectAll:(id)sender {
    app_command(COMMAND_SELECT_ALL);
}

- (void)keyDown:(NSEvent *)event {
    [NSCursor setHiddenUntilMouseMoves:YES];
    bool command = event.modifierFlags & NSEventModifierFlagCommand;

    // While text is being composed, every key goes to the input method first. After a
    // dead key it may accept the accent and leave the key itself to the editor.
    if ([self hasMarkedText]) {
        reported = false;
        [self interpretKeyEvents:@[ event ]];

        if (![self hasMarkedText] && (reported || command)) {
            run_shortcut(event);
        }

        return;
    }

    if (run_shortcut(event)) {
        return;
    }

    if (command) {
        [super keyDown:event];
        return;
    }

    [self interpretKeyEvents:@[ event ]];
}

- (void)doCommandBySelector:(SEL)selector {
    reported = true;
}

@end
