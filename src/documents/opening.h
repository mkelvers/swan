#pragma once

#include "document.h"
#include "platform/platform.h"

// These block until the user has answered. Tabs can close meanwhile.
void tell(const char *title, const char *detail);
void tell_unopened(const char *path, const char *error);
// Returns the index of the button. Shows the names if there is more than one.
int ask_about(const char *title, const char *const *names, size_t count, const char *detail,
              const char *const *buttons, int button_count);
// Takes the bytes and the path, for the current tab.
void set_document(char *bytes, size_t length, char *path, FileStamp stamp, bool byte_order_mark);
// Call it after the path on the left has changed.
void open_language(void);
// Call it after another tab has come to the left.
void show_language(void);
// No language server starts before this, because they need programs of the user.
void start_servers(void);
void stop_servers(void);
// Call it after a tab has closed. The server stays for as long as any tab needs it.
void close_unneeded_server(void);
void language_installed(void);
// Goes to the tab of the file, or makes a new one.
bool open_file(const char *path, char error[ERROR_LIMIT]);
void new_document(void);
// Replaces the text on the left with another version of the file, as one step to undo. Takes the bytes.
void show_newer(LoadedFile file);
// Returns the first path if all of them are folders, or else NULL.
const char *folder_to_open(const char *const *paths, size_t count);
void reload_if_changed(void);

