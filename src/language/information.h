#pragma once

#include "view/frame.h"
#include "view/theme.h"

// The server can answer later, so has_popup can still be false after this.
void describe_at(size_t offset, bool of_mouse);
void open_note(const char *note);
void open_note_at(size_t offset, const char *note);
void go_to_problem(bool forward);
void close_popup(void);
bool has_popup(void);
bool is_asking(void);
bool over_popup(float x, float y);
// True if what is under the mouse may not open a popup. Between a word and the popup that the mouse opened for it, it
// may, unless text in the popup is selected.
bool popup_blocks(float x, float y);
// Closes it only a moment later, and only if the mouse opened it.
void move_near_popup(float x, float y);
void scroll_popup(long rows);
void click_popup(float x, float y, int clicks, bool extend);
void drag_in_popup(float x, float y);
// -1 above it, 1 below it, and 0 beside it.
int side_of_popup(float y);
bool copy_from_popup(void);
void draw_open_popup(Frame *frame, const Theme *theme);
void stop_informing(void);

