#include "reading.h"

#include "editor/text/allocate.h"
#include "paths.h"

#include <string.h>

bool has_stamp(FileStamp stamp) {
    return stamp.file != 0;
}

bool same_stamps(FileStamp a, FileStamp b) {
    return a.file == b.file && a.size == b.size && a.modified == b.modified;
}

static size_t place_of(const Server *server, const char *path) {
    size_t low = 0;
    size_t high = server->read_count;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (strcmp(server->read[middle].path, path) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

const ReadFile *find_read(const Server *server, const char *path) {
    size_t place = place_of(server, path);

    return place < server->read_count && strcmp(server->read[place].path, path) == 0 ? &server->read[place] : NULL;
}

void add_read(Server *server, ReadFile file) {
    forget_read(server, file.path);
    size_t place = place_of(server, file.path);
    size_t after = server->read_count++ - place;
    server->read = reallocate(server->read, server->read_count * sizeof *server->read);
    memmove(server->read + place + 1, server->read + place, after * sizeof *server->read);
    server->read[place] = file;
}

void forget_read(Server *server, const char *path) {
    size_t place = place_of(server, path);

    if (place < server->read_count && strcmp(server->read[place].path, path) == 0) {
        size_t after = --server->read_count - place;
        free(server->read[place].path);
        memmove(server->read + place, server->read + place + 1, after * sizeof *server->read);
    }

    for (size_t i = 0; i < server->ahead_count; i++) {
        if (strcmp(server->ahead[i].path, path) == 0) {
            free(server->ahead[i].path);
            server->ahead[i] = server->ahead[--server->ahead_count];
            break;
        }
    }
}

static void free_files(ReadFile **files, size_t *count) {
    for (size_t i = 0; i < *count; i++) {
        free((*files)[i].path);
    }

    free(*files);
    *files = NULL;
    *count = 0;
}

void forget_all_read(Server *server) {
    free_files(&server->read, &server->read_count);
    free_files(&server->ahead, &server->ahead_count);
}

void doubt_read(Server *server, const char *path, FileStamp tried) {
    add_read(server, (ReadFile){.path = duplicate(path), .stamp = tried, .outdated = true});
}

void remember_link(Server *server, const char *path) {
    char *real = language_for_clang(server->language) ? without_folder_links(path) : NULL;
    bool linked = real && strcmp(real, path) != 0;
    size_t i = 0;

    while (i < server->linked_count && strcmp(server->linked[i].path, path) != 0) {
        i++;
    }

    if (i < server->linked_count) {
        free(server->linked[i].path);
        free(server->linked[i].real);
        server->linked[i] = server->linked[--server->linked_count];
    }

    if (linked) {
        server->linked = reallocate(server->linked, (server->linked_count + 1) * sizeof *server->linked);
        server->linked[server->linked_count++] = (LinkedFile){duplicate(path), real};
    } else {
        free(real);
    }
}

void outdate_read(Server *server, const char *path) {
    size_t place = place_of(server, path);

    if (place < server->read_count && strcmp(server->read[place].path, path) == 0) {
        server->read[place].outdated = true;
    }
}

void read_again(Server *server) {
    for (size_t i = 0; i < server->read_count; i++) {
        server->read[i].outdated = true;
    }

    for (size_t i = 0; i < server->ahead_count; i++) {
        server->ahead[i].outdated = true;
    }
}
