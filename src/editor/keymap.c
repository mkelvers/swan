#include "keymap.h"

#include "platform/platform.h"

#define SHIFT MODIFIER_SHIFT
#define CONTROL MODIFIER_CONTROL
#define OPTION MODIFIER_OPTION
#define COMMAND MODIFIER_COMMAND

static const struct {
    uint32_t key;
    unsigned modifiers;
    Command command;
} bindings[] = {
    {KEY_LEFT, 0, COMMAND_LEFT},
    {KEY_RIGHT, 0, COMMAND_RIGHT},
    {KEY_UP, 0, COMMAND_UP},
    {KEY_DOWN, 0, COMMAND_DOWN},
    {KEY_LEFT, OPTION, COMMAND_WORD_LEFT},
    {KEY_RIGHT, OPTION, COMMAND_WORD_RIGHT},
    {KEY_LEFT, COMMAND, COMMAND_LINE_START},
    {KEY_RIGHT, COMMAND, COMMAND_LINE_END},
    {KEY_HOME, 0, COMMAND_LINE_START},
    {KEY_END, 0, COMMAND_LINE_END},
    {KEY_PAGE_UP, 0, COMMAND_PAGE_UP},
    {KEY_PAGE_DOWN, 0, COMMAND_PAGE_DOWN},
    {KEY_UP, COMMAND, COMMAND_DOCUMENT_START},
    {KEY_DOWN, COMMAND, COMMAND_DOCUMENT_END},
    {KEY_HOME, COMMAND, COMMAND_DOCUMENT_START},
    {KEY_END, COMMAND, COMMAND_DOCUMENT_END},
    {'b', CONTROL, COMMAND_LEFT},
    {'f', CONTROL, COMMAND_RIGHT},
    {'p', CONTROL, COMMAND_UP},
    {'n', CONTROL, COMMAND_DOWN},
    {'a', CONTROL, COMMAND_LINE_START},
    {'e', CONTROL, COMMAND_LINE_END},

    {KEY_ENTER, 0, COMMAND_NEWLINE},
    {KEY_ENTER, SHIFT, COMMAND_NEWLINE},
    {KEY_ENTER, COMMAND, COMMAND_LINE_BELOW},
    {KEY_ENTER, COMMAND | SHIFT, COMMAND_LINE_ABOVE},
    {KEY_TAB, 0, COMMAND_TAB},
    {KEY_TAB, SHIFT, COMMAND_OUTDENT},
    {']', COMMAND, COMMAND_INDENT},
    {'[', COMMAND, COMMAND_OUTDENT},
    {KEY_BACKSPACE, 0, COMMAND_DELETE_LEFT},
    {KEY_BACKSPACE, SHIFT, COMMAND_DELETE_LEFT},
    {KEY_DELETE, 0, COMMAND_DELETE_RIGHT},
    {KEY_BACKSPACE, OPTION, COMMAND_DELETE_WORD_LEFT},
    {KEY_DELETE, OPTION, COMMAND_DELETE_WORD_RIGHT},
    {KEY_BACKSPACE, COMMAND, COMMAND_DELETE_LINE_LEFT},
    {KEY_DELETE, COMMAND, COMMAND_DELETE_LINE_RIGHT},
    {'h', CONTROL, COMMAND_DELETE_LEFT},
    {'d', CONTROL, COMMAND_DELETE_RIGHT},
    {'k', CONTROL, COMMAND_DELETE_LINE_RIGHT},
    {'k', COMMAND | SHIFT, COMMAND_DELETE_LINE},
    {KEY_UP, OPTION, COMMAND_MOVE_LINE_UP},
    {KEY_DOWN, OPTION, COMMAND_MOVE_LINE_DOWN},
    {KEY_UP, OPTION | SHIFT, COMMAND_COPY_LINE_UP},
    {KEY_DOWN, OPTION | SHIFT, COMMAND_COPY_LINE_DOWN},
    {'a', COMMAND, COMMAND_SELECT_ALL},
    {'l', COMMAND, COMMAND_SELECT_LINE},
    {'z', COMMAND, COMMAND_UNDO},
    {'z', COMMAND | SHIFT, COMMAND_REDO},
    {'x', COMMAND, COMMAND_CUT},
    {'c', COMMAND, COMMAND_COPY},
    {'v', COMMAND, COMMAND_PASTE},

    {'n', COMMAND, COMMAND_NEW},
    {'o', COMMAND, COMMAND_OPEN},
    {'s', COMMAND, COMMAND_SAVE},
    {'s', COMMAND | SHIFT, COMMAND_SAVE_AS},
    {'1', COMMAND, COMMAND_FIRST_TAB},
    {'2', COMMAND, COMMAND_FIRST_TAB + 1},
    {'3', COMMAND, COMMAND_FIRST_TAB + 2},
    {'4', COMMAND, COMMAND_FIRST_TAB + 3},
    {'5', COMMAND, COMMAND_FIRST_TAB + 4},
    {'6', COMMAND, COMMAND_FIRST_TAB + 5},
    {'7', COMMAND, COMMAND_FIRST_TAB + 6},
    {'8', COMMAND, COMMAND_FIRST_TAB + 7},
    {'9', COMMAND, COMMAND_FIRST_TAB + 8},
    {'f', COMMAND, COMMAND_FIND},
    {'g', COMMAND, COMMAND_FIND_NEXT},
    {'g', COMMAND | SHIFT, COMMAND_FIND_PREVIOUS},
    {KEY_ESCAPE, 0, COMMAND_CANCEL},
    {'p', COMMAND | SHIFT, COMMAND_PANEL},
    {' ', CONTROL, COMMAND_SUGGEST},
    {KEY_ESCAPE, OPTION, COMMAND_SUGGEST},
    {'i', COMMAND, COMMAND_DESCRIBE},
    {KEY_F12, 0, COMMAND_DEFINE},
    {'-', CONTROL, COMMAND_GO_BACK},
    {KEY_LEFT, COMMAND | OPTION, COMMAND_FOCUS_LEFT},
    {KEY_RIGHT, COMMAND | OPTION, COMMAND_FOCUS_RIGHT},
    {KEY_F8, 0, COMMAND_NEXT_PROBLEM},
    {KEY_F8, SHIFT, COMMAND_PREVIOUS_PROBLEM},
    {'=', COMMAND, COMMAND_ZOOM_IN},
    {'=', COMMAND | SHIFT, COMMAND_ZOOM_IN},
    {'+', COMMAND, COMMAND_ZOOM_IN},
    {'-', COMMAND, COMMAND_ZOOM_OUT},
    {'0', COMMAND, COMMAND_ZOOM_RESET},
};

#define BINDING_COUNT (sizeof bindings / sizeof *bindings)

static Command find_command(uint32_t key, unsigned modifiers) {
    for (size_t i = 0; i < BINDING_COUNT; i++) {
        if (bindings[i].key == key && bindings[i].modifiers == modifiers) {
            return bindings[i].command;
        }
    }

    return COMMAND_NONE;
}

Command keymap_command(uint32_t key, unsigned modifiers, bool *extend) {
    *extend = false;
    Command command = find_command(key, modifiers);

    if (command != COMMAND_NONE || !(modifiers & SHIFT)) {
        return command;
    }

    command = find_command(key, modifiers & ~(unsigned)SHIFT);
    *extend = command_moves(command);

    return *extend ? command : COMMAND_NONE;
}

bool keymap_shortcut(Command command, uint32_t *key, unsigned *modifiers) {
    for (size_t i = 0; i < BINDING_COUNT; i++) {
        if (bindings[i].command == command) {
            *key = bindings[i].key;
            *modifiers = bindings[i].modifiers;
            return true;
        }
    }

    return false;
}
