#pragma once

#include "editor/commands.h"
#include "sides.h"
#include "view/frame.h"
#include "view/theme.h"

void start_previewing(void);
// Shows a place in another file next to the name on the side that leads there.
void open_preview(const Side *side, size_t from, const char *path, Position position);
void close_preview(void);
bool has_preview(void);
// Goes to the place that it shows.
void open_previewed(void);
bool over_preview(float x, float y);
bool over_preview_header(float x, float y);
void scroll_preview(float x, long rows);
// Returns false if the command isn't for the preview.
bool run_in_preview(Command command);
void draw_open_preview(Frame *frame, const Theme *theme);
void stop_previewing(void);

