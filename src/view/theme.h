#pragma once

#include "generated/view_settings.h"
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
// With only one of the two, that one is also in the place of the other.
typedef struct {
    char name[THEME_MOST + 1];
    bool has_dark;
    bool has_light;
    Theme dark;
    Theme light;
} ThemeFile;
// Ends Swan if its own theme is missing or has a mistake.
void start_themes(void);
const ThemeFile *own_theme(void);
// `standard` has the colours for what the text leaves out. With NULL, the text has to have everything.
bool theme_read(const char *text, size_t length, const ThemeFile *standard, ThemeFile *file,
                char problem[ERROR_LIMIT]);
void use_theme(const ThemeFile *file);
const Theme *theme_for(bool dark);
