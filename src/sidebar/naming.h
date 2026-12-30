#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"
#include "view/theme.h"

void name_new(const char *in, bool folder);
void name_again(const char *path);
bool is_naming(void);
Editor *name_field(void);
// NULL unless something new gets a name.
const char *new_name_folder(void);
// NULL unless something that is there gets another name.
const char *old_name_path(void);
// Call it after files have changed, because the name may be taken now.
void check_name(void);
// Returns false if the command isn't for a field.
bool run_in_name(Command command, bool extend);
void type_in_name(const char *text, size_t length, size_t start, size_t end);
void compose_in_name(const char *text, size_t length, size_t cursor);
// Stays open as long as the name can't be used.
void finish_name(void);
void cancel_name(void);
void click_name_field(Box text, float x, int clicks, bool extend);
void drag_in_name_field(Box text, float x);
void draw_name(Frame *frame, const View *view, const Theme *theme, float y, float width, size_t depth, bool open);
