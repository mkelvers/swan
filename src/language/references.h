#pragma once

#include "editor/commands.h"
#include "server/server.h"
#include "view/draw.h"

// The places where a name is used, as a text of its own in a tab.
typedef struct References References;
void references_free(References *references);
const char *references_name(const References *references);
// Shows them in the tab for the name, or in a new one. The places are in the order of server_find_references, and those
// that declare the name are left out.
void show_references(const char *name, const Reference *places, size_t count);
// The rest is for when they are in the current tab.
void open_reference(size_t offset);
void click_reference(float x, float y);
void select_reference_at(float x, float y);
// Goes to the next place for a command that goes a line up or down. Returns false for all others.
bool move_in_references(Command command);
// More is known about what headers import, or about the languages, so every list looks again when it is drawn.
void recheck_references(void);
void prepare_references(DrawOptions *options);
