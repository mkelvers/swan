#pragma once

#include "frame.h"
#include "layout.h"
#include "theme.h"

typedef struct {
    const char *name;
    bool enabled;
    bool divided; // From the row above it.
} MenuRow;
typedef struct {
    // Where it was opened. It goes to the other side if there is no room.
    float x;
    float y;
    const MenuRow *rows;
    size_t count;
    size_t selected; // SIZE_MAX if none is.
} Menu;
Box menu_box(const View *view, const Menu *menu);
// Returns false between the rows, and beside the menu.
bool menu_row_at(const View *view, const Menu *menu, float x, float y, size_t *row);
void draw_menu(Frame *frame, const View *view, const Theme *theme, const Menu *menu);
