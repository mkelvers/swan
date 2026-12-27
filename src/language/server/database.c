#include "database.h"

#include "editor/text/allocate.h"
#include "language/syntax/languages.h"

#include <string.h>
#include <yyjson.h>

enum { SETTINGS_LIMIT = 1024 * 1024 };

typedef enum {
    WRITTEN_UNKNOWN,
    WRITTEN_C,
    WRITTEN_CPP,
    WRITTEN_OBJC,
    WRITTEN_OBJCPP,
} Written;

typedef struct {
    const char *text;
    size_t length;
} Part;

static bool is_there(const char *folder, const char *name) {
    char *path = path_join(folder, name);
    bool found = platform_stamp(path).file != 0;
    free(path);

    return found;
}

static char *database_in(const char *folder, bool *stop) {
    static const char *const names[] = {"compile_commands.json", "build/compile_commands.json"};

    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (is_there(folder, names[i])) {
            return path_join(folder, names[i]);
        }
    }

    *stop = is_there(folder, "compile_flags.txt");

    return NULL;
}

// What the .clangd in the folder says about where the commands are, or NULL if nothing. It is empty if that depends on
// more than Swan reads.
static char *database_setting(const char *folder) {
    static const char key[] = "CompilationDatabase";
    char *path = path_join(folder, ".clangd");
    FileStamp stamp = platform_stamp(path);
    char *bytes;
    size_t length;
    char error[ERROR_LIMIT];
    bool read = stamp.file != 0 && stamp.size <= SETTINGS_LIMIT && platform_read(path, &bytes, &length, &stamp, error);
    free(path);

    if (!read) {
        return NULL;
    }

    char *text = memcpy(allocate(length + 1), bytes, length);
    text[length] = 0;
    free(bytes);
    char *found = strstr(text, key);

    if (!found) {
        free(text);
        return NULL;
    }

    char *line = found;

    while (line > text && (line[-1] == ' ' || line[-1] == '\t')) {
        line--;
    }

    char *value = found + strlen(key);
    bool clear = (line == text || line[-1] == '\n') && *value == ':' && !strstr(value, key) && !strstr(text, "If:");
    value += strspn(value, ": \t");
    value[strcspn(value, "\r\n")] = 0;
    char *comment = strstr(value, " #");
    size_t size = comment ? (size_t)(comment - value) : strlen(value);

    while (size > 0 && value[size - 1] == ' ') {
        size--;
    }

    if (size > 1 && (*value == '"' || *value == '\'') && value[size - 1] == *value) {
        value++;
        size -= 2;
    }

    value[size] = 0;
    char *setting = duplicate(clear ? value : "");
    free(text);

    return setting;
}

// Shortens the path to the folder above. Returns false at the top.
static bool go_up(char *path) {
    char *slash = strrchr(path, '/');

    if (!slash || !path[1]) {
        return false;
    }

    slash[slash == path] = 0;

    return true;
}

char *find_database(const char *path) {
    char *folder = duplicate(path);
    char *setting = NULL;
    char *found = NULL;
    bool stop = false;

    while (!setting && go_up(folder)) {
        setting = database_setting(folder);
    }

    if (setting && strcmp(setting, "Ancestors") != 0) {
        if (*setting && strcmp(setting, "None") != 0) {
            char *place = *setting == '/' ? duplicate(setting) : path_join(folder, setting);
            found = database_in(place, &stop);
            free(place);
        }
    } else {
        free(folder);
        folder = duplicate(path);

        while (!found && !stop && go_up(folder)) {
            found = database_in(folder, &stop);
        }
    }

    free(setting);
    free(folder);

    return found;
}

static void add_word(CompileCommand *command, char *word) {
    command->words = reallocate(command->words, (command->count + 1) * sizeof *command->words);
    command->words[command->count++] = word;
}

void free_compile_command(CompileCommand *command) {
    for (size_t i = 0; i < command->count; i++) {
        free(command->words[i]);
    }

    free(command->words);
    free(command->folder);
    *command = (CompileCommand){0};
}

static void split_words(CompileCommand *command, const char *text) {
    char *word = allocate(strlen(text) + 1);

    while (*(text += strspn(text, " \t\r\n"))) {
        size_t length = 0;
        char quote = 0;

        for (; *text && (quote || !strchr(" \t\r\n", *text)); text++) {
            if (*text == quote) {
                quote = 0;
            } else if (!quote && (*text == '"' || *text == '\'')) {
                quote = *text;
            } else {
                text += *text == '\\' && quote != '\'' && text[1];
                word[length++] = *text;
            }
        }

        word[length] = 0;
        add_word(command, duplicate(word));
    }

    free(word);
}

// Such as ccache, which clangd only takes off the commands that it reads itself.
static bool is_wrapped(const CompileCommand *command) {
    static const char *const wrappers[] = {"ccache", "distcc", "sccache"};
    const char *slash = command->count > 1 ? strrchr(command->words[0], '/') : NULL;

    for (size_t i = 0; command->count > 1 && i < sizeof wrappers / sizeof *wrappers; i++) {
        if (strcmp(slash ? slash + 1 : command->words[0], wrappers[i]) == 0) {
            const char *next = strrchr(command->words[1], '/');
            next = next ? next : command->words[1];

            return *command->words[1] != '-' && !strchr(next, '.');
        }
    }

    return false;
}

static CompileCommand read_command(yyjson_val *entry) {
    CompileCommand command = {.folder = duplicate(yyjson_get_str(yyjson_obj_get(entry, "directory")))};
    yyjson_val *words = yyjson_obj_get(entry, "arguments");
    const char *text = yyjson_get_str(yyjson_obj_get(entry, "command"));

    if (yyjson_is_arr(words)) {
        yyjson_arr_iter items = yyjson_arr_iter_with(words);

        for (yyjson_val *word; (word = yyjson_arr_iter_next(&items));) {
            add_word(&command, duplicate(yyjson_is_str(word) ? yyjson_get_str(word) : ""));
        }
    } else if (text) {
        split_words(&command, text);
    }

    if (is_wrapped(&command)) {
        free(command.words[0]);
        memmove(command.words, command.words + 1, --command.count * sizeof *command.words);
    }

    return command;
}

static Written written_in(const char *name, bool ending) {
    static const struct {
        const char *name;
        const char *endings;
        Written written;
    } all[] = {
        {"c", " c ", WRITTEN_C},
        {"c++", " cc cp cpp cxx c++ C CC CPP ", WRITTEN_CPP},
        {"objective-c", " m ", WRITTEN_OBJC},
        {"objective-c++", " mm M ", WRITTEN_OBJCPP},
    };
    size_t length = strlen(name);
    size_t header = strlen("-header");
    length -= !ending && length > header && strcmp(name + length - header, "-header") == 0 ? header : 0;

    for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
        const char *place = ending && length > 0 ? strstr(all[i].endings, name) : NULL;

        if (ending ? place && place[-1] == ' ' && place[length] == ' '
                   : strlen(all[i].name) == length && memcmp(all[i].name, name, length) == 0) {
            return all[i].written;
        }
    }

    return WRITTEN_UNKNOWN;
}

static Written language_of(yyjson_val *entry, const char *path) {
    const char *text = yyjson_get_str(yyjson_obj_get(entry, "command"));
    const char *dot = strrchr(path, '.');
    Written written = dot ? written_in(dot + 1, true) : WRITTEN_UNKNOWN;

    if (!yyjson_obj_get(entry, "arguments") && text && !strstr(text, "-x")) {
        return written;
    }

    CompileCommand command = read_command(entry);

    for (size_t i = 0; i < command.count; i++) {
        if (strncmp(command.words[i], "-x", 2) == 0) {
            const char *name = command.words[i][2] ? command.words[i] + 2 : i + 1 < command.count ? command.words[i + 1] : "";
            Written given = written_in(name, false);
            written = given ? given : written;
        }
    }

    free_compile_command(&command);

    return written;
}

// Without . and .. in it, as clangd compares them.
static char *full_path(const char *folder, const char *file) {
    char *path = *file == '/' ? duplicate(file) : path_join(folder, file);
    size_t length = 0;

    for (const char *from = path; *from;) {
        size_t slashes = strspn(from, "/");
        size_t size = strcspn(from + slashes, "/");
        const char *name = from + slashes;
        from = name + size;

        if (size == 2 && memcmp(name, "..", 2) == 0) {
            while (length > 0 && path[--length] != '/') {
            }
        } else if (size > 0 && !(size == 1 && *name == '.')) {
            path[length++] = '/';
            memmove(path + length, name, size);
            length += size;
        }
    }

    path[length] = 0;

    return path;
}

static char *lower(const char *text) {
    char *copy = duplicate(text);

    for (char *byte = copy; *byte; byte++) {
        *byte = (char)(*byte >= 'A' && *byte <= 'Z' ? *byte + 'a' - 'A' : *byte);
    }

    return copy;
}

// The last name in what comes before the end.
static Part part_before(const char *path, const char *end) {
    const char *start = end;

    while (start > path && start[-1] != '/') {
        start--;
    }

    return (Part){start, (size_t)(end - start)};
}

static Part above(const char *path, Part part) {
    return part_before(path, part.text > path ? part.text - 1 : path);
}

static Part without_ending(Part name) {
    size_t length = name.length;

    while (length > 0 && name.text[length - 1] != '.') {
        length--;
    }

    return (Part){name.text, length > 1 ? length - 1 : name.length};
}

static bool begins(Part text, Part start) {
    return text.length >= start.length && memcmp(text.text, start.text, start.length) == 0;
}

// Counts the same things as clangd, so that a header it was right about keeps its command.
static int similarity(const char *header, const char *path) {
    enum { HEADER_FOLDERS = 2, FOLDERS = 4 };
    Part name = part_before(path, path + strlen(path));
    Part header_name = part_before(header, header + strlen(header));
    Part stem = without_ending(name);
    Part header_stem = without_ending(header_name);
    int points = begins(stem, header_stem) ? 1 + (stem.length == header_stem.length) : 0;
    Part wanted = header_name;

    for (int i = 0; i < HEADER_FOLDERS && wanted.text > header; i++) {
        wanted = above(header, wanted);
        Part folder = name;

        for (int j = 0; j < FOLDERS && wanted.length > 1; j++) {
            folder = above(path, folder);
            points += folder.length == wanted.length && begins(folder, wanted);
        }
    }

    Part rest = {header, (size_t)(wanted.text - header)};

    return points + (rest.length > 1 && begins((Part){path, strlen(path)}, rest));
}

static size_t shared_start(const char *a, const char *b) {
    size_t length = 0;

    while (a[length] && a[length] == b[length]) {
        length++;
    }

    return length;
}

typedef struct {
    yyjson_val *entry;
    char *path;
    int points;
    size_t shared;
} Choice;

static bool is_better(const char *header, const Choice *next, const Choice *best) {
    if (!best->entry || next->points != best->points) {
        return !best->entry || next->points > best->points;
    }

    if (next->shared != best->shared) {
        return next->shared > best->shared;
    }

    bool before = strcmp(next->path, best->path) < 0;

    if (next->points > 0) {
        return before;
    }

    // If nothing is alike, clangd takes the neighbour in the sorted paths, and rather the one before.
    bool next_below = strcmp(next->path, header) < 0;
    bool best_below = strcmp(best->path, header) < 0;

    return next_below != best_below ? next_below : before != next_below && strcmp(next->path, best->path) != 0;
}

static void consider(Choice *best, const char *header, yyjson_val *entry, const char *path) {
    char *lowered = lower(path);
    Choice next = {entry, lowered, similarity(header, lowered), shared_start(header, lowered)};
    bool better = is_better(header, &next, best);
    free(better ? best->path : lowered);
    *best = better ? next : *best;
}

static bool is_same_file(const char *a, const char *b) {
    if (strcmp(a, b) == 0) {
        return true;
    }

    // There can be links on the way to it.
    int64_t file = strcmp(strrchr(a, '/'), strrchr(b, '/')) == 0 ? platform_stamp(a).file : 0;

    return file != 0 && file == platform_stamp(b).file;
}

HeaderCommand find_header_command(const char *database, const char *header, bool objc) {
    HeaderCommand found = {0};
    FileStamp stamp;
    char *bytes;
    size_t length;
    char error[ERROR_LIMIT];

    if (!platform_read(database, &bytes, &length, &stamp, error)) {
        return found;
    }

    yyjson_doc *document = yyjson_read(bytes, length, 0);
    free(bytes);
    char *lowered = lower(header);
    yyjson_val *own = NULL;
    Choice fitting = {0};
    Choice any = {0};
    bool has_c = false;
    bool has_objc = false;
    yyjson_arr_iter entries = yyjson_arr_iter_with(yyjson_doc_get_root(document));

    for (yyjson_val *entry; !own && (entry = yyjson_arr_iter_next(&entries));) {
        const char *folder = yyjson_get_str(yyjson_obj_get(entry, "directory"));
        const char *file = yyjson_get_str(yyjson_obj_get(entry, "file"));

        if (!folder || *folder != '/' || !file || !*file) {
            continue;
        }

        char *path = full_path(folder, file);

        if (!*path) {
            free(path);
            continue;
        }

        Written written = language_of(entry, path);
        bool c = written == WRITTEN_C || written == WRITTEN_CPP;
        has_c |= c;
        has_objc |= written == WRITTEN_OBJC || written == WRITTEN_OBJCPP;

        if (is_same_file(path, header)) {
            own = entry;
        } else if (written) {
            consider(&any, lowered, entry, path);

            // A header without Objective-C can still be C++, and then only Objective-C++ may fit.
            if (objc ? !c : written != WRITTEN_OBJC) {
                consider(&fitting, lowered, entry, path);
            }
        }

        free(path);
    }

    found.own = own;
    found.mixed = has_c && has_objc;
    yyjson_val *chosen = own ? own : found.mixed ? fitting.entry : any.entry;

    if (chosen) {
        found.command = read_command(chosen);
    }

    free(fitting.path);
    free(any.path);
    free(lowered);
    yyjson_doc_free(document);

    return found;
}
