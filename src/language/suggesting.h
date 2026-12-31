#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/theme.h"

void ask_for_suggestions(char trigger);
void suggest_after_typing(const char *text, size_t length);
void suggest_after_deleting(void);
void close_suggestions(void);
bool suggestions_visible(void);
bool over_suggestions(float x, float y);
bool run_in_suggestions(Command command);
void click_suggestion(float y);
void scroll_suggestions(long rows);
void draw_visible_suggestions(Frame *frame, const Theme *theme);

