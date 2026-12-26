#import "menus.h"

#include "editor/keymap.h"
#include "platform/platform.h"

static NSMenu *add_menu(NSString *title) {
    NSMenuItem *item = [NSMenuItem new];
    item.submenu = [[NSMenu alloc] initWithTitle:title];
    [NSApp.mainMenu addItem:item];

    return item.submenu;
}

static void add_command(NSMenu *menu, NSString *title, Command command, SEL action) {
    uint32_t key = 0;
    unsigned modifiers = 0;
    NSString *equivalent = @"";

    if (keymap_shortcut(command, &key, &modifiers) && key < KEY_LEFT) {
        equivalent = [NSString stringWithFormat:@"%C", (unichar)key];
    } else if (key == KEY_TAB) {
        equivalent = @"\t";
    } else if (key == KEY_LEFT || key == KEY_RIGHT) {
        unichar arrow = key == KEY_LEFT ? NSLeftArrowFunctionKey : NSRightArrowFunctionKey;
        equivalent = [NSString stringWithFormat:@"%C", arrow];
    } else if (key == KEY_F8 || key == KEY_F12) {
        equivalent = [NSString stringWithFormat:@"%C", (unichar)(key == KEY_F8 ? NSF8FunctionKey : NSF12FunctionKey)];
    }

    NSMenuItem *item = [menu addItemWithTitle:title action:action keyEquivalent:equivalent];
    item.tag = command;
    NSEventModifierFlags flags = 0;
    flags |= modifiers & MODIFIER_SHIFT ? NSEventModifierFlagShift : 0;
    flags |= modifiers & MODIFIER_CONTROL ? NSEventModifierFlagControl : 0;
    flags |= modifiers & MODIFIER_OPTION ? NSEventModifierFlagOption : 0;
    flags |= modifiers & MODIFIER_COMMAND ? NSEventModifierFlagCommand : 0;
    item.keyEquivalentModifierMask = flags;
}

void build_menus(void) {
    NSApp.mainMenu = [NSMenu new];
    SEL run = @selector(runCommand:);

    NSMenu *app = add_menu(@"Swan");
    [app addItemWithTitle:@"About Swan" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:@"Hide Swan" action:@selector(hide:) keyEquivalent:@"h"];
    NSMenuItem *others = [app addItemWithTitle:@"Hide Others"
                                        action:@selector(hideOtherApplications:)
                                 keyEquivalent:@"h"];
    others.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:@"Quit Swan" action:@selector(terminate:) keyEquivalent:@"q"];

    NSMenu *file = add_menu(@"File");
    add_command(file, @"New", COMMAND_NEW, run);
    add_command(file, @"Open…", COMMAND_OPEN, run);
    [file addItem:NSMenuItem.separatorItem];
    add_command(file, @"Save", COMMAND_SAVE, run);
    add_command(file, @"Save As…", COMMAND_SAVE_AS, run);
    [file addItem:NSMenuItem.separatorItem];
    [file addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];

    NSMenu *edit = add_menu(@"Edit");
    add_command(edit, @"Undo", COMMAND_UNDO, @selector(undo:));
    add_command(edit, @"Redo", COMMAND_REDO, @selector(redo:));
    [edit addItem:NSMenuItem.separatorItem];
    add_command(edit, @"Cut", COMMAND_CUT, @selector(cut:));
    add_command(edit, @"Copy", COMMAND_COPY, @selector(copy:));
    add_command(edit, @"Paste", COMMAND_PASTE, @selector(paste:));
    add_command(edit, @"Select All", COMMAND_SELECT_ALL, @selector(selectAll:));
    [edit addItem:NSMenuItem.separatorItem];
    add_command(edit, @"Show Suggestions", COMMAND_SUGGEST, run);
    [edit addItem:NSMenuItem.separatorItem];
    add_command(edit, @"Find", COMMAND_FIND, run);
    add_command(edit, @"Find Next", COMMAND_FIND_NEXT, run);
    add_command(edit, @"Find Previous", COMMAND_FIND_PREVIOUS, run);

    NSMenu *go = add_menu(@"Go");
    add_command(go, @"Go to Definition", COMMAND_DEFINE, run);
    add_command(go, @"Back", COMMAND_GO_BACK, run);
    add_command(go, @"Left Side", COMMAND_FOCUS_LEFT, run);
    add_command(go, @"Right Side", COMMAND_FOCUS_RIGHT, run);
    [go addItem:NSMenuItem.separatorItem];
    add_command(go, @"Show Information", COMMAND_DESCRIBE, run);
    [go addItem:NSMenuItem.separatorItem];
    add_command(go, @"Next Problem", COMMAND_NEXT_PROBLEM, run);
    add_command(go, @"Previous Problem", COMMAND_PREVIOUS_PROBLEM, run);

    NSMenu *view = add_menu(@"View");
    add_command(view, @"Command Panel", COMMAND_PANEL, run);
    [view addItem:NSMenuItem.separatorItem];
    add_command(view, @"Zoom In", COMMAND_ZOOM_IN, run);
    add_command(view, @"Zoom Out", COMMAND_ZOOM_OUT, run);
    add_command(view, @"Actual Size", COMMAND_ZOOM_RESET, run);

    NSMenu *window = add_menu(@"Window");
    [window addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [window addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
    [window addItem:NSMenuItem.separatorItem];
    add_command(window, @"Next Tab", COMMAND_NEXT_TAB, run);
    add_command(window, @"Previous Tab", COMMAND_PREVIOUS_TAB, run);
    NSApp.windowsMenu = window;
}
