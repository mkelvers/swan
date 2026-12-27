#pragma once

#include <stdbool.h>
#include <stddef.h>

// Changes what is on disk, and tells what went wrong. Nothing is ever replaced: where a name is taken, the new one gets
// "copy" in its name. Every change but deleting can be undone until another workspace opens.
bool make_file(const char *path);
bool make_folder(const char *path);
bool change_name(const char *from, const char *to);
// Asks first. They are gone for good once a background task is done.
void delete_files(char *const *paths, size_t count);
void move_files(char *const *paths, size_t count, const char *folder);
// The copies are there once a background task is done.
void copy_files(char *const *paths, size_t count, const char *folder);
// Copies each beside itself.
void duplicate_files(char *const *paths, size_t count);
// Moves or copies what is on the clipboard.
void paste_files(const char *folder);
bool can_undo_change(void);
bool can_redo_change(void);
void undo_change(void);
void redo_change(void);
void forget_changes(void);
