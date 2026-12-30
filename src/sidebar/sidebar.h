#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"
#include "view/theme.h"

// The files of the workspace. It isn't there without one.
float sidebar_space(void);
// Shows the files of the workspace that is open now, or nothing without one.
void restart_sidebar(void);
// Reads them again in the background.
void refresh_sidebar(void);
// After the user's own changes on the disk, so that their rows are there at once. Follow the last one with
// sidebar_changed.
void add_to_sidebar(const char *path);
void remove_from_sidebar(const char *const *paths, size_t count);
void move_in_sidebar(const char *from, const char *to);
void sidebar_changed(void);
// Opens the folders that they are in, and selects them.
void show_in_sidebar(const char *const *paths, size_t count);
// Where the first selected row is, or SIZE_MAX. Selecting that place later selects what has come there since.
size_t selected_place(void);
void select_place(size_t place);
// Without what is in a selected folder. Both the list and its paths are owned.
char **selected_paths(size_t *count);
void free_paths(char **paths, size_t count);
// The folder that new things go in, which is owned.
char *selected_folder(void);
// Shows the field for a name where the new one will be, or in place of the old name.
void name_new_in_sidebar(const char *in, bool folder);
void rename_in_sidebar(const char *path);
bool over_name(float x, float y);
void click_name(float x, int clicks, bool extend);
void drag_in_name(float x);
Box name_cursor(void);
// Whether keys go to the files and not to the text. Nothing is selected otherwise.
bool in_sidebar(void);
void enter_sidebar(void);
// Without changing what is selected.
void stay_in_sidebar(void);
void leave_rows(void);
// Returns false if the command isn't for the files.
bool run_in_sidebar(Command command, bool extend);
bool over_sidebar(float x, float y);
// Opens it, or closes it if it is an open folder.
void click_file(const char *path);
// Whether a press there is on a file or a folder, which can be dragged from there.
bool press_sidebar(float x, float y);
// Leaves the selection as it is if the path is part of it.
void select_for_drag(const char *path);
// The folder that something goes to when it is dropped there. It is owned, and NULL beside the list.
char *folder_at(float x, float y);
void open_folder(const char *path);
// Selects what is there, unless it already is, and opens the menu for it.
void open_sidebar_menu(float x, float y);
// Selects the row that is there too, or not any more.
void toggle_in_sidebar(float x, float y);
// Selects everything up to the row that is there.
void extend_in_sidebar(float x, float y);
void scroll_sidebar(float y);
void move_over_sidebar(float x, float y);
void leave_sidebar(void);
// The line that ends it, which can be dragged. It is a little wider than it looks.
bool over_sidebar_edge(float x, float y);
void drag_sidebar_edge(float x);
void draw_sidebar(Frame *frame, const Theme *theme);
void stop_sidebar(void);
