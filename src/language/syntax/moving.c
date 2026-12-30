#include "editor/text/allocate.h"
#include "parsing.h"

// Moving a tree takes half a millisecond if this many of its nodes were removed, and a second for a huge file.
#ifndef MANY_NODES
#define MANY_NODES 10000
#endif
#define SMALL_EDIT (BLOCK_BYTES / 2)

TSPoint point_at(const Buffer *text, size_t offset) {
    size_t line = buffer_line_at(text, offset);

    return (TSPoint){(uint32_t)line, (uint32_t)(offset - buffer_line_start(text, line))};
}

void edit_tree(TSTree *tree, const Buffer *before, const Buffer *after, Change change) {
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

static size_t node_start(TSTreeCursor *cursor, uint32_t number) {
    ts_tree_cursor_goto_descendant(cursor, number);

    return ts_node_start_byte(ts_tree_cursor_current_node(cursor));
}

static bool removes_much(const TSTree *tree, Change change) {
    TSNode root = ts_tree_root_node(tree);
    uint32_t count = ts_node_descendant_count(root);

    // Even in dense code, a byte has no more than two or three nodes, and counting is slow in very deep trees.
    if (count <= MANY_NODES || change.old_end - change.start < MANY_NODES / 4) {
        return false;
    }

    // Nodes are numbered in the order in which they start.
    TSTreeCursor cursor = ts_tree_cursor_new(root);
    uint32_t first = 0;
    uint32_t end = count - MANY_NODES;

    while (first < end) {
        uint32_t middle = first + (end - first) / 2;

        if (node_start(&cursor, middle) < change.start) {
            first = middle + 1;
        } else {
            end = middle;
        }
    }

    bool much = first + MANY_NODES < count && node_start(&cursor, first + MANY_NODES) < change.old_end;
    ts_tree_cursor_delete(&cursor);

    return much;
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

    if (syntax->tree && changed && removes_much(syntax->tree, change)) {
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

    if ((!is_before && change.start <= gap->new_end) || removed > SMALL_EDIT || added > SMALL_EDIT) {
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
