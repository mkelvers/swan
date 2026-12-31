#include "search.h"

#include "ahead.h"
#include "editor/text/allocate.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"
#include "reading.h"
#include "references.h"

#include <string.h>

// clangd reads files for its index many times faster than files that are open, and with much less memory. What it reads
// at once is one message, in which every file has all options for the headers. In Linux that is 2 MB for 50 files.
enum { INDEX_LIMIT = 50 };
// 300 files of Linux took clangd over 3 GB.
enum { OPEN_LIMIT = 8 };
#define QUIET_SECONDS 20

struct LoadJob {
    Server *server; // NULL once it doesn't wait for the text any more.
    char *(*load)(const char *path, size_t *length, FileStamp *stamp);
    Document document;
    FileStamp stamp;
    bool missing;
    WrittenMessage message;
};

const Document *asked_about(const Server *server) {
    return server->search.about.path ? &server->search.about : &server->edited;
}

static void free_document(Document *document) {
    free(document->path);
    free(document->uri);
    buffer_free(document->text);
    *document = (Document){0};
}

static void close_file(Server *server, Document *file) {
    if (server->process && file->text) {
        send_about_document(server, file, "textDocument/didClose");
    }

    free_document(file);
}

static void close_unread(Server *server) {
    Search *search = &server->search;

    if (search->loading) {
        search->loading->server = NULL;
        search->loading = NULL;
    }

    for (size_t i = 0; i < search->open_count; i++) {
        doubt_read(server, search->open[i].document.path);
        close_file(server, &search->open[i].document);
    }

    search->open_count = 0;
}

void end_search(Server *server) {
    Search *search = &server->search;
    close_unread(server);

    if (search->about.path) {
        close_file(server, &search->about);
    }

    for (size_t i = search->next; i < search->file_count; i++) {
        free(search->files[i].path);
    }

    free(search->files);
    free(search->open);
    *search = (Search){0};
}

bool rest_search(Server *server) {
    Document *edited = &server->edited;

    if (!server->search.going) {
        return false;
    }

    if (edited->path) {
        clear_problems(edited);
        server->search.about = *edited;
        *edited = (Document){.version = edited->version};
    }

    return true;
}

static void add_file(Search *search, ReadFile file) {
    if (search->file_count == search->file_capacity) {
        search->file_capacity = 2 * search->file_capacity + 16;
        search->files = reallocate(search->files, search->file_capacity * sizeof *search->files);
    }

    search->files[search->file_count++] = file;
}

static void moved(Search *search) {
    search->news = true;
    search->moved = platform_time();
}

static void load_file(void *context) {
    LoadJob *job = context;
    size_t length;
    char *text = job->load(job->document.path, &length, &job->stamp);

    if (text) {
        job->document.text = buffer_new(text, length);
        job->message = write_opened(&job->document);
    } else {
        job->missing = platform_is_missing(job->document.path);
    }
}

static OpenFile *find_unloaded(Search *search, const char *path) {
    for (size_t i = 0; i < search->open_count; i++) {
        OpenFile *file = &search->open[i];

        if (!file->document.text && (!path || strcmp(file->document.path, path) == 0)) {
            return file;
        }
    }

    return NULL;
}

static void file_loaded(void *context);

static void load_next(Server *server) {
    Search *search = &server->search;
    const OpenFile *next = find_unloaded(search, NULL);

    if (next && !search->loading) {
        search->loading = allocate(sizeof *search->loading);
        const char *path = next->document.path;
        *search->loading = (LoadJob){.server = server, .load = search->by.load};
        search->loading->document = (Document){.language = language_for(path), .path = duplicate(path),
                                               .uri = uri_for(path), .version = 1};
        platform_background(load_file, file_loaded, search->loading);
    }
}

static bool is_unread(const Server *server, const ReadFile *file) {
    const ReadFile *read = find_read(server, file->path);

    return !read || read->outdated || !same_stamps(read->stamp, file->stamp);
}

// clangd doesn't index a file again for the same options, nor for others if its text is the same. It also believes what
// it saw while the file was open more than its index.
static bool has_to_open(const Server *server, const char *path) {
    return server->index_fails || find_read(server, path);
}

static void read_more(Server *server) {
    Search *search = &server->search;
    bool busy = reads_ahead(server);
    size_t room = busy ? 0 : INDEX_LIMIT;

    for (; search->next < search->file_count; search->next++) {
        ReadFile file = search->files[search->next];
        // What else the index is busy with can take long.
        bool open = has_to_open(server, file.path) || (busy && !search->indexing);

        if (!is_unread(server, &file)) {
            free(file.path);
            continue;
        }

        if (open ? search->open_count == OPEN_LIMIT : room == 0) {
            break;
        }

        if (open) {
            forget_read(server, file.path);
            search->open[search->open_count++] = (OpenFile){.document.path = file.path};
        } else {
            add_ahead(server, file);
            room--;
        }
    }

    if (!busy && room < INDEX_LIMIT) {
        search->indexing = true;
        send_ahead(server);
    }

    load_next(server);
}

static void go_on(Server *server) {
    Search *search = &server->search;
    read_more(server);
    bool idle = search->open_count == 0 && !search->indexing && search->next == search->file_count;

    if (search->news && !waits_for_references(server) && (idle || search->hurried)) {
        search->news = false;
        search->hurried = false;
        search->complete = idle && !search->more_files;
        ask_references(server, asked_about(server));
    }
}

static void file_loaded(void *context) {
    LoadJob *job = context;
    Server *server = job->server;

    if (server) {
        Search *search = &server->search;
        OpenFile *file = find_unloaded(search, job->document.path);
        search->loading = NULL;
        free_document(&file->document);

        if (job->document.text) {
            send_written_opened(server, &job->document, job->message);
            *file = (OpenFile){job->document, job->stamp};
            job->document = (Document){0};
            job->message = (WrittenMessage){0};
        } else {
            search->gave_up = search->gave_up || !job->missing;
            doubt_read(server, job->document.path);
            *file = search->open[--search->open_count];
            moved(search);
        }

        go_on(server);
    }

    free_document(&job->document);
    free(job->message.bytes);
    free(job);
}

void file_was_read(Server *server, const char *path) {
    Search *search = &server->search;

    for (size_t i = 0; path && i < search->open_count; i++) {
        OpenFile file = search->open[i];

        if (file.document.text && strcmp(file.document.path, path) == 0) {
            search->open[i] = search->open[--search->open_count];
            add_read(server, (ReadFile){.path = duplicate(path), .stamp = file.stamp});
            close_file(server, &file.document);
            moved(search);
            go_on(server);
            return;
        }
    }
}

void index_moved(Server *server, bool finished) {
    Search *search = &server->search;

    if (search->going) {
        moved(search);
        search->indexing = search->indexing && !finished;
        go_on(server);
    }
}

// The index can be off in the settings of clangd, or stuck on a file.
static void open_instead(Server *server) {
    Search *search = &server->search;
    server->index_fails = server->index == INDEX_SILENT;
    search->indexing = false;

    for (size_t i = 0; i < server->ahead_count; i++) {
        add_file(search, (ReadFile){.path = duplicate(server->ahead[i].path), .stamp = server->ahead[i].stamp});
    }

    stop_ahead(server);
}

bool server_hurry_search(Server *server) {
    if (!server || !server->search.going) {
        return false;
    }

    Search *search = &server->search;

    if (platform_time() - search->moved >= QUIET_SECONDS && (search->indexing || search->open_count > 0)) {
        if (search->indexing) {
            open_instead(server);
        }

        search->gave_up = search->gave_up || search->open_count > 0;
        close_unread(server);
        moved(search);
    }

    search->hurried = true;
    go_on(server);

    return true;
}

void read_changed(Server *server, const char *path, FileStamp stamp) {
    Search *search = &server->search;
    const ReadFile *read = find_read(server, path);

    if (search->going && has_stamp(stamp) && !read->outdated) {
        outdate_read(server, path);
        add_file(search, (ReadFile){.path = duplicate(path), .stamp = stamp});
        search->complete = false;
        moved(search);
    }
}

bool read_by_link(Server *server, LinkedFile *linked, FileStamp stamp) {
    Search *search = &server->search;
    // Without this, clangd doesn't have the file by that name, or is about to read it.
    bool known = find_read(server, linked->path);

    if (!search->going || !known || !has_stamp(stamp) || same_stamps(linked->stamp, stamp)) {
        return false;
    }

    linked->stamp = stamp;
    doubt_read(server, linked->path);
    add_file(search, (ReadFile){.path = duplicate(linked->path), .stamp = stamp});
    search->complete = false;
    moved(search);

    return true;
}

void answer_search(Server *server, ReferenceList list) {
    ReferenceSearch by = server->search.by;
    bool over = server->search.complete;
    SearchState state = !over ? SEARCH_GOES_ON : server->search.gave_up ? SEARCH_GAVE_UP : SEARCH_DONE;

    if (over) {
        end_search(server);
    } else {
        go_on(server);
    }

    by.answered(list, state);
}

bool server_search_references(Server *server, const char *path, size_t offset, ReferenceSearch search) {
    if (!begin_references(server, path, offset)) {
        return false;
    }

    server->search = (Search){.going = true, .by = search, .more_files = true, .moved = platform_time()};
    server->search.open = allocate(OPEN_LIMIT * sizeof *server->search.open);

    return true;
}

bool server_search_in(Server *server, const ServerFile *files, size_t count, bool more) {
    if (!server || !server->search.going) {
        return false;
    }

    Search *search = &server->search;
    search->more_files = more;

    for (size_t i = 0; i < count; i++) {
        if (strcmp(files[i].path, asked_about(server)->path) != 0) {
            add_file(search, (ReadFile){.path = duplicate(files[i].path), .stamp = files[i].stamp});
        }
    }

    moved(search);
    go_on(server);

    return true;
}

bool server_is_searching(const Server *server) {
    return server && server->search.going;
}
