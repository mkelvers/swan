#pragma once

#include "editor/commands.h"
#include "view/frame.h"
#include "view/layout.h"
#include "view/theme.h"

float sidebar_space(void);
void restart_sidebar(void);
// Works in the background.
void refresh_sidebar(void);
// After the user's own changes on the disk, so that their rows are there at once. Follow the last one with
// sidebar_changed.
void add_to_sidebar(const char *path);
void remove_from_sidebar(const char *const *paths, size_t count);
void move_in_sidebar(const char *from, const char *to);
void sidebar_changed(void);
// Selects them once they have been read, unless the user is doing something else by then. NULL is left out.
void show_copies(char *const *paths, size_t count);
void show_in_sidebar(const char *const *paths, size_t count);
// Where the first selected row is, or SIZE_MAX. Selecting that place later selects what has come there since.
size_t selected_place(void);
void select_place(size_t place);
// Without what is in a selected folder. Both the list and its paths are owned.
char **selected_paths(size_t *count);
void free_paths(char **paths, size_t count);
// Where new things go, which is the workspace if nothing is selected. The caller frees it.
char *selected_folder(void);
void name_new_in_sidebar(const char *in, bool folder);
void rename_in_sidebar(const char *path);
bool over_name(float x, float y);
void click_name(float x, int clicks, bool extend);
void drag_in_name(float x);
Box name_cursor(void);
bool in_sidebar(void);
void enter_sidebar(void);
// Gives the keys to the files too, but keeps what is selected.
void stay_in_sidebar(void);
void leave_rows(void);
bool run_in_sidebar(Command command, bool extend);
bool over_sidebar(float x, float y);
void click_file(const char *path);
bool press_sidebar(float x, float y);
void select_for_drag(const char *path);
// The caller frees it. NULL beside the list.
char *folder_at(float x, float y);
void open_folder(const char *path);
void open_sidebar_menu(float x, float y);
void toggle_in_sidebar(float x, float y);
void extend_in_sidebar(float x, float y);
void scroll_sidebar(float y);
void move_over_sidebar(float x, float y);
void leave_sidebar(void);
bool over_sidebar_edge(float x, float y);
void drag_sidebar_edge(float x);
void draw_sidebar(Frame *frame, const Theme *theme);
void stop_sidebar(void);
