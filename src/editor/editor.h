#pragma once

#include "text/buffer.h"
#include "text/undo.h"

// `head` is where the cursor blinks and `anchor` is the other end of the selection.
typedef struct {
    size_t anchor;
    size_t head;
    // The column that moving up and down aims for, or NO_GOAL.
    size_t goal;
} Selection;

#define NO_GOAL SIZE_MAX

// Room for one cursor today. Commands loop over the list, so more can follow.
#define SELECTION_LIMIT 1

typedef enum {
    EDIT_NONE,
    EDIT_TYPE,
    EDIT_DELETE,
    EDIT_OTHER,
} EditKind;

// Text an input method is still working on. It is shown but not in the buffer.
typedef struct {
    char *text;
    size_t length;
    size_t cursor;
} Composition;

// A bracket or quote that was closed automatically and still has the cursor
// inside. Only the text between the two can change without ending this, so `open`
// counts from the start of the document and `close` from its end, and both stay
// right through every edit and undo.
typedef struct {
    size_t open;
    size_t close;
} Pair;

typedef struct {
    Buffer *buffer;
    Selection selections[SELECTION_LIMIT];
    size_t selection_count;
    History history;
    // Changes with every edit and returns with undo, so equal means same text.
    uint64_t revision;
    EditKind last_edit;
    size_t last_edit_end;
    Composition composition;
    // From the outermost to the innermost.
    Pair *pairs;
    size_t pair_count;
    size_t pair_capacity;
    const char *newline;
    int tab_width;
    bool indent_with_tabs;
    bool single_line;
} Editor;

// Takes ownership of `bytes`, which must come from malloc.
void editor_open(Editor *editor, char *bytes, size_t length);
void editor_close(Editor *editor);

size_t selection_start(const Selection *selection);
size_t selection_end(const Selection *selection);

// Moves the only cursor, dropping any others.
void editor_select(Editor *editor, size_t anchor, size_t head);

// Call after moving the cursor any other way than by changing the text.
void editor_moved(Editor *editor);

// Starts an undo step, unless this continues the typing or deleting before it.
void editor_checkpoint(Editor *editor, EditKind kind, size_t offset);

// Changes the text and moves selections along with it. Call editor_checkpoint first.
void editor_change(Editor *editor, size_t start, size_t end, const char *text, size_t length);

// Replaces every selection with what the user typed or pasted.
void editor_insert(Editor *editor, const char *text, size_t length, EditKind kind);

// Remembers that the characters around the cursor are an automatic pair.
void editor_add_pair(Editor *editor);

// Whether the cursor is just before a closing character that was added automatically.
bool editor_at_pair_end(const Editor *editor);

// Whether the cursor is in an automatic pair with nothing inside.
bool editor_in_empty_pair(const Editor *editor);

void editor_undo(Editor *editor);
void editor_redo(Editor *editor);

void editor_compose(Editor *editor, const char *text, size_t length, size_t cursor);
