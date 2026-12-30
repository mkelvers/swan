#include "comparison.h"

#include "conversions.h"
#include "editor/text/allocate.h"
#include "git.h"
#include "index.h"

#include <inttypes.h>

// All the old texts together.
#define TOTAL_LIMIT ((size_t)64 * 1024 * 1024)
#define HASH_LIMIT 65

typedef struct {
    ComparedFile file;
    char old[HASH_LIMIT]; // What Git has it as, or empty.
    bool unsure; // It has another time than the index says, but may be the same.
    bool large;
} Entry;
typedef struct {
    Entry *entries;
    size_t count;
    size_t capacity;
} Entries;

static void add_entry(Entries *entries, Entry entry) {
    if (entries->count == entries->capacity) {
        entries->capacity = entries->capacity * 2 + 64;
        entries->entries = reallocate(entries->entries, entries->capacity * sizeof *entries->entries);
    }

    entries->entries[entries->count++] = entry;
}

static char *full_path(const char *folder, const char *path) {
    size_t length = strlen(folder);
    size_t size = length + strlen(path) + 2;
    char *full = allocate(size);
    snprintf(full, size, "%s%s%s", folder, length > 0 && folder[length - 1] == '/' ? "" : "/", path);

    return full;
}

static bool is_commit(const char *folder, const char *name) {
    size_t size = strlen(name) + sizeof "^{commit}";
    char *object = allocate(size);
    snprintf(object, size, "%s^{commit}", name);
    char *found = git_line(folder, (const char *const[]){"rev-parse", "--verify", "--quiet", object, NULL});
    free(object);
    free(found);

    return found;
}

// The branch that the others are made from, with its full name.
static char *find_main(const char *folder) {
    static const char *const usual[] = {"refs/remotes/origin/main", "refs/remotes/origin/master", "refs/heads/main",
                                        "refs/heads/master"};
    // What the server that it was cloned from calls it.
    char *own = git_line(folder, (const char *const[]){"symbolic-ref", "--quiet", "refs/remotes/origin/HEAD", NULL});

    if (own && is_commit(folder, own)) {
        return own;
    }

    free(own);

    for (size_t i = 0; i < sizeof usual / sizeof *usual; i++) {
        if (is_commit(folder, usual[i])) {
            return duplicate(usual[i]);
        }
    }

    return NULL;
}

static const char *short_name(const char *branch) {
    static const char *const starts[] = {"refs/remotes/", "refs/heads/"};

    for (size_t i = 0; i < sizeof starts / sizeof *starts; i++) {
        if (strncmp(branch, starts[i], strlen(starts[i])) == 0) {
            return branch + strlen(starts[i]);
        }
    }

    return branch;
}

static CompareResult find_start(const char *folder, Since since, char **commit, char **branch) {
    if (since == SINCE_COMMIT) {
        // Without any commit, everything is new.
        *commit = is_commit(folder, "HEAD")
                      ? duplicate("HEAD")
                      : git_line(folder, (const char *const[]){"hash-object", "-t", "tree", "--stdin", NULL});
        return *commit ? COMPARED : NO_REPOSITORY;
    }

    char *found = find_main(folder);
    *commit = found ? git_line(folder, (const char *const[]){"merge-base", "HEAD", found, NULL}) : NULL;
    *branch = *commit ? duplicate(short_name(found)) : NULL;
    free(found);

    return *commit ? COMPARED : NO_MAIN_BRANCH;
}

static bool is_file_mode(unsigned mode) {
    return mode == 0100644 || mode == 0100755 || mode == 0;
}

// Each has a line about it, and then its path. Returns whether there are conflicts.
static bool read_changed(Entries *entries, const char *folder, const char *output, size_t length) {
    bool conflicts = false;

    for (const char *line = output, *end = output + length; line < end;) {
        const char *path = line + strlen(line) + 1;
        unsigned old_mode;
        unsigned mode;
        char old[HASH_LIMIT];
        char new[HASH_LIMIT];
        char status;

        if (path >= end || sscanf(line, ":%o %o %64s %64s %c", &old_mode, &mode, old, new, &status) != 5) {
            break;
        }

        line = path + strlen(path) + 1;

        // A file with a conflict comes a second time without anything to compare it with.
        if (status == 'U') {
            conflicts = true;
            continue;
        }

        Entry entry = {.file = {.path = full_path(folder, path),
                                .old = {.there = old_mode != 0},
                                .gone = mode == 0,
                                .opaque = !is_file_mode(old_mode) || !is_file_mode(mode)},
                       .unsure = old_mode == mode && strspn(new, "0") == strlen(new)};
        snprintf(entry.old, sizeof entry.old, "%s", old_mode != 0 ? old : "");
        add_entry(entries, entry);
    }

    return conflicts;
}

// Git has up to three texts of a file with a conflict, and goes by the one of the current branch.
static void read_conflicts(Entries *entries, const char *folder, const char *output, size_t length) {
    enum { CURRENT = 2 };

    for (const char *line = output, *end = output + length; line < end; line += strlen(line) + 1) {
        const char *path = strchr(line, '\t');
        unsigned mode;
        char old[HASH_LIMIT];
        int stage;

        if (!path || sscanf(line, "%o %64s %d", &mode, old, &stage) != 3) {
            return;
        }

        bool current = stage == CURRENT;
        Entry entry = {.file = {.path = full_path(folder, path + 1),
                                .old = {.there = current},
                                .opaque = current && !is_file_mode(mode)}};
        snprintf(entry.old, sizeof entry.old, "%s", current ? old : "");
        add_entry(entries, entry);
    }
}

static void read_new(Entries *entries, const char *folder, const char *output, size_t length) {
    for (const char *path = output; path < output + length; path += strlen(path) + 1) {
        // A folder is a repository of its own.
        bool inner = *path && path[strlen(path) - 1] == '/';
        add_entry(entries, (Entry){.file = {.path = full_path(folder, path), .opaque = inner}});
    }
}

static int by_path(const void *a, const void *b) {
    return strcmp(((const Entry *)a)->file.path, ((const Entry *)b)->file.path);
}

// A file that Git was told to forget, but that is still there, has two.
static void join_same(Entries *entries) {
    size_t kept = 0;

    for (size_t i = 0; i < entries->count; i++) {
        Entry *entry = &entries->entries[i];
        Entry *last = kept > 0 ? &entries->entries[kept - 1] : NULL;

        if (!last || strcmp(last->file.path, entry->file.path) != 0) {
            entries->entries[kept++] = *entry;
            continue;
        }

        if (entry->file.old.there) {
            last->file.old = entry->file.old;
            memcpy(last->old, entry->old, sizeof last->old);
        }

        last->file.gone &= entry->file.gone;
        last->file.opaque |= entry->file.opaque;
        free(entry->file.path);
    }

    entries->count = kept;
}

static bool has_old_text(const Entry *entry) {
    return entry->file.old.there && !entry->file.opaque;
}

// Where the path of an entry has the part inside the folder.
static size_t inner_start(const char *folder) {
    size_t length = strlen(folder);

    return length + (length == 0 || folder[length - 1] != '/');
}

// What Git has of some files is not what was in them.
static void read_conversions(const GitPlace *place, Entries *entries) {
    size_t start = inner_start(place->folder);
    char *paths = NULL;
    size_t length = 0;
    size_t capacity = 0;

    for (size_t i = 0; i < entries->count; i++) {
        const char *path = entries->entries[i].file.path + start;
        size_t size = strlen(path) + 1;

        if (length + size > capacity) {
            capacity = (length + size) * 2;
            paths = reallocate(paths, capacity);
        }

        memcpy(paths + length, path, size);
        length += size;
    }

    Conversion *conversions = find_conversions(place, paths, length, entries->count);

    for (size_t i = 0; i < entries->count; i++) {
        Entry *entry = &entries->entries[i];
        entry->file.opaque |= entry->file.old.there && conversions[i].opaque;
        entry->file.endings = conversions[i].endings;
    }

    free(conversions);
    free(paths);
}

// Asks about all the old texts at once.
static bool ask_about(const char *folder, const Entries *entries, const char *how, char **output, size_t *length) {
    // A line break takes the place of the end of each, and the last one still has its own.
    char *question = allocate(entries->count * HASH_LIMIT + 1);
    size_t used = 0;

    for (size_t i = 0; i < entries->count; i++) {
        if (has_old_text(&entries->entries[i])) {
            used += (size_t)snprintf(question + used, HASH_LIMIT + 1, "%s\n", entries->entries[i].old);
        }
    }

    bool found = git_ask(folder, (const char *const[]){"cat-file", how, NULL}, question, used, output, length) == 0;
    free(question);

    return found;
}

// Reads the size at the end of a line, and goes to the next one. It is SIZE_MAX if Git doesn't have the text.
static size_t read_size(const char **next, const char *end) {
    const char *line = *next;
    const char *stop = memchr(line, '\n', (size_t)(end - line));
    *next = stop ? stop + 1 : end;
    // Not with sscanf, which would first measure all the texts that come after the line.
    const char *kind = stop ? memmem(line, (size_t)(stop - line), " blob ", strlen(" blob ")) : NULL;

    return kind ? (size_t)strtoumax(kind + strlen(" blob "), NULL, 10) : SIZE_MAX;
}

// A file of any size can have changed, so the sizes come first.
static void leave_out_large(const char *folder, Entries *entries) {
    char *output;
    size_t length;
    size_t total = 0;
    bool found = ask_about(folder, entries, "--batch-check", &output, &length);
    const char *next = output;

    for (size_t i = 0; i < entries->count; i++) {
        Entry *entry = &entries->entries[i];

        if (has_old_text(entry)) {
            size_t size = found ? read_size(&next, output + length) : SIZE_MAX;
            entry->file.opaque = size > COMPARED_LIMIT || size > TOTAL_LIMIT - total;
            entry->large = entry->file.opaque && size != SIZE_MAX;
            total += entry->file.opaque ? 0 : size;
        }
    }

    free(output);
}

static void read_old_texts(const char *folder, Entries *entries) {
    leave_out_large(folder, entries);
    char *output;
    size_t length;
    bool found = ask_about(folder, entries, "--batch", &output, &length);
    const char *next = output;
    const char *end = output + length;

    for (size_t i = 0; i < entries->count; i++) {
        Entry *entry = &entries->entries[i];

        if (!has_old_text(entry)) {
            continue;
        }

        size_t size = found ? read_size(&next, end) : SIZE_MAX;

        if (size > (size_t)(end - next)) {
            entry->file.opaque = true;
            continue;
        }

        size_t mark = size >= 3 && memcmp(next, "\xEF\xBB\xBF", 3) == 0 ? 3 : 0;
        entry->file.old.text = memcpy(allocate(size - mark), next + mark, size - mark);
        entry->file.old.length = size - mark;
        // Git ends it with a line break of its own.
        next += size < (size_t)(end - next) ? size + 1 : size;
    }

    free(output);
}

static bool is_unreadable(const char *path) {
    char *bytes;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (platform_stamp(path).file == 0) {
        return false;
    }

    if (!platform_read(path, &bytes, &length, &stamp, error)) {
        return true;
    }

    free(bytes);

    return false;
}

static int by_name(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

// Marks what Git prints the paths of as different.
static bool mark_different(const GitPlace *place, const char *copy, const char *const *question, Entries *entries) {
    char *output;
    size_t length;

    if (git_ask_unfiltered(place, copy, question, &output, &length) != 0) {
        free(output);
        return false;
    }

    size_t count = 0;

    for (size_t i = 0; i < length; i++) {
        count += !output[i];
    }

    const char **names = allocate((count + 1) * sizeof *names);
    size_t start = inner_start(place->folder);
    count = 0;

    for (const char *name = output; name < output + length; name += strlen(name) + 1) {
        names[count++] = name;
    }

    qsort(names, count, sizeof *names, by_name);

    for (size_t i = 0; i < entries->count; i++) {
        Entry *entry = &entries->entries[i];
        const char *name = entry->file.path + start;
        entry->unsure = entry->unsure && !bsearch(&name, names, count, sizeof *names, by_name);
    }

    free(names);
    free(output);

    return true;
}

// A file is the same if the index has it as the commit does, and the disk as the index does. Git knows both without the
// old text.
static bool leave_out_same(const GitPlace *place, const char *copy, const char *commit, Entries *entries) {
    const char *const staged[] = {"-c", "diff.autoRefreshIndex=false", "diff", "--cached", "--name-only", "-z",
                                  "--no-renames", "--no-ext-diff", "--relative", commit, "--", ".", NULL};
    const char *const modified[] = {"ls-files", "-z", "--modified", "--", ".", NULL};

    if (!mark_different(place, copy, staged, entries) || !mark_different(place, copy, modified, entries)) {
        return false;
    }

    size_t kept = 0;

    for (size_t i = 0; i < entries->count; i++) {
        if (entries->entries[i].unsure) {
            free(entries->entries[i].file.path);
        } else {
            entries->entries[kept++] = entries->entries[i];
        }
    }

    entries->count = kept;

    return true;
}

static bool find_changed(const GitPlace *place, const char *copy, const char *commit, Entries *entries) {
    const char *question[] = {"-c", "diff.autoRefreshIndex=true", "diff", "--raw", "-z", "--no-abbrev", "--no-renames",
                              "--no-ext-diff", "--relative", "--ignore-submodules=dirty", commit, "--", ".", NULL};
    char *output;
    size_t length;
    bool complete = git_ask_unfiltered(place, copy, question, &output, &length) == 0;
    bool found = complete;

    // To leave out a file that only has a new time, Git reads its old text, and gives up when it doesn't have it. With
    // the setting off it lists them all.
    if (!complete) {
        free(output);
        question[1] = "diff.autoRefreshIndex=false";
        found = git_ask_unfiltered(place, copy, question, &output, &length) == 0;
    }

    if (found) {
        read_changed(entries, place->folder, output, length);
    }

    free(output);

    return found && (complete || leave_out_same(place, copy, commit, entries));
}

static Entry *find_entry(const Entries *entries, const char *path) {
    Entry key = {.file = {.path = (char *)path}};

    return entries->count > 0 ? bsearch(&key, entries->entries, entries->count, sizeof key, by_path) : NULL;
}

static bool is_guessed(const Entry *entry) {
    return entry && has_old_text(entry) && entry->file.endings == ENDINGS_GUESSED;
}

static void settle_by(ComparedFile *file, const OldText *text) {
    if (text->text) {
        file->endings = settle_endings(file->endings, text->text, text->length);
    }
}

static void read_endings(const char *line, Endings *endings) {
    static const char *const kept[] = {"i/crlf ", "i/mixed "};
    static const char *const guessed[] = {"i/lf ", "i/none ", "i/-text "};

    for (size_t i = 0; i < sizeof kept / sizeof *kept; i++) {
        *endings = strncmp(line, kept[i], strlen(kept[i])) == 0 ? ENDINGS_KEPT : *endings;
    }

    for (size_t i = 0; i < sizeof guessed / sizeof *guessed; i++) {
        *endings = strncmp(line, guessed[i], strlen(guessed[i])) == 0 ? ENDINGS_GUESSED : *endings;
    }
}

// Git also says “none” for a text that it doesn't have, so only ask about those that it has.
static void settle_by_index(const GitPlace *place, const Entries *entries, ComparedFile *const *files, size_t count) {
    // The system limits how long all of them together can be.
    enum { AT_ONCE = 256, FIXED = 7 };
    // Git would compose the letters in the paths, but the index can have them in another way.
    const char *question[FIXED + AT_ONCE + 1] = {"-c", "core.precomposeunicode=false", "--literal-pathspecs",
                                                 "ls-files", "--eol", "-z", "--"};
    size_t start = inner_start(place->folder);

    for (size_t first = 0; first < count; first += AT_ONCE) {
        size_t asked = count - first < AT_ONCE ? count - first : AT_ONCE;
        char *output;
        size_t length;

        for (size_t i = 0; i < asked; i++) {
            question[FIXED + i] = files[first + i]->path + start;
        }

        question[FIXED + asked] = NULL;
        bool answered = git_ask_index(place, NULL, question, "", 0, &output, &length) == 0;

        for (const char *line = output; answered && line < output + length; line += strlen(line) + 1) {
            const char *name = strchr(line, '\t');
            char *path = name ? full_path(place->folder, name + 1) : NULL;
            Entry *entry = path ? find_entry(entries, path) : NULL;
            free(path);

            if (entry) {
                read_endings(line, &entry->file.endings);
            }
        }

        free(output);
    }
}

// What Git already has of a file is what is in the index, which can differ from the old text.
static void settle_guesses(const GitPlace *place, const char *commit, Entries *entries) {
    // Turned around, the old side is what was added.
    const char *const question[] = {"diff", "--cached", "-R", "--raw", "-z", "--no-abbrev", "--no-renames",
                                    "--no-ext-diff", "--relative", commit, "--", ".", NULL};
    Entries added = {0};
    bool guesses = false;
    bool differ = false;

    for (size_t i = 0; i < entries->count; i++) {
        guesses |= is_guessed(&entries->entries[i]);
    }

    if (!guesses) {
        return;
    }

    char *output;
    size_t length;

    bool conflicts = git_ask_index(place, NULL, question, "", 0, &output, &length) == 0 &&
                     read_changed(&added, place->folder, output, length);
    free(output);

    if (conflicts) {
        const char *const unmerged[] = {"ls-files", "--unmerged", "-z", "--", ".", NULL};

        if (git_ask_index(place, NULL, unmerged, "", 0, &output, &length) == 0) {
            read_conflicts(&added, place->folder, output, length);
        }

        free(output);
    }

    if (added.count > 0) {
        qsort(added.entries, added.count, sizeof *added.entries, by_path);
        join_same(&added);

        for (size_t i = 0; i < added.count; i++) {
            Entry *entry = &added.entries[i];
            // A link has no line endings.
            entry->file.old.there &= !entry->file.opaque;
            entry->file.opaque |= !is_guessed(find_entry(entries, entry->file.path));
            differ |= has_old_text(entry);
        }
    }

    if (differ) {
        read_old_texts(place->folder, &added);
    }

    ComparedFile **large = allocate(entries->count * sizeof *large);
    size_t large_count = 0;

    for (size_t i = 0; i < entries->count; i++) {
        ComparedFile *file = &entries->entries[i].file;
        const Entry *other = find_entry(&added, file->path);
        bool unread = other && other->file.old.there && !other->file.old.text;

        if (other && other->large) {
            large[large_count++] = file;
        }

        // Most likely an unread one ends like the old text.
        settle_by(file, other && !unread ? &other->file.old : &file->old);
    }

    settle_by_index(place, entries, large, large_count);
    free(large);

    for (size_t i = 0; i < added.count; i++) {
        free(added.entries[i].file.path);
        free(added.entries[i].file.old.text);
    }

    free(added.entries);
}

CompareResult compare_files(const char *folder, Since since, Comparison *comparison) {
    *comparison = (Comparison){0};
    char *commit = NULL;

    if (!platform_has_program("git")) {
        return NO_REPOSITORY;
    }

    GitPlace place;
    bool opened = git_open(folder, &place);
    CompareResult result = opened ? find_start(folder, since, &commit, &comparison->branch) : NO_REPOSITORY;
    char *copy = result == COMPARED ? index_copy(place.index) : NULL;

    if (result == COMPARED && !copy) {
        // Git can't read it either.
        result = is_unreadable(place.index) ? NO_REPOSITORY : NO_COPY;
    }

    if (!copy) {
        git_close(&place);
        free(commit);
        return result;
    }

    const char *const fresh[] = {"ls-files", "-z", "--others", "--exclude-standard", "--", ".", NULL};
    Entries entries = {0};
    bool compared = find_changed(&place, copy, commit, &entries);
    index_copy_delete(copy);

    if (compared) {
        char *output;
        size_t length;
        compared = git_ask_index(&place, NULL, fresh, "", 0, &output, &length) == 0;

        if (compared) {
            read_new(&entries, folder, output, length);
        }

        free(output);
    }

    if (entries.count > 0) {
        qsort(entries.entries, entries.count, sizeof *entries.entries, by_path);
        join_same(&entries);
        read_conversions(&place, &entries);
        read_old_texts(folder, &entries);
        settle_guesses(&place, commit, &entries);
    }

    git_close(&place);
    comparison->files = allocate(entries.count * sizeof *comparison->files);
    comparison->count = entries.count;

    for (size_t i = 0; i < entries.count; i++) {
        comparison->files[i] = entries.entries[i].file;
    }

    free(entries.entries);
    free(commit);

    return compared ? COMPARED : NO_REPOSITORY;
}

void comparison_free(Comparison *comparison) {
    for (size_t i = 0; i < comparison->count; i++) {
        free(comparison->files[i].path);
        free(comparison->files[i].old.text);
    }

    free(comparison->files);
    free(comparison->branch);
    *comparison = (Comparison){0};
}
