#pragma once

#include "editor/find.h"
#include "sides.h"

enum { MARK_LIMIT = 2 };
// Goes to the definition, or shows it in a preview if it is in another file. Going back leads to from.
void define_at(size_t offset, size_t from);
// Remembers where the last definition was asked for.
void go_to_new(const char *path, Position position);
void go_back(void);
// Those on the left stay for as long as its file does.
void forget_visits(bool of_left);
void tell_unreadable(const char *path, const char *error);
void mark_word(const Side *side, size_t offset);
void clear_marks(void);
size_t marks_on(const Side *side, Match marks[MARK_LIMIT]);
void stop_defining(void);

