#include "theme.h"

static const Theme dark_theme = {
    .background = 0x1B1A19FF,
    .raised = 0x282624FF,
    .border = 0x3D3A36FF,
    .text = 0xE4E0D9FF,
    .muted = 0x8F8980FF,
    .accent = 0xE9A23BFF,
    .danger = 0xF0806BFF,
    .current_line = 0x232120FF,
    .selection = 0x4B4333FF,
    .match = 0x5E4A1CFF,
    .scrollbar = 0xE4E0D933,
};

static const Theme light_theme = {
    .background = 0xFCFBF8FF,
    .raised = 0xF3F0EAFF,
    .border = 0xD9D4CAFF,
    .text = 0x2A2825FF,
    .muted = 0x736D64FF,
    .accent = 0xB06500FF,
    .danger = 0xB3341FFF,
    .current_line = 0xF5F2ECFF,
    .selection = 0xE7DCC2FF,
    .match = 0xF7E1A6FF,
    .scrollbar = 0x2A282533,
};

const Theme *theme_for(bool dark) {
    return dark ? &dark_theme : &light_theme;
}
