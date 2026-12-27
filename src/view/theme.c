#include "theme.h"

static const Theme dark_theme = {
    .background = 0x0B0B0EFF,
    .raised = 0x17171CFF,
    .title_bar = 0x26262DFF,
    .border = 0x34343DFF,
    .text = 0xF1F1F4FF,
    .muted = 0x91919BFF,
    .file = 0xC1C1C8FF,
    .accent = 0xFE75C9FF,
    .danger = 0xFF626BFF,
    .warning = 0xFFA53BFF,
    .added = 0x5FDB8AFF,
    .changed = 0xC9A24AFF,
    .current_line = 0x141419FF,
    .selection = 0x313974FF,
    .use = 0x23263FFF,
    .match = 0x642352FF,
    .link = 0x68B3FEFF,
    .scrollbar = 0xF1F1F433,
    .kinds = {
        [KIND_TEXT] = 0xF1F1F4FF,
        [KIND_KEYWORD] = 0xFF68BEFF,
        [KIND_STRING] = 0x52F184FF,
        [KIND_COMMENT] = 0x8D8DA1FF,
        [KIND_NUMBER] = 0xBA98FFFF,
        [KIND_FUNCTION] = 0x68B3FEFF,
        [KIND_TYPE] = 0x4EEDFDFF,
        [KIND_CONSTANT] = 0xFF7D81FF,
        [KIND_PUNCTUATION] = 0xB0B0B7FF,
    },
};

static const Theme light_theme = {
    .background = 0xFFFFFFFF,
    .raised = 0xF3F3F6FF,
    .title_bar = 0xE2E2E8FF,
    .border = 0xD0D0D6FF,
    .text = 0x15151AFF,
    .muted = 0x676874FF,
    .file = 0x3E3F47FF,
    .accent = 0xCC048CFF,
    .danger = 0xC4042CFF,
    .warning = 0xC24700FF,
    .added = 0x08702FFF,
    .changed = 0x7D5A00FF,
    .current_line = 0xF3F3F6FF,
    .selection = 0xCCD5FEFF,
    .use = 0xE6EAFFFF,
    .match = 0xFFC8E6FF,
    .link = 0x0259D3FF,
    .scrollbar = 0x15151A33,
    .kinds = {
        [KIND_TEXT] = 0x15151AFF,
        [KIND_KEYWORD] = 0xC30380FF,
        [KIND_STRING] = 0x027B2FFF,
        [KIND_COMMENT] = 0x6D6D7AFF,
        [KIND_NUMBER] = 0x7927D6FF,
        [KIND_FUNCTION] = 0x0259D3FF,
        [KIND_TYPE] = 0x04728AFF,
        [KIND_CONSTANT] = 0xC9092EFF,
        [KIND_PUNCTUATION] = 0x4C4C52FF,
    },
};

const Theme *theme_for(bool dark) {
    return dark ? &dark_theme : &light_theme;
}
