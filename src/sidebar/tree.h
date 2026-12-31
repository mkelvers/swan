#pragma once

#include "git/changes.h"
#include "platform/platform.h"

typedef struct {
    char *path;
    uint64_t path_hash;
    size_t depth;
    bool folder;
    bool open;
    int64_t file; // As in its FileStamp.
    bool apart; // A link, or an open folder with a repository of its own. Git has to be asked from inside it.
    bool ignored;
    GitState state;
    bool selected;
} TreeRow;
typedef struct {
    TreeRow *rows;
    size_t count;
    size_t capacity;
    uint64_t version; // Has to change when rows come, go, move, open or close.
} Tree;
// As in the sidebar, where large and small letters are the same unless nothing else differs.
int compare_names(const char *a, const char *b);
bool tree_read(Tree *tree, const char *folder, char error[ERROR_LIMIT]);
bool tree_open(Tree *tree, size_t index, char error[ERROR_LIMIT]);
void tree_close(Tree *tree, size_t index);
// Reads everything again. Open folders stay open, unless they can't be read any more, and rows stay selected and as
// Git had them.
void tree_refresh(Tree *tree, const char *folder);
// An owned index for each path, or SIZE_MAX.
size_t *tree_find(const Tree *tree, const char *const *paths, size_t count);
// These follow what was done on the disk, without reading the folder again. A path gets a row only if the folder that it
// is in is open.
void tree_add(Tree *tree, const char *folder, const char *path);
void tree_remove(Tree *tree, const char *const *paths, size_t count);
void tree_move(Tree *tree, const char *folder, const char *from, const char *to);
void tree_learn(Tree *tree, const Tree *answer);
// Takes the rows of a copy that was refreshed. What Git said and what is selected stays.
void tree_take(Tree *tree, Tree *refreshed);
Tree tree_copy(const Tree *tree);
void tree_free(Tree *tree);
