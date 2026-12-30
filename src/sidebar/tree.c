#include "tree.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"

#include <stdatomic.h>
#include <string.h>

typedef struct {
    const TreeRow **rows;
    size_t mask;
} Known;

// Trees are made in the background too.
static uint64_t next_version(void) {
    static atomic_ullong version;

    return ++version;
}

static uint64_t hash_of(const char *path) {
    uint64_t hash = 14695981039346656037u;

    for (; *path; path++) {
        hash = (hash ^ (unsigned char)*path) * 1099511628211u;
    }

    return hash;
}

// The ones that Zed hides.
static bool is_hidden(const char *name) {
    static const char *const hidden[] = {".git", ".svn", ".hg", ".jj", ".sl", ".repo", "CVS", ".DS_Store", "Thumbs.db"};

    for (size_t i = 0; i < sizeof hidden / sizeof *hidden; i++) {
        if (strcmp(name, hidden[i]) == 0) {
            return true;
        }
    }

    // What Swan is still writing.
    return strncmp(name, ".swan-copy-", 11) == 0 || strncmp(name, ".swan-save-", 11) == 0;
}

static int compare_names(const char *a, const char *b) {
    size_t a_left = strlen(a);
    size_t b_left = strlen(b);
    // Two names can differ in case alone.
    int exact = strcmp(a, b);

    while (a_left > 0 && b_left > 0) {
        size_t a_size;
        size_t b_size;
        uint32_t x = unicode_fold(unicode_decode(a, a_left, &a_size));
        uint32_t y = unicode_fold(unicode_decode(b, b_left, &b_size));

        if (x != y) {
            return x < y ? -1 : 1;
        }

        a += a_size;
        b += b_size;
        a_left -= a_size;
        b_left -= b_size;
    }

    return a_left == b_left ? exact : a_left > 0 ? 1 : -1;
}

static int by_name(const void *a, const void *b) {
    const FolderEntry *x = a;
    const FolderEntry *y = b;

    return x->folder != y->folder ? y->folder - x->folder : compare_names(x->name, y->name);
}

static const TreeRow **place_in(Known known, const char *path, uint64_t hash) {
    size_t place = hash & known.mask;

    while (known.rows[place] && (known.rows[place]->path_hash != hash || strcmp(known.rows[place]->path, path) != 0)) {
        place = (place + 1) & known.mask;
    }

    return &known.rows[place];
}

static Known know(const Tree *tree) {
    size_t size = 2;

    while (size < 2 * tree->count) {
        size *= 2;
    }

    Known known = {allocate(size * sizeof *known.rows), size - 1};
    memset(known.rows, 0, size * sizeof *known.rows);

    for (size_t i = 0; i < tree->count; i++) {
        *place_in(known, tree->rows[i].path, tree->rows[i].path_hash) = &tree->rows[i];
    }

    return known;
}

static const TreeRow *known_row(Known known, const char *path, uint64_t hash) {
    return known.rows ? *place_in(known, path, hash) : NULL;
}

static char *join(const char *folder, const char *name) {
    size_t length = strlen(folder);
    bool ends = length > 0 && folder[length - 1] == '/';
    size_t size = length + strlen(name) + 2;
    char *path = allocate(size);
    snprintf(path, size, "%s%s%s", folder, ends ? "" : "/", name);

    return path;
}

static void make_room(Tree *tree, size_t count) {
    if (tree->count + count > tree->capacity) {
        tree->capacity = 2 * tree->capacity + count;
        tree->rows = reallocate(tree->rows, tree->capacity * sizeof *tree->rows);
    }
}

static size_t end_of(const Tree *tree, size_t index) {
    size_t end = index + 1;

    while (end < tree->count && tree->rows[end].depth > tree->rows[index].depth) {
        end++;
    }

    return end;
}

// Takes the rows of the other tree.
static void put_in(Tree *tree, size_t index, Tree *added) {
    make_room(tree, added->count);
    memmove(tree->rows + index + added->count, tree->rows + index, (tree->count - index) * sizeof *tree->rows);

    if (added->count > 0) {
        memcpy(tree->rows + index, added->rows, added->count * sizeof *tree->rows);
    }

    tree->count += added->count;
    tree->version = next_version();
    free(added->rows);
    *added = (Tree){0};
}

static Tree take_out(Tree *tree, size_t start, size_t end) {
    Tree taken = {0};
    make_room(&taken, end - start);

    if (end > start) {
        memcpy(taken.rows, tree->rows + start, (end - start) * sizeof *tree->rows);
    }

    taken.count = end - start;
    memmove(tree->rows + start, tree->rows + end, (tree->count - end) * sizeof *tree->rows);
    tree->count -= taken.count;
    tree->version = next_version();

    return taken;
}

static bool add_contents(Tree *tree, const char *folder, size_t depth, Known known, bool *repository,
                         char error[ERROR_LIMIT]) {
    FolderEntry *entries;
    size_t count;

    if (!platform_list(folder, &entries, &count, error)) {
        return false;
    }

    qsort(entries, count, sizeof *entries, by_name);
    *repository = false;

    for (size_t i = 0; i < count; i++) {
        FolderEntry entry = entries[i];
        *repository |= strcmp(entry.name, ".git") == 0;

        if (!is_hidden(entry.name)) {
            char *path = join(folder, entry.name);
            size_t index = tree->count;
            uint64_t hash = hash_of(path);
            const TreeRow *before = known_row(known, path, hash);
            make_room(tree, 1);
            tree->rows[tree->count++] = (TreeRow){.path = path,
                                                    .path_hash = hash,
                                                    .depth = depth,
                                                    .folder = entry.folder,
                                                    .file = entry.file,
                                                    .apart = entry.link,
                                                    .ignored = before && before->ignored,
                                                    .state = before ? before->state : GIT_SAME,
                                                    .selected = before && before->selected};

            if (entry.folder && before && before->open) {
                char ignored[ERROR_LIMIT];
                bool inner = false;
                bool opened = add_contents(tree, path, depth + 1, known, &inner, ignored);
                tree->rows[index].open = opened;
                tree->rows[index].apart |= inner;
            }
        }

        free(entry.name);
    }

    free(entries);

    return true;
}

bool tree_read(Tree *tree, const char *folder, char error[ERROR_LIMIT]) {
    bool repository;
    tree_free(tree);

    return add_contents(tree, folder, 0, (Known){0}, &repository, error);
}

bool tree_open(Tree *tree, size_t index, char error[ERROR_LIMIT]) {
    Tree inside = {0};
    size_t after = index + 1;
    TreeRow *row = &tree->rows[index];
    bool repository;

    if (!add_contents(&inside, row->path, row->depth + 1, (Known){0}, &repository, error)) {
        return false;
    }

    row->open = true;
    row->apart |= repository;

    for (size_t i = 0; i < inside.count; i++) {
        inside.rows[i].ignored = row->ignored;
    }

    put_in(tree, after, &inside);

    return true;
}

void tree_close(Tree *tree, size_t index) {
    Tree inside = take_out(tree, index + 1, end_of(tree, index));
    tree_free(&inside);
    tree->rows[index].open = false;
}

void tree_refresh(Tree *tree, const char *folder) {
    Tree now = {0};
    Known known = know(tree);
    bool repository;
    char ignored[ERROR_LIMIT];
    add_contents(&now, folder, 0, known, &repository, ignored);
    free(known.rows);
    tree_free(tree);
    now.version = tree->version;
    *tree = now;
}

void tree_learn(Tree *tree, const Tree *answer) {
    Known known = know(answer);

    for (size_t i = 0; i < tree->count; i++) {
        const TreeRow *row = known_row(known, tree->rows[i].path, tree->rows[i].path_hash);

        if (row) {
            tree->rows[i].ignored = row->ignored;
            tree->rows[i].state = row->state;
        }
    }

    free(known.rows);
}

void tree_take(Tree *tree, Tree *refreshed) {
    Known known = know(tree);

    for (size_t i = 0; i < refreshed->count; i++) {
        TreeRow *row = &refreshed->rows[i];
        const TreeRow *before = known_row(known, row->path, row->path_hash);
        row->ignored = before && before->ignored;
        row->state = before ? before->state : GIT_SAME;
        row->selected = before && before->selected;
    }

    free(known.rows);
    tree_free(tree);
    *tree = *refreshed;
    *refreshed = (Tree){0};
}

void tree_move(Tree *tree, const char *from, const char *to) {
    size_t length = strlen(from);

    for (size_t i = 0; i < tree->count; i++) {
        char *path = tree->rows[i].path;

        if (strncmp(path, from, length) == 0 && (path[length] == '/' || !path[length])) {
            size_t size = strlen(to) + strlen(path + length) + 1;
            tree->rows[i].path = allocate(size);
            snprintf(tree->rows[i].path, size, "%s%s", to, path + length);
            tree->rows[i].path_hash = hash_of(tree->rows[i].path);
            free(path);
        }
    }

    tree->version = next_version();
}

Tree tree_copy(const Tree *tree) {
    Tree copy = {allocate(tree->count * sizeof *copy.rows), tree->count, tree->count, tree->version};

    for (size_t i = 0; i < tree->count; i++) {
        copy.rows[i] = tree->rows[i];
        copy.rows[i].path = duplicate(tree->rows[i].path);
    }

    return copy;
}

void tree_free(Tree *tree) {
    for (size_t i = 0; i < tree->count; i++) {
        free(tree->rows[i].path);
    }

    free(tree->rows);
    *tree = (Tree){.version = next_version()};
}
