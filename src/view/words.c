#include "words.h"

#include "editor/text/unicode.h"
#include "editor/text/walk.h"

#include <string.h>

bool is_blank(const char *cluster, size_t size) {
    return (unsigned char)*cluster < ' ' || (*cluster == ' ' && size == 1);
}

size_t count_columns(const char *text, size_t limit) {
    size_t length = strlen(text);
    size_t column = 0;

    for (size_t i = 0; i < length && column < limit;) {
        size_t size = unicode_cluster(text + i, length - i);
        column += walk_columns(text + i, size, column, 1);
        i += size;
    }

    return column < limit ? column : limit;
}

size_t draw_words(Frame *frame, const View *view, float x, float y, const char *text, size_t limit, uint32_t color) {
    size_t length = strlen(text);
    size_t column = 0;

    for (size_t i = 0; i < length;) {
        size_t size = unicode_cluster(text + i, length - i);
        size_t columns = walk_columns(text + i, size, column, 1);
        bool cut = column + columns + (i + size < length) > limit;
        float left = view_snap(view, (double)x + (double)column * (double)view->font.cell_width);

        if (cut) {
            if (column < limit) {
                frame_character(frame, left, y, view->font.cell_width, view->font.line_height, color, "\xE2\x80\xA6", 3);
            }

            return limit;
        }

        if (!is_blank(text + i, size)) {
            frame_character(frame, left, y, (float)columns * view->font.cell_width, view->font.line_height, color,
                            text + i, size);
        }

        column += columns;
        i += size;
    }

    return column;
}
