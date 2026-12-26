#pragma once

#include "frame.h"
#include "language/server/suggestions.h"
#include "layout.h"
#include "theme.h"

// The anchor is the first character of the word. The list opens below it, or above it if there is more room.
size_t suggestion_rows(const View *view, Box anchor);
Box suggestion_box(const View *view, Box anchor, const Suggestion *suggestions, const SuggestionList *list);
// Returns a place in list->shown.
size_t suggestion_at(const View *view, Box box, const SuggestionList *list, float y);
void draw_suggestions(Frame *frame, const View *view, const Theme *theme, Box box, const Suggestion *suggestions,
                      const SuggestionList *list);
