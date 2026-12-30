#pragma once

#include "editor/text/buffer.h"
#include "editor/text/undo.h"

typedef struct {
    size_t anchor;
    size_t head;
    size_t goal;
} Selection;
#define NO_GOAL SIZE_MAX
#define SELECTION_LIMIT 1
typedef enum {
    EDIT_NONE,
    EDIT_TYPE,
    EDIT_DELETE,
    EDIT_OTHER,
} EditKind;
typedef struct {
    char *text;
    size_t length;
    size_t cursor;
} Composition;
typedef struct {
    size_t open;
    size_t close;
} Pair;
typedef struct {
    Buffer *buffer;
    Selection selections[SELECTION_LIMIT];
    size_t selection_count;
    History history;
    uint64_t revision;
    EditKind last_edit;
    size_t last_edit_end;
    Composition composition;
    Pair *pairs;
    size_t pair_count;
    size_t pair_capacity;
    const char *newline;
    int tab_width;
    bool indent_with_tabs;
    bool single_line;
    // Only for the user. editor_insert and editor_compose do nothing then, but editor_change still works.
    bool read_only;
} Editor;
// Takes the bytes.
void editor_open(Editor *editor, char *bytes, size_t length);
// Takes the text.
void editor_open_buffer(Editor *editor, Buffer *text);
// Call it when the whole text has changed. It sets `newline`, `tab_width` and `indent_with_tabs`.
void editor_detect_style(Editor *editor);
void editor_close(Editor *editor);
size_t selection_start(const Selection *selection);
size_t selection_end(const Selection *selection);
void editor_select(Editor *editor, size_t anchor, size_t head);
void editor_moved(Editor *editor);
void editor_checkpoint(Editor *editor, EditKind kind, size_t offset);
void editor_change(Editor *editor, size_t start, size_t end, const char *text, size_t length);
void editor_insert(Editor *editor, const char *text, size_t length, EditKind kind);
void editor_add_pair(Editor *editor);
bool editor_at_pair_end(const Editor *editor);
bool editor_in_empty_pair(const Editor *editor);
void editor_undo(Editor *editor);
void editor_redo(Editor *editor);
void editor_compose(Editor *editor, const char *text, size_t length, size_t cursor);
