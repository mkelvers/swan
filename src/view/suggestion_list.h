#pragma once

#include "frame.h"
#include "language/server/suggestions.h"
#include "layout.h"
#include "theme.h"

// In all of these, the anchor is the first character of the word.
size_t suggestion_rows(const View *view, Box anchor);
Box suggestion_box(const View *view, Box anchor, const Suggestion *suggestions, const SuggestionList *list);
// Returns an index into list->shown.
size_t suggestion_at(const View *view, Box box, const SuggestionList *list, float y);
void draw_suggestions(Frame *frame, const View *view, const Theme *theme, Box box, const Suggestion *suggestions,
                      const SuggestionList *list);
