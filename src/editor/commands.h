#pragma once

#include "editor.h"

typedef enum {
    COMMAND_NONE,
    COMMAND_LEFT,
    COMMAND_RIGHT,
    COMMAND_UP,
    COMMAND_DOWN,
    COMMAND_WORD_LEFT,
    COMMAND_WORD_RIGHT,
    COMMAND_LINE_START,
    COMMAND_LINE_END,
    COMMAND_PAGE_UP,
    COMMAND_PAGE_DOWN,
    COMMAND_DOCUMENT_START,
    COMMAND_DOCUMENT_END,
    COMMAND_NEWLINE,
    COMMAND_LINE_BELOW,
    COMMAND_LINE_ABOVE,
    COMMAND_TAB,
    COMMAND_INDENT,
    COMMAND_OUTDENT,
    COMMAND_DELETE_LEFT,
    COMMAND_DELETE_RIGHT,
    COMMAND_DELETE_WORD_LEFT,
    COMMAND_DELETE_WORD_RIGHT,
    COMMAND_DELETE_LINE_LEFT,
    COMMAND_DELETE_LINE_RIGHT,
    COMMAND_DELETE_LINE,
    COMMAND_MOVE_LINE_UP,
    COMMAND_MOVE_LINE_DOWN,
    COMMAND_COPY_LINE_UP,
    COMMAND_COPY_LINE_DOWN,
    COMMAND_SELECT_ALL,
    COMMAND_SELECT_LINE,
    COMMAND_UNDO,
    COMMAND_REDO,
    COMMAND_CUT,
    COMMAND_COPY,
    COMMAND_PASTE,
    COMMAND_NEW,
    COMMAND_OPEN,
    COMMAND_SAVE,
    COMMAND_SAVE_AS,
    COMMAND_FIRST_TAB,
    COMMAND_NINTH_TAB = COMMAND_FIRST_TAB + 8,
    COMMAND_FIND,
    COMMAND_FIND_NEXT,
    COMMAND_FIND_PREVIOUS,
    COMMAND_CANCEL,
    COMMAND_PANEL,
    COMMAND_SIDEBAR,
    COMMAND_SUGGEST,
    COMMAND_DESCRIBE,
    COMMAND_DEFINE,
    COMMAND_GO_BACK,
    COMMAND_NEXT_PROBLEM,
    COMMAND_PREVIOUS_PROBLEM,
    COMMAND_ZOOM_IN,
    COMMAND_ZOOM_OUT,
    COMMAND_ZOOM_RESET,
    COMMAND_COUNT,
} Command;
// The name that people write for it, in the form of an action's. It can't change, as their files have it.
const char *command_name(Command command);
// COMMAND_NONE if there is no such command.
Command command_named(const char *name);
static inline bool command_moves(Command command) {
    return command >= COMMAND_LEFT && command <= COMMAND_DOCUMENT_END;
}
// Moves in a text or changes it, which any field can do.
static inline bool command_edits(Command command) {
    return command >= COMMAND_LEFT && command <= COMMAND_PASTE;
}
static inline bool command_changes(Command command) {
    return command_edits(command) && !command_moves(command) && command != COMMAND_SELECT_ALL &&
           command != COMMAND_SELECT_LINE && command != COMMAND_COPY;
}
void editor_run(Editor *editor, Command command, bool extend, size_t page);
