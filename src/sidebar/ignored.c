#include "ignored.h"

#include "editor/text/allocate.h"

#include <string.h>

// Rows that Git can be asked about at once, from inside the folder that they are all in.
typedef struct {
    const char *folder;
    TreeRow **rows;
    size_t count;
} Group;

static const char *path_inside(const char *folder, const char *path) {
    path += strlen(folder);

    return *path == '/' ? path + 1 : path;
}

// Keeps only those of the ignored rows that Git agrees with.
static void ask_git(Group group, bool heed_tracked) {
    // Git may otherwise run a program that the repository chose.
    const char *const arguments[] = {"git", "-c", "core.fsmonitor=false", "-C", group.folder,
                                     "check-ignore", "-z", "--stdin", heed_tracked ? NULL : "--no-index", NULL};
    size_t size = 0;

    for (size_t i = 0; i < group.count; i++) {
        size += strlen(group.rows[i]->path) + sizeof "./";
    }

    char *question = allocate(size);
    size_t length = 0;

    for (size_t i = 0; i < group.count; i++) {
        if (group.rows[i]->ignored) {
            const char *path = path_inside(group.folder, group.rows[i]->path);
            length += (size_t)snprintf(question + length, size - length, "./%s", path) + 1;
        }
    }

    if (length == 0) {
        free(question);
        return;
    }

    char *answer;
    size_t answer_length;
    bool answered = platform_filter(arguments, question, length, &answer, &answer_length) == 0;
    const char *next = answer;
    const char *end = answered ? answer + answer_length : answer;

    // The answer has the paths of the ignored ones, in the same order.
    for (size_t i = 0; i < group.count; i++) {
        TreeRow *row = group.rows[i];

        if (row->ignored) {
            row->ignored = next < end && strcmp(next + strlen("./"), path_inside(group.folder, row->path)) == 0;
            next += row->ignored ? strlen(next) + 1 : 0;
        }
    }

    free(answer);
    free(question);
}

static void find_in_group(Group group) {
    for (size_t i = 0; i < group.count; i++) {
        group.rows[i]->ignored = true;
    }

    // Comparing a path with all the tracked files is slow, so that is only for the few that a rule matches.
    ask_git(group, false);
    ask_git(group, true);
}

static void clear(Tree *tree) {
    for (size_t i = 0; i < tree->count; i++) {
        tree->rows[i].ignored = false;
    }
}

void find_ignored(Tree *tree, const char *folder) {
    if (!platform_has_program("git")) {
        clear(tree);
        return;
    }

    // The row of the folder whose Git knows about each row, counted from 1. The workspace itself is 0.
    size_t *groups = allocate(tree->count * sizeof *groups);
    size_t *parents = allocate(tree->count * sizeof *parents);
    TreeRow **rows = allocate(tree->count * sizeof(TreeRow *));

    for (size_t i = 0; i < tree->count; i++) {
        size_t parent = i;

        while (parent > 0 && tree->rows[parent - 1].depth >= tree->rows[i].depth) {
            parent = parents[parent - 1];
        }

        parents[i] = parent;
        groups[i] = parent == 0 || tree->rows[parent - 1].apart ? parent : groups[parent - 1];
    }

    // The groups are in the order of the list, so whether a folder is ignored is known before its contents.
    for (size_t group = 0; group <= tree->count; group++) {
        const TreeRow *top = group > 0 ? &tree->rows[group - 1] : NULL;

        if (top && !(top->apart && top->open)) {
            continue;
        }

        Group inside = {top ? top->path : folder, rows, 0};

        for (size_t i = group; i < tree->count && (!top || tree->rows[i].depth > top->depth); i++) {
            if (groups[i] == group) {
                rows[inside.count++] = &tree->rows[i];
            }
        }

        if (!top || !top->ignored) {
            find_in_group(inside);
            continue;
        }

        for (size_t i = 0; i < inside.count; i++) {
            rows[i]->ignored = true;
        }
    }

    free(groups);
    free(parents);
    free(rows);
}
