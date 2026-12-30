#include "parsing.h"

static TSPoint point_at(const Buffer *text, size_t offset) {
    size_t line = buffer_line_at(text, offset);

    return (TSPoint){(uint32_t)line, (uint32_t)(offset - buffer_line_start(text, line))};
}

bool move_tree(TSTree *tree, const Buffer *before, const Buffer *after) {
    Change change;

    if (!buffer_difference(before, after, &change)) {
        return false;
    }

    TSInputEdit edit = {
        .start_byte = (uint32_t)change.start,
        .old_end_byte = (uint32_t)change.old_end,
        .new_end_byte = (uint32_t)change.new_end,
        .start_point = point_at(before, change.start),
        .old_end_point = point_at(before, change.old_end),
        .new_end_point = point_at(after, change.new_end),
    };
    ts_tree_edit(tree, &edit);

    return true;
}

static size_t place_after(size_t place, Change change) {
    return place >= change.old_end ? place - change.old_end + change.new_end
           : place > change.start  ? change.start
                                   : place;
}

void move_parts(Syntax *syntax, const Buffer *text) {
    Change change;

    if (syntax->part_count == 0 || !buffer_difference(syntax->text, text, &change)) {
        return;
    }

    for (size_t i = 0; i < syntax->part_count; i++) {
        Part *part = &syntax->parts[i];
        part->start = place_after(part->start, change);
        part->end = place_after(part->end, change);
        part->current = false;
    }
}
