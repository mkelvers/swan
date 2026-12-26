#pragma once

#include "editor/editor.h"
#include "language/server/server.h"
#include "language/syntax/syntax.h"
#include "view/layout.h"

#define DEFAULT_FONT_SIZE 13.0f

typedef struct {
    Editor editor;
    Syntax *syntax;
    char *path;
    FileStamp stamp;
    View view;
    float x;
    float y;
} Side;
typedef struct {
    Side left;
    Side right; // Only to read. It has a path while it is open.
    Side *side; // The one that the keyboard goes to.
    Server *server;
    float width;
    float height;
    float font_size;
} App;
extern App app;
const char *name_of(const char *path);
bool inside(Box box, float x, float y);
bool same_stamp(FileStamp a, FileStamp b);
bool exists(FileStamp stamp);
Side *side_at(float x);
bool character_at(const Side *side, float x, float y, size_t *offset);
// The text that typing changes: one of the sides, or the field to find something.
Editor *focused(void);
void focus_side(Side *side);
// Beside the sidebar and below the bar with the tabs. Splits that place in two while the right side is open.
void place_sides(void);
void set_font_size(float size);
bool load_side(Side *side, const char *path, char error[ERROR_LIMIT]);
void unload_side(Side *side);
// The server may name it by another path, such as where a link leads.
bool is_on_left(const char *path);
bool on_screen(const char *path);
bool load_right(const char *path, char error[ERROR_LIMIT]);
void close_right(void);
void reload_right_if_changed(void);

