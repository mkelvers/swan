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
    // The part of the first edit that is selected after it, because it is to be typed over. Mostly nothing at its end.
    size_t select_start;
    size_t select_end;
    char *plain; // The text of the first edit, if the server's own is a snippet.
} Suggestion;
// Those that match what has been typed, with the best first.
typedef struct {
    size_t *shown;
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
