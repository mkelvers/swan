#include "cursor.h"

#include "editor/text/walk.h"

size_t cursor_line_text(const Buffer *buffer, size_t line) {
    size_t offset = buffer_line_start(buffer, line);
    size_t end = buffer_line_end(buffer, line);
    char byte;

    while (offset < end && buffer_read(buffer, offset, 1, &byte) && (byte == ' ' || byte == '\t')) {
        offset++;
    }

    return offset;
}

static size_t vertical_target(const Editor *editor, size_t head, bool down, size_t lines, size_t *goal) {
    const Buffer *buffer = editor->buffer;
    size_t line = buffer_line_at(buffer, head);
    size_t last = buffer_line_count(buffer) - 1;

    if (*goal == NO_GOAL) {
        *goal = walk_to_offset(buffer, line, head, editor->tab_width).column;
    }

    if (!down && line == 0) {
        return 0;
    }

    if (down && line == last) {
        return buffer_length(buffer);
    }

    if (down) {
        line = last - line < lines ? last : line + lines;
    } else {
        line = line < lines ? 0 : line - lines;
    }

    return walk_to_column(buffer, line, *goal, editor->tab_width).offset;
}

size_t cursor_target(const Editor *editor, const Selection *selection, Command command, size_t page, size_t *goal) {
    const Buffer *buffer = editor->buffer;
    size_t head = selection->head;
    size_t line = buffer_line_at(buffer, head);
    *goal = NO_GOAL;

    switch (command) {
    case COMMAND_LEFT:
        return walk_previous(buffer, head);
    case COMMAND_RIGHT:
        return walk_next(buffer, head);
    case COMMAND_WORD_LEFT:
        return walk_word_left(buffer, head);
    case COMMAND_WORD_RIGHT:
        return walk_word_right(buffer, head);
    case COMMAND_LINE_START: {
        size_t text = cursor_line_text(buffer, line);

        return head == text ? buffer_line_start(buffer, line) : text;
    }
    case COMMAND_LINE_END:
        return buffer_line_end(buffer, line);
    case COMMAND_DOCUMENT_START:
        return 0;
    case COMMAND_DOCUMENT_END:
        return buffer_length(buffer);
    case COMMAND_UP:
    case COMMAND_DOWN:
        *goal = selection->goal;
        return vertical_target(editor, head, command == COMMAND_DOWN, 1, goal);
    case COMMAND_PAGE_UP:
    case COMMAND_PAGE_DOWN:
        *goal = selection->goal;
        return vertical_target(editor, head, command == COMMAND_PAGE_DOWN, page, goal);
    default:
        return head;
    }
}
