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
    // The first edit is at the cursor. The others are elsewhere, such as an import at the top.
    TextEdit *edits;
    size_t edit_count;
    // What to select in the first edit after it was made, to be typed over. Mostly nothing, at its end.
    size_t select_start;
    size_t select_end;
    char *plain; // NULL unless the server's own text is a snippet.
} Suggestion;
typedef struct {
    size_t *shown; // Indices of the suggestions that match, with the best first.
    size_t count;
    size_t selected;
    size_t top;
    size_t rows; // How many are visible at once.
} SuggestionList;
void suggestions_filter(SuggestionList *list, const Suggestion *suggestions, size_t count, const char *typed,
                        size_t length, size_t rows);
void suggestions_move(SuggestionList *list, long rows);
void suggestions_scroll(SuggestionList *list, long rows);
void suggestions_clear(SuggestionList *list);
