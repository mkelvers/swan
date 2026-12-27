#pragma once

#include "platform/platform.h"

// What a recovery file is called until all of it is written.
#define UNFINISHED ".tmp"
void describe_error(char error[ERROR_LIMIT], int code);
