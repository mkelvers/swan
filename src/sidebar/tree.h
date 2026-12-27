#pragma once

#include "platform/platform.h"

typedef struct {
    char *path;
    size_t depth;
    bool folder;
    bool open;
    int64_t file; // As in its FileStamp.
    bool apart; // A link, or an open folder with a repository of its own. Git has to be asked from inside it.
    bool ignored; // By Git, as far as is known.
} TreeRow;
// The contents of a folder as they show in a list, where those of an open folder come right after it.
typedef struct {
    TreeRow *rows;
    size_t count;
    size_t capacity;
} Tree;
// Starts again, with every folder closed.
bool tree_read(Tree *tree, const char *folder, char error[ERROR_LIMIT]);
// The folder stays closed if it can't be read.
bool tree_open(Tree *tree, size_t index, char error[ERROR_LIMIT]);
void tree_close(Tree *tree, size_t index);
// Reads everything again. Open folders stay open, unless they can't be read any more, and ignored rows stay ignored.
void tree_refresh(Tree *tree, const char *folder);
Tree tree_copy(const Tree *tree);
void tree_free(Tree *tree);
