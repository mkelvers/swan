#pragma once

#include "language/syntax/syntax.h"

typedef struct {
    size_t start;
    size_t end;
    const char *text;
} TextEdit;
typedef struct {
    const char *label;
    const char *detail; // May be NULL.
    const char *filter;
    const char *order;
    Kind kind;
    // The first edit is at the cursor. Their places are in the text that was asked about, and server_edit_now gives
    // those of now.
    TextEdit *edits;
    size_t edit_count;
    // In the first edit, after it was made.
    size_t select_start;
    size_t select_end;
    char *plain; // NULL unless the server's own text is a snippet.
} Suggestion;
typedef struct {
    size_t *shown;
    size_t count;
    size_t selected;
    size_t top;
    size_t rows;
} SuggestionList;
void suggestions_filter(SuggestionList *list, const Suggestion *suggestions, size_t count, const char *typed,
                        size_t length, size_t rows);
void suggestions_move(SuggestionList *list, long rows);
void suggestions_scroll(SuggestionList *list, long rows);
void suggestions_clear(SuggestionList *list);
