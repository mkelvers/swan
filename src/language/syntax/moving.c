#include "editor/text/allocate.h"
#include "parsing.h"

// Moving a tree takes up to 1.5 ms if this much was removed, and a second for a huge file.
#define LARGE_REMOVAL (BLOCK_BYTES * 2)

static TSPoint point_at(const Buffer *text, size_t offset) {
    size_t line = buffer_line_at(text, offset);

    return (TSPoint){(uint32_t)line, (uint32_t)(offset - buffer_line_start(text, line))};
}

static void edit_tree(TSTree *tree, const Buffer *before, const Buffer *after, Change change) {
    TSInputEdit edit = {
        .start_byte = (uint32_t)change.start,
        .old_end_byte = (uint32_t)change.old_end,
        .new_end_byte = (uint32_t)change.new_end,
        .start_point = point_at(before, change.start),
        .old_end_point = point_at(before, change.old_end),
        .new_end_point = point_at(after, change.new_end),
    };
    ts_tree_edit(tree, &edit);
}

void move_tree(TSTree *tree, const Buffer *before, const Buffer *after) {
    Change change;

    if (buffer_difference(before, after, &change)) {
        edit_tree(tree, before, after, change);
    }
}

static size_t place_after(size_t place, Change change) {
    return place >= change.old_end ? place - change.old_end + change.new_end
           : place > change.start  ? change.start
                                   : place;
}

static void move_parts(Syntax *syntax, const Buffer *text) {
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

static void set_text(Syntax *syntax, Buffer *text) {
    move_parts(syntax, text);
    buffer_free(syntax->text);
    syntax->text = text;
}

const Buffer *newest_text(const Syntax *syntax) {
    return syntax->newest ? syntax->newest : syntax->text;
}

bool follow_text(Syntax *syntax, const Buffer *before, const Buffer *after) {
    Change change;
    bool changed = buffer_difference(before, after, &change);
    Buffer *newest = NULL;

    if (syntax->tree && changed && change.old_end - change.start > LARGE_REMOVAL) {
        newest = buffer_copy(after);
        syntax->gap = change;
    } else if (syntax->tree && changed) {
        edit_tree(syntax->tree, before, after, change);
    }

    set_text(syntax, buffer_copy(newest ? before : after));
    buffer_free(syntax->newest);
    syntax->newest = newest;

    return changed;
}

bool edit_beside_gap(Syntax *syntax, const Buffer *text) {
    Change change;
    Change *gap = &syntax->gap;

    if (!syntax->newest || !buffer_difference(syntax->newest, text, &change)) {
        return syntax->newest;
    }

    size_t removed = change.old_end - change.start;
    size_t added = change.new_end - change.start;
    bool is_before = change.old_end < gap->start;

    if ((!is_before && change.start <= gap->new_end) || removed > LARGE_REMOVAL || added > LARGE_REMOVAL) {
        return false;
    }

    size_t start = is_before ? change.start : change.start - gap->new_end + gap->old_end;
    char *bytes = allocate(added + 1);
    buffer_read(text, change.start, added, bytes);
    Buffer *edited = buffer_copy(syntax->text);
    buffer_replace(edited, start, start + removed, bytes, added);
    free(bytes);
    move_tree(syntax->tree, syntax->text, edited);
    set_text(syntax, edited);
    buffer_free(syntax->newest);
    syntax->newest = buffer_copy(text);

    if (is_before) {
        gap->start += added - removed;
        gap->old_end += added - removed;
        gap->new_end += added - removed;
    }

    return true;
}
