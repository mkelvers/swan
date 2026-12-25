#pragma once

#include <stdbool.h>

bool is_modified(void);
// The text on the left is what its file has.
void set_saved(bool byte_order_mark);
void set_unsaved(void);
bool has_byte_order_mark(void);
bool is_saving(void);
void save_document(bool choose_path);
// Asks about unsaved changes. Returns false if they have to stay, at least until they are saved.
bool may_discard(bool quitting);
void stop_saving(void);

