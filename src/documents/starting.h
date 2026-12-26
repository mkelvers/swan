#pragma once

#include <stdbool.h>

// Replaces the document with the start view. The folder may be NULL, and then the last one stays.
void show_start(const char *folder);
void leave_start(void);
bool is_starting(void);
// Where choosing a file begins, or NULL if no folder is open.
const char *open_folder(void);
void stop_starting(void);
