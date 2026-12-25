#pragma once

#include "view/frame.h"
#include "view/layout.h"
#include "view/theme.h"

void start_searching(void);
void open_find(void);
void close_find(void);
bool is_finding(void);
void find_again(bool forward);
// After the text in the field has changed.
void update_find(void);
// The first match after this place is the one that typing in the field goes to.
void find_starts_at(size_t offset);
Editor *find_field(void);
bool in_find_field(void);
void leave_find_field(void);
// Returns NULL while the bar is closed.
char *visible_query(size_t *length);
bool over_find_bar(float x, float y);
void click_find_field(float x, int clicks, bool extend);
void drag_in_find_field(float x);
// Where the cursor of the field is on the side that has the keyboard.
Box find_cursor(void);
void draw_find(Frame *frame, const Theme *theme, bool cursor_visible);
void stop_searching(void);

