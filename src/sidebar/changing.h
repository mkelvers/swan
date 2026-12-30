#pragma once

#include "documents/tabs.h"

#include <stdbool.h>
#include <stddef.h>

// These tell the user what went wrong, and never replace anything. Making and renaming fail if the name is taken, and
// the others add "copy" to it. Every change but deleting can be undone until another workspace opens.
bool make_file(const char *path);
bool make_folder(const char *path);
bool change_name(const char *from, const char *to);
// Asks first. They are gone for good once a background task is done.
void delete_files(char *const *paths, size_t count);
void move_files(char *const *paths, size_t count, const char *folder);
// The copies are there once a background task is done.
void copy_files(char *const *paths, size_t count, const char *folder);
void duplicate_files(char *const *paths, size_t count);
// For a save.
bool has_waiting_change(void);
// Also while files are copied or deleted in the background.
bool is_changing_files(void);
// Whether a deletion in the background is about its file.
bool is_being_deleted(const Tab *tab);
void paste_files(const char *folder);
bool can_undo_change(void);
bool can_redo_change(void);
void undo_change(void);
void redo_change(void);
void forget_changes(void);
