#pragma once

#include "document.h"
#include "platform/platform.h"

void tell(const char *title, const char *detail);
// About a file or a folder that couldn't be opened.
void tell_unopened(const char *path, const char *error);
// The names are listed before the detail if there is more than one.
int ask_about(const char *title, const char *const *names, size_t count, const char *detail,
              const char *const *buttons, int button_count);
// Takes the bytes and the path, and puts them in the current tab.
void set_document(char *bytes, size_t length, char *path, FileStamp stamp, bool byte_order_mark);
// After the path on the left has changed.
void open_language(void);
// After another tab has come to the left.
void show_language(void);
// Language servers wait for this, as they need programs of the user.
void start_servers(void);
void stop_servers(void);
// While the current tab has no server, the last one stays for as long as another tab needs it.
void close_unneeded_server(void);
void language_installed(void);
// Goes to its tab, or opens it in a new one. Returns false if it can't be read.
bool open_file(const char *path, char error[ERROR_LIMIT]);
void new_document(void);
// Shows another version of the file on the left, in the same place. Takes the bytes.
void show_newer(LoadedFile file);
// The first one if all of them are folders, or else NULL.
const char *folder_to_open(const char *const *paths, size_t count);
void reload_if_changed(void);

