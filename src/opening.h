#pragma once

#include "platform.h"

void tell(const char *title, const char *detail);
// Takes the bytes and the path, and shows them on the left.
void set_document(char *bytes, size_t length, char *path, FileStamp stamp, bool byte_order_mark);
// After the path on the left has changed.
void open_language(void);
void language_installed(void);
void new_document(void);
void reload_if_changed(void);

