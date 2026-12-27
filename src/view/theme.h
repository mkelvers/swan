#pragma once

#include "language/syntax/syntax.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t background;
    uint32_t raised;
    uint32_t title_bar;
    uint32_t border;
    uint32_t text;
    uint32_t muted;
    uint32_t file;
    uint32_t accent;
    uint32_t danger;
    uint32_t warning;
    uint32_t added;
    uint32_t changed;
    uint32_t current_line;
    uint32_t selection;
    uint32_t use;
    uint32_t match;
    uint32_t link;
    uint32_t scrollbar;
    uint32_t kinds[KIND_COUNT];
} Theme;
const Theme *theme_for(bool dark);
