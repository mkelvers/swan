#pragma once

#include "editor/editor.h"
#include "generated/view_settings.h"
#include "language/server/server.h"
#include "language/syntax/syntax.h"
#include "view/layout.h"

typedef struct {
    Editor editor;
    Syntax *syntax;
    char *path; // NULL if the text has no file yet, or if it is a list.
    FileStamp stamp;
    View view;
    float x;
    float y;
} Side;
typedef struct {
    Side left; // The current tab. Empty while no tab is open.
    Server *server;
    float width;
    float height;
    float font_size;
} App;
extern App app;
const char *name_of(const char *path);
// The caller frees these two.
char *folder_of(const char *path);
char *path_in_folder(const char *folder, const char *name);
// Returns what comes after the folder, which is empty for the folder itself. NULL if the path isn't in it.
const char *rest_of_path(const char *folder, const char *path);
bool inside(Box box, float x, float y);
bool same_stamp(FileStamp a, FileStamp b);
bool exists(FileStamp stamp);
bool character_at(float x, float y, size_t *offset);
// The text that typing changes: the document, or the field that has the keyboard.
Editor *focused(void);
// Call it after the window, the sidebar or the bar with the tabs has another size.
void place_sides(void);
void set_font_size(float size);
// Only applies what is different, so that a size from zooming stays until the setting itself changes.
void change_view(const ViewSettings *before, const ViewSettings *now);
