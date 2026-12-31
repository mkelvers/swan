#pragma once

#include "platform/platform.h"

#include <limits.h>

#define UNFINISHED ".tmp"
void describe_error(char error[ERROR_LIMIT], int code);
bool temporary_path(char path[PATH_MAX], const char *name);
