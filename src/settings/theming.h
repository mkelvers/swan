#pragma once

#include "generated/view_settings.h"

#include <stddef.h>

// Reads the themes in the folder that are new or changed.
void check_themes(const char *folder);
void show_theme(const char *name, AppearanceSetting appearance);
const char *shown_theme(void);
// Shows another theme in place of that one, until it is called with NULL.
void preview_theme(const char *name);
// The caller frees each name and the list.
char **theme_names(size_t *count);
void stop_theming(void);
