#pragma once

#include "sides.h"
#include "view/frame.h"
#include "view/theme.h"

// Problems are known already. The rest comes when the server answers.
void describe_at(Side *side, size_t offset, bool of_mouse);
void open_note(const char *note);
void open_note_at(Side *side, size_t offset, const char *note);
void go_to_problem(bool forward);
// Closes the preview too.
void close_popup(void);
bool has_popup(void);
// The server hasn't answered yet.
bool is_asking(void);
bool popup_is_on(const Side *side);
bool over_popup(float x, float y);
// What is under the mouse has to wait. Between a word and its popup it doesn't, and takes the place of the popup.
bool popup_blocks(float x, float y);
// Closes one that the mouse opened, a moment after the mouse has left it.
void move_near_popup(float x, float y);
void scroll_popup(long rows);
void click_popup(float x, float y, int clicks, bool extend);
void drag_in_popup(float x, float y);
// -1 above it, 1 below it, and 0 beside it.
int side_of_popup(float y);
// Returns false if nothing in it is selected.
bool copy_from_popup(void);
void draw_open_popup(Frame *frame, const Theme *theme);
void stop_informing(void);

