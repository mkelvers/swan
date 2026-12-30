#pragma once

#include "platform/platform.h"

#include <limits.h>

// What a recovery file is called until all of it is written.
#define UNFINISHED ".tmp"
void describe_error(char error[ERROR_LIMIT], int code);
// Where a temporary file with this name belongs. Returns false if there is no place for it.
bool temporary_path(char path[PATH_MAX], const char *name);
