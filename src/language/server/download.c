#include "download.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <string.h>

typedef struct {
    ServerSource source;
    const char *error;
    DownloadAnswer done;
} Job;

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

char *server_program(const Language *language) {
    const char *own = language_server(language, 0);

    if (!own || platform_has_program(own)) {
        return own ? duplicate(own) : NULL;
    }

    ServerSource source;
    char *folder = language_server_source(language, &source) ? folder_for(&source) : NULL;
    char *program = folder ? path_join(folder, source.program) : NULL;
    free(folder);

    if (program && !platform_has_program(program)) {
        free(program);
        return NULL;
    }

    return program;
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

static const char *put_in_place(const ServerSource *source, const char *file, const char *unfinished,
                                const char *folder) {
    if (!platform_make_folder(unfinished)) {
        return "Swan couldn’t make a folder for it.";
    }

    if (!unpack(source, file, unfinished)) {
        return "It couldn’t be unpacked.";
    }

    char *program = path_join(unfinished, source->program);
    bool complete = platform_has_program(program);
    free(program);

    if (!complete) {
        return "The program isn’t where languages.toml says it is in the download.";
    }

    // What is there has no program, or nobody would have asked for this.
    platform_delete_folder(folder);

    return platform_move(unfinished, folder) ? NULL : "It couldn’t be moved into place.";
}

static const char *download(const ServerSource *source, const char *temporary) {
    char *file = path_join(temporary, "download.gz");
    char *folder = folder_for(source);
    // It is beside the final folder, as nothing can move all at once to another disk.
    char *unfinished = path_for(source, "-", strrchr(temporary, '/') + 1);
    const char *error = "Swan has no folder for it.";

    if (folder && unfinished) {
        error = !fetch(source->url, file) ? "The download failed. Check your internet connection and the link."
                : !has_checksum(file, source->checksum, temporary)
                    ? "Its checksum isn’t the one in languages.toml, so Swan didn’t use it."
                    : put_in_place(source, file, unfinished, folder);
        platform_delete_folder(unfinished);
    }

    free(file);
    free(folder);
    free(unfinished);

    return error;
}

static char *declined_file(const ServerSource *source) {
    return path_for(source, ".", "declined");
}

static void run(void *context) {
    Job *job = context;
    char *temporary = platform_temporary_folder();

    if (temporary) {
        job->error = download(&job->source, temporary);
        platform_delete_folder(temporary);
        free(temporary);
    }
}

static void finished(void *context) {
    Job *job = context;
    char *declined = job->error ? NULL : declined_file(&job->source);

    if (declined) {
        platform_delete(declined);
        free(declined);
    }

    job->done(&job->source, job->error);
    free(job);
}

void download_server(const ServerSource *source, DownloadAnswer done) {
    Job *job = allocate(sizeof *job);
    *job = (Job){*source, "Swan couldn’t make a temporary folder.", done};
    platform_background(run, finished, job);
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
