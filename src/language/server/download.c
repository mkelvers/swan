#include "download.h"

#include "editor/text/allocate.h"
#include "node.h"
#include "platform/platform.h"

#include <string.h>

typedef struct Job {
    ServerSource source;
    char error[ERROR_LIMIT]; // Empty if it worked.
    DownloadAnswer done;
    struct Job *next;
} Job;

// The first one is running.
static Job *waiting;

// The name of a version, or of what else is kept about a server.
static char *path_for(const ServerSource *source, const char *between, const char *end) {
    char *data = platform_data_folder();

    if (!data) {
        return NULL;
    }

    size_t size = strlen(data) + strlen(source->name) + strlen(between) + strlen(end) + sizeof "/Servers/";
    char *path = allocate(size);
    snprintf(path, size, "%s/Servers/%s%s%s", data, source->name, between, end);
    free(data);

    return path;
}

static char *folder_for(const ServerSource *source) {
    return path_for(source, "-", source->version);
}

static char *program_in(const ServerSource *source, const char *folder) {
    if (!source->package) {
        return path_join(folder, source->program);
    }

    char *commands = path_join(folder, "node_modules/.bin");
    char *program = path_join(commands, source->program);
    free(commands);

    return program;
}

// Returns NULL if it isn't complete.
static char *downloaded_program(const ServerSource *source) {
    char *folder = folder_for(source);
    char *program = folder ? program_in(source, folder) : NULL;
    free(folder);

    if (program && !platform_has_program(program)) {
        free(program);
        return NULL;
    }

    return program;
}

static bool is_downloaded(const ServerSource *source) {
    char *program = downloaded_program(source);
    free(program);

    return program;
}

void free_command(ServerCommand *command) {
    free(command->program);
    free(command->script);
    *command = (ServerCommand){0};
}

bool server_command(const Language *language, ServerCommand *command) {
    const char *own = language_server(language, 0);
    ServerSource source;
    *command = (ServerCommand){0};

    if (own && platform_has_program(own)) {
        command->program = duplicate(own);
        return true;
    }

    if (!language_server_source(language, &source)) {
        return false;
    }

    if (!source.package) {
        command->program = downloaded_program(&source);
        return command->program;
    }

    const ServerSource *node = node_source();
    command->program = node ? downloaded_program(node) : NULL;
    command->script = downloaded_program(&source);

    if (!command->program || !command->script) {
        free_command(command);
        return false;
    }

    return true;
}

bool server_needs_node(const ServerSource *source) {
    const ServerSource *node = node_source();

    return source->package && !(node && is_downloaded(node));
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

static bool fetch(const char *url, const char *file) {
    // A server that stops sending would otherwise keep the download open for ever.
    const char *const arguments[] = {"curl",          "--fail",        "--silent", "--location",   "--globoff",
                                     "--connect-timeout", "30",        "--speed-time", "60",       "--speed-limit",
                                     "1000",          "--output",      file,       "--url",        url, NULL};

    return platform_run(arguments);
}

static bool has_checksum(const char *file, const char *checksum, const char *temporary) {
    char *list = path_join(temporary, "checksum");
    size_t size = strlen(checksum) + strlen(file) + sizeof "  \n";
    char *line = allocate(size);
    snprintf(line, size, "%s  %s\n", checksum, file);
    const char *const arguments[] = {"shasum", "-a", "256", "--status", "--check", list, NULL};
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

static bool unpack(const ServerSource *source, const char *file, const char *folder) {
    static const char *const archives[] = {".zip", ".tar.gz", ".tgz", ".tar.xz"};

    for (size_t i = 0; i < sizeof archives / sizeof *archives; i++) {
        if (ends_with(source->url, archives[i])) {
            const char *const arguments[] = {"tar", "-xf", file, "-C", folder, NULL};
            return platform_run(arguments);
        }
    }

    // Anything else is the program itself.
    char *program = path_join(folder, source->program);
    const char *const expand[] = {"gunzip", file, NULL};
    char *expanded = duplicate(file);
    bool compressed = ends_with(source->url, ".gz");
    *strrchr(expanded, '.') = 0;
    const char *const install[] = {"install", "-m", "755", compressed ? expanded : file, program, NULL};
    bool succeeded = (!compressed || platform_run(expand)) && platform_run(install);
    free(program);
    free(expanded);

    return succeeded;
}

static bool install_package(const ServerSource *source, const char *node, const char *temporary, const char *folder) {
    char *programs = duplicate(node);
    *strrchr(programs, '/') = 0;
    char *npm = path_join(programs, "npm");
    char *cache = path_join(temporary, "cache");
    // Packages may bring programs that npm would run while it installs them.
    const char *const arguments[] = {node,         npm,          "install", "--ignore-scripts", "--no-audit",
                                     "--no-fund",  "--no-update-notifier",  "--no-global",      "--cache",
                                     cache,        "--prefix",   folder,    "--",               source->package,
                                     NULL};
    bool succeeded = platform_run(arguments);
    free(programs);
    free(npm);
    free(cache);

    return succeeded;
}

static const char *get(const ServerSource *source, const char *temporary, const char *folder) {
    if (!platform_make_folder(folder)) {
        return "Swan couldn’t make a folder for it.";
    }

    if (source->package) {
        const ServerSource *node = node_source();
        char *program = node ? downloaded_program(node) : NULL;
        bool succeeded = program && install_package(source, program, temporary, folder);
        free(program);

        return succeeded ? NULL : "npm couldn’t install it. Check your internet connection and the package.";
    }

    char *file = path_join(temporary, "download.gz");
    const char *error = !fetch(source->url, file) ? "The download failed. Check your internet connection and the link."
                        : !has_checksum(file, source->checksum, temporary)
                            ? "Its checksum isn’t the expected one, so Swan didn’t use it."
                        : !unpack(source, file, folder) ? "It couldn’t be unpacked."
                                                        : NULL;
    free(file);

    return error;
}

static const char *put_in_place(const ServerSource *source, const char *unfinished, const char *folder) {
    char *program = program_in(source, unfinished);
    bool complete = platform_has_program(program);
    free(program);

    if (!complete) {
        return source->package ? "The package doesn’t have the command that languages.toml runs."
                               : "The program isn’t where languages.toml says it is in the download.";
    }

    // Another Swan may have been faster, and may be running it already.
    if (is_downloaded(source)) {
        return NULL;
    }

    platform_delete_folder(folder);

    return platform_move(unfinished, folder) ? NULL : "It couldn’t be moved into place.";
}

static const char *download(const ServerSource *source) {
    if (is_downloaded(source)) {
        return NULL;
    }

    char *temporary = platform_temporary_folder();

    if (!temporary) {
        return "Swan couldn’t make a temporary folder.";
    }

    char *folder = folder_for(source);
    // It is beside the final folder, as nothing can move all at once to another disk.
    char *unfinished = path_for(source, "-", strrchr(temporary, '/') + 1);
    const char *error = "Swan has no folder for it.";

    if (folder && unfinished) {
        error = get(source, temporary, unfinished);
        error = error ? error : put_in_place(source, unfinished, folder);
        platform_delete_folder(unfinished);
    }

    platform_delete_folder(temporary);
    free(temporary);
    free(folder);
    free(unfinished);

    return error;
}

static char *declined_file(const ServerSource *source) {
    return path_for(source, ".", "declined");
}

static void run(void *context) {
    Job *job = context;
    const ServerSource *node = node_source();
    const char *error = NULL;

    if (job->source.package) {
        error = node ? download(node) : "There is none for this computer.";
    }

    if (error) {
        snprintf(job->error, sizeof job->error, "It needs Node, which Swan couldn’t get. %s", error);
        return;
    }

    error = download(&job->source);
    snprintf(job->error, sizeof job->error, "%s", error ? error : "");
}

static void finished(void *context) {
    Job *job = context;
    const char *error = *job->error ? job->error : NULL;
    char *declined = error ? NULL : declined_file(&job->source);

    if (declined) {
        platform_delete(declined);
        free(declined);
    }

    waiting = job->next;

    if (waiting) {
        platform_background(run, finished, waiting);
    }

    job->done(&job->source, error);
    free(job);
}

// One at a time, because several may need the same Node.
void download_server(const ServerSource *source, DownloadAnswer done) {
    Job *job = allocate(sizeof *job);
    *job = (Job){.source = *source, .done = done};
    Job **last = &waiting;

    while (*last) {
        last = &(*last)->next;
    }

    *last = job;

    if (waiting == job) {
        platform_background(run, finished, job);
    }
}

void decline_server(const ServerSource *source) {
    char *file = declined_file(source);
    char *folder = file ? duplicate(file) : NULL;

    if (folder) {
        *strrchr(folder, '/') = 0;
    }

    if (!file || !platform_make_folder(folder) || !write_text(file, "")) {
        fprintf(stderr, "swan: %s: Couldn't remember that you don't want it.\n", source->name);
    }

    free(file);
    free(folder);
}

bool server_declined(const ServerSource *source) {
    char *file = declined_file(source);
    bool declined = file && platform_stamp(file).file != 0;
    free(file);

    return declined;
}
