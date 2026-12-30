#pragma once

#include "language/syntax/syntax.h"
#include "platform/platform.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t background;
    uint32_t panel;
    uint32_t title_bar;
    uint32_t border;
    uint32_t accent;
    uint32_t scrollbar;
    uint32_t text;
    uint32_t muted;
    uint32_t file_name;
    uint32_t link;
    uint32_t current_line;
    uint32_t selection;
    uint32_t same_name;
    uint32_t search_result;
    uint32_t error;
    uint32_t warning;
    uint32_t added;
    uint32_t changed;
    uint32_t deleted;
    uint32_t kinds[KIND_COUNT];
    uint32_t logo[3]; // From the lightest to the darkest.
} Theme;
// Reads the themes that are part of Swan. If one is missing or has a mistake, Swan can't draw and stops.
void start_themes(void);
// Returns false if there is a problem, and leaves the theme alone then.
bool theme_read(const char *text, size_t length, Theme *theme, char problem[ERROR_LIMIT]);
const Theme *theme_for(bool dark);
