#pragma once

#include "language/server/positions.h"

// From where a name is declared or defined, it shows where the name is used instead. Going back leads to `from`.
void define_at(size_t offset, size_t from);
typedef struct {
    size_t offset;
    size_t from;
} DefinitionPlace;
// Returns false if no answer is to come. Both places are in the same line.
bool awaits_definition(DefinitionPlace *place);
void go_to_definition(size_t offset, const char *path, Position start, Position end);
// Needs a list in the current tab.
void go_to_reference(const char *path, Position start, Position end);
void go_back(void);
// Call it when the user goes on with something else, so that what they waited for can't get in the way. A list that is
// already in sight goes on growing.
void forget_definition(void);
// Call it before another tab takes the place of this one.
void leave_definition(void);
void forget_visits(void);
void move_visits(const char *from, const char *to);
void stop_defining(void);
