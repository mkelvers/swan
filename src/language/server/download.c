#include "download.h"

#include "editor/text/allocate.h"
#include "fetch.h"
#include "platform/platform.h"
#include "releases.h"

#include <string.h>
#include <time.h>

enum { CHECK_SECONDS = 24 * 60 * 60 };

typedef struct {
    ServerSource source;
    char *error; // NULL if it worked.
    char *version; // NULL if there is no new one.
    DownloadAnswer done;
} Job;
typedef struct {
    char *current;
    char *previous;
} Versions;

// Returns NULL if there is no place for it.
static char *in_servers(const char *name, const char *between, const char *end) {
    char *data = platform_data_folder();

    if (!data) {
        return NULL;
    }

    size_t size = strlen(data) + strlen(name) + strlen(between) + strlen(end) + sizeof "/Servers/";
    char *path = allocate(size);
    snprintf(path, size, "%s/Servers/%s%s%s", data, name, between, end);
    free(data);

    return path;
}

static char *folder_for(const ServerSource *source, const char *version) {
    return in_servers(source->name, "-", version);
}

static bool write_text(const char *path, const char *text) {
    FileStamp stamp;
    char error[ERROR_LIMIT];
    size_t length = strlen(text);
    Buffer *buffer = buffer_new(duplicate(text), length);
    bool succeeded = platform_write(path, WRITE_DOCUMENT, "", 0, buffer, &stamp, error);
    buffer_free(buffer);

    return succeeded;
}

static char *read_text(const char *path) {
    char *bytes;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (!path || platform_stamp(path).file == 0 || !platform_read(path, &bytes, &length, &stamp, error)) {
        return NULL;
    }

    char *text = memcpy(allocate(length + 1), bytes, length);
    text[length] = 0;
    free(bytes);

    return text;
}

// The first line of its file is the version in use, and the second is the one before.
static Versions read_versions(const ServerSource *source) {
    char *path = in_servers(source->name, ".", "versions");
    char *text = read_text(path);
    Versions versions = {0};

    if (text) {
        char *second = strchr(text, '\n');

        if (second) {
            *second++ = 0;
            second[strcspn(second, "\n")] = 0;
        }

        versions.current = *text ? duplicate(text) : NULL;
        versions.previous = second && *second ? duplicate(second) : NULL;
    }

    free(path);
    free(text);

    return versions;
}

static void free_versions(Versions *versions) {
    free(versions->current);
    free(versions->previous);
}

// Returns NULL if it isn't there.
static char *program_of(const ServerSource *source, const char *version) {
    char *folder = version ? folder_for(source, version) : NULL;
    char *name = with_version(source->program, version);
    char *program = folder ? path_join(folder, name) : NULL;
    // What Node runs is no program by itself.
    bool found = program && (source->needs_node ? platform_stamp(program).file != 0 : platform_has_program(program));
    free(folder);
    free(name);

    if (!found) {
        free(program);
        return NULL;
    }

    return program;
}

char *downloaded_program(const ServerSource *source) {
    Versions versions = read_versions(source);
    char *program = program_of(source, versions.current);
    free_versions(&versions);

    return program;
}

bool is_downloaded(const ServerSource *source) {
    char *program = downloaded_program(source);
    free(program);

    return program;
}

ServerSource node_source(void) {
    return (ServerSource){.name = "node",
                          .kind = DOWNLOAD_NODE,
                          .place = "nodejs.org",
                          .program = strcmp(platform_name(), "mac-arm64") == 0
                                         ? "node-v{version}-darwin-arm64/bin/node"
                                         : "node-v{version}-darwin-x64/bin/node"};
}

void free_command(ServerCommand *command) {
    free(command->program);
    free(command->script);
    free(command->folder);
    *command = (ServerCommand){0};
}

static bool complete_command(const ServerSource *source, const char *version, ServerCommand *command) {
    char *program = program_of(source, version);

    if (!program) {
        return false;
    }

    *command = (ServerCommand){.program = program, .folder = folder_for(source, version)};

    if (!source->needs_node) {
        return true;
    }

    ServerSource node = node_source();
    command->script = program;
    command->program = downloaded_program(&node);

    if (!command->program) {
        free_command(command);
        return false;
    }

    return true;
}

bool server_is_own(const Language *language) {
    const char *own = language_server_program(language);

    return own && platform_has_program(own);
}

bool server_command(const Language *language, ServerCommand *command) {
    ServerSource source;
    *command = (ServerCommand){0};

    if (server_is_own(language)) {
        command->program = duplicate(language_server_program(language));
        return true;
    }

    if (!language_server_source(language, &source)) {
        return false;
    }

    Versions versions = read_versions(&source);
    bool found = complete_command(&source, versions.current, command);
    free_versions(&versions);

    return found;
}

bool server_command_of(const Language *language, const char *version, ServerCommand *command) {
    ServerSource source;
    *command = (ServerCommand){0};

    return language_server_source(language, &source) && complete_command(&source, version, command);
}

void accept_version(const ServerSource *source, const char *version) {
    Versions versions = read_versions(source);
    bool same = versions.current && strcmp(versions.current, version) == 0;
    char *path = in_servers(source->name, ".", "versions");

    if (!same && path) {
        const char *before = versions.current ? versions.current : "";
        size_t size = strlen(version) + strlen(before) + sizeof "\n\n";
        char *text = allocate(size);
        snprintf(text, size, "%s\n%s\n", version, before);

        if (write_text(path, text) && versions.previous && strcmp(versions.previous, version) != 0) {
            char *folder = folder_for(source, versions.previous);
            platform_delete_folder(folder);
            free(folder);
        }

        free(text);
    }

    free(path);
    free_versions(&versions);
}

void reject_version(const ServerSource *source, const char *version) {
    char *folder = folder_for(source, version);

    if (folder) {
        platform_delete_folder(folder);
        free(folder);
    }
}

bool servers_need_check(void) {
    char *path = in_servers("", "", "checked");
    char *text = read_text(path);
    long long last = text ? strtoll(text, NULL, 10) : 0;
    long long now = (long long)time(NULL);
    free(path);
    free(text);

    // A clock that was wrong must not end the updates.
    return last > now || now - last >= CHECK_SECONDS;
}

void servers_checked(void) {
    char *path = in_servers("", "", "checked");
    char text[32];
    snprintf(text, sizeof text, "%lld\n", (long long)time(NULL));

    if (path) {
        write_text(path, text);
        free(path);
    }
}

static bool has_checksum(const char *file, const char *checksum, const char *temporary) {
    char *list = path_join(temporary, "checksum");
    size_t size = strlen(checksum) + strlen(file) + sizeof "  \n";
    char *line = allocate(size);
    snprintf(line, size, "%s  %s\n", checksum, file);
    const char *const arguments[] = {"shasum", "-a", strlen(checksum) == 128 ? "512" : "256", "--status", "--check", list, NULL};
    bool matches = write_text(list, line) && platform_run(arguments);
    free(list);
    free(line);

    return matches;
}

static bool ends_with(const char *text, const char *end) {
    size_t length = strlen(text);
    size_t size = strlen(end);

    return length >= size && strcmp(text + length - size, end) == 0;
}

static bool unpack(const char *url, const char *program, const char *file, const char *folder) {
    static const char *const archives[] = {".zip", ".vsix", ".tar.gz", ".tgz", ".tar.xz"};

    for (size_t i = 0; i < sizeof archives / sizeof *archives; i++) {
        if (ends_with(url, archives[i])) {
            const char *const arguments[] = {"tar", "-xf", file, "-C", folder, NULL};
            return platform_run(arguments);
        }
    }

    // Anything else is the program itself.
    char *path = path_join(folder, program);
    const char *const expand[] = {"gunzip", file, NULL};
    char *expanded = duplicate(file);
    bool compressed = ends_with(url, ".gz");
    *strrchr(expanded, '.') = 0;
    const char *const install[] = {"install", "-m", "755", compressed ? expanded : file, path, NULL};
    bool succeeded = (!compressed || platform_run(expand)) && platform_run(install);
    free(path);
    free(expanded);

    return succeeded;
}

static bool runs(const char *node) {
    return platform_run((const char *const[]){node, "--eval", "", NULL});
}

static const char *put_in_place(const ServerSource *source, const Release *release, const char *unfinished) {
    char *folder = folder_for(source, release->version);
    platform_delete_folder(folder);
    const char *error = platform_move(unfinished, folder) ? NULL : "It couldn’t be moved into place.";
    free(folder);
    char *program = error ? NULL : program_of(source, release->version);

    if (!error && !program) {
        error = "The download doesn’t have the program where Swan expects it.";
    } else if (!error && source->kind == DOWNLOAD_NODE && !runs(program)) {
        error = "It doesn’t run on this computer.";
    }

    if (error) {
        reject_version(source, release->version);
    }

    free(program);

    return error;
}

// Go checks what it downloads by itself.
static const char *build_with_go(const Release *release, const char *folder) {
    if (!platform_has_program("go")) {
        return "It needs Go, which isn’t installed.";
    }

    size_t bin_size = strlen(folder) + sizeof "GOBIN=";
    char *bin = allocate(bin_size);
    snprintf(bin, bin_size, "GOBIN=%s", folder);
    size_t size = strlen(release->url) + strlen(release->version) + sizeof "@v";
    char *package = allocate(size);
    snprintf(package, size, "%s@v%s", release->url, release->version);
    bool succeeded = platform_run((const char *const[]){"env", bin, "go", "install", package, NULL});
    free(bin);
    free(package);

    return succeeded ? NULL : "Go couldn’t build it.";
}

// Returns an owned reason if it fails.
static char *get(const ServerSource *source, const Release *release, const char *temporary) {
    char *said = NULL;
    char *file = path_join(temporary, "download.gz");
    // It is beside the final folder, as nothing can move all at once to another disk.
    char *unfinished = folder_for(source, strrchr(temporary, '/') + 1);
    const char *error = !unfinished ? "Swan has no folder for it."
                        : !platform_make_folder(unfinished) ? "Swan couldn’t make a folder for it."
                        : source->kind == DOWNLOAD_GO       ? build_with_go(release, unfinished)
                        : (said = fetch(release->url, file)) ? said
                        : !has_checksum(file, release->checksum, temporary)
                            ? "Its checksum is wrong, so Swan didn’t use it."
                        : !unpack(release->url, source->program, file, unfinished) ? "It couldn’t be unpacked."
                                                                                   : NULL;
    error = error ? error : put_in_place(source, release, unfinished);

    if (unfinished) {
        platform_delete_folder(unfinished);
    }

    char *reason = error ? duplicate(error) : NULL;
    free(said);
    free(file);
    free(unfinished);

    return reason;
}

static void run(void *context) {
    Job *job = context;
    char *temporary = platform_temporary_folder();
    Release release;

    if (!temporary) {
        job->error = duplicate("Swan couldn’t make a temporary folder.");
        return;
    }

    job->error = find_release(&job->source, temporary, &release);

    if (!job->error) {
        Versions versions = read_versions(&job->source);
        char *program = program_of(&job->source, release.version);
        bool used = program && versions.current && strcmp(versions.current, release.version) == 0;
        // An earlier Swan may have been stopped before it could try this one.
        job->error = program ? NULL : get(&job->source, &release, temporary);
        job->version = used || job->error ? NULL : duplicate(release.version);
        free(program);
        free_versions(&versions);
        free_release(&release);
    }

    platform_delete_folder(temporary);
    free(temporary);
}

static void finished(void *context) {
    Job *job = context;
    job->done(&job->source, job->version, job->error);
    free(job->error);
    free(job->version);
    free(job);
}

void download_server(const ServerSource *source, DownloadAnswer done) {
    Job *job = allocate(sizeof *job);
    *job = (Job){.source = *source, .done = done};
    platform_background(run, finished, job);
}
