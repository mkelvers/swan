#include "definitions.h"

#include "blinking.h"
#include "documents/opening.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "information.h"
#include "linking.h"
#include "project.h"
#include "references.h"
#include "searching.h"
#include "sides.h"
#include "uses.h"
#include "view/scroll.h"

#include <string.h>

#define VISIT_LIMIT 100
#define LONGEST_WAIT 10

typedef struct {
    char *path; // NULL if it was a tab with a list.
    uint64_t tab;
    Position position;
} Visit;

static struct {
    size_t offset;
    size_t from; // Where going back returns to.
    Position listed_from;
    // What the server found, until it is known where the name is used.
    char *path;
    Position start;
    Position end;
    bool here;
    Visit visits[VISIT_LIMIT];
    size_t visit_count;
} definition;

// For a name in a project that the server doesn't know.
static struct {
    char *name;
    char *path; // The file that it is searched from, with its unsaved changes.
    Buffer *text;
    uint64_t tab; // The one with the list. 0 until it is there.
    bool listing; // The list is on its way into its tab.
    bool more; // Than was found so far.
    bool left_out; // The server can't know all uses.
    double wait; // Until the list is renewed with what was found by then.
    uintptr_t count;
} search;

void forget_visits(void) {
    while (definition.visit_count > 0) {
        free(definition.visits[--definition.visit_count].path);
    }
}

void move_visits(const char *from, const char *to) {
    for (size_t i = 0; i < definition.visit_count; i++) {
        Visit *visit = &definition.visits[i];
        const char *rest = visit->path ? rest_of_path(from, visit->path) : NULL;

        if (rest) {
            size_t size = strlen(to) + strlen(rest) + 1;
            char *path = allocate(size);
            snprintf(path, size, "%s%s", to, rest);
            free(visit->path);
            visit->path = path;
        }
    }
}

static void tell_unreadable(const char *path, const char *error) {
    size_t size = strlen(path) + strlen(error) + sizeof "Couldn’t open “”.\n\n";
    char *note = allocate(size);
    snprintf(note, size, "Couldn’t open “%s”.\n\n%s", path, error);
    open_note(note);
    free(note);
}

static void arrive(Position start, Position end) {
    leave_link();
    close_popup();
    leave_find_field();
    const Buffer *buffer = app.left.editor.buffer;
    size_t offset = position_offset(buffer, start);
    // Some servers answer with the whole definition instead of its name.
    bool name = end.line == start.line && end.unit > start.unit;
    editor_select(&app.left.editor, offset, name ? position_offset(buffer, end) : offset);
    scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_CENTER);
    update_uses();
    restart_blink();
    platform_redraw();
}

static bool go_to(const char *path, Position start, Position end) {
    char error[ERROR_LIMIT];

    if (!open_file(path, error)) {
        tell_unreadable(path, error);
        return false;
    }

    arrive(start, end);

    return true;
}

static Visit visit_now(Position position) {
    bool listed = current_listing();

    return (Visit){listed ? NULL : duplicate(app.left.path), listed ? current_tab()->id : 0, position};
}

static void remember(Visit visit) {
    if (definition.visit_count == VISIT_LIMIT) {
        free(definition.visits[0].path);
        memmove(definition.visits, definition.visits + 1, --definition.visit_count * sizeof *definition.visits);
    }

    definition.visits[definition.visit_count++] = visit;
}

static void go_to_new(const char *path, Position start, Position end) {
    Visit here = visit_now(position_at(app.left.editor.buffer, definition.from));

    if (go_to(path, start, end)) {
        remember(here);
    } else {
        free(here.path);
    }
}

// Some servers answer a keyword, such as static in C, with the name that it belongs to.
static bool is_there_already(const char *path, Position position) {
    const Buffer *text = app.left.editor.buffer;

    if (tab_of(path) != current_tab()) {
        return false;
    }

    size_t offset = position_offset(text, position);
    bool keyword = syntax_kind_now(app.left.syntax, definition.offset) == KIND_KEYWORD;
    Match word;
    walk_word(text, definition.offset, &word.start, &word.end);

    return (offset >= word.start && offset < word.end) ||
           (keyword && buffer_line_at(text, offset) == buffer_line_at(text, definition.offset));
}

static bool declares(const Reference *place, Match name) {
    size_t offset = place->declaration ? position_offset(app.left.editor.buffer, place->start) : SIZE_MAX;

    return offset >= name.start && offset < name.end && tab_of(place->path) == current_tab();
}

static char *text_of(Match name) {
    size_t length = name.end - name.start;
    char *text = allocate(length + 1);
    text[buffer_read(app.left.editor.buffer, name.start, length, text)] = 0;

    return text;
}

static void show_list(Listing *list) {
    // Another program can have changed the text since.
    Visit here = visit_now(definition.listed_from);
    show_listing(list);
    remember(here);
}

static bool has_uses(ReferenceList list) {
    for (size_t i = 0; i < list.count; i++) {
        if (!list.places[i].declaration) {
            return true;
        }
    }

    return false;
}

static void show_uses(Match name, ReferenceList list) {
    if (!has_uses(list)) {
        free_references(&list);
        const Buffer *text = app.left.editor.buffer;
        arrive(position_at(text, name.start), position_at(text, name.end));
        return;
    }

    char *text = text_of(name);
    definition.listed_from = position_at(app.left.editor.buffer, definition.from);
    list_references(text, app.left.path, app.left.editor.buffer, list, show_list);
    free(text);
}

// The name that a click on a keyword leads to can be somewhere else on the line.
static size_t name_offset(void) {
    return definition.here ? position_offset(app.left.editor.buffer, definition.start) : definition.offset;
}

static Match name_there(void) {
    Match name;
    walk_word(app.left.editor.buffer, name_offset(), &name.start, &name.end);

    return name;
}

static void show_found(Listing *list) {
    if (search.tab) {
        renew_listing(list);
    } else {
        // Going to its tab must not end the search.
        search.listing = true;
        show_list(list);
        search.listing = false;
        search.tab = current_tab()->id;
    }

    mark_listing(search.more);
}

static void search_answered(ReferenceList list, SearchState state) {
    search.more = state != SEARCH_DONE || search.left_out;

    if (has_uses(list)) {
        list_references(search.name, search.path, search.text, list, show_found);
        return;
    }

    free_references(&list);

    if (search.tab) {
        mark_listing(search.more);
    } else if (state != SEARCH_GOES_ON) {
        show_uses(name_there(), (ReferenceList){0});
    }
}

static void hurry(void *count) {
    if ((uintptr_t)count != search.count || !server_is_searching(app.server)) {
        return;
    }

    // Another answer would take the place of the list that is being made. On a slow disk, none would ever be shown.
    if (!is_listing_references()) {
        server_hurry_search(app.server);
    }

    search.wait = search.wait * 2 < LONGEST_WAIT ? search.wait * 2 : LONGEST_WAIT;
    platform_after(search.wait, hurry, count);
}

static char *load(const char *path, size_t *length, FileStamp *stamp) {
    char error[ERROR_LIMIT];
    LoadedFile file;

    if (!document_load(path, &file, error)) {
        return NULL;
    }

    *length = file.length;
    *stamp = file.stamp;

    return file.bytes;
}

static void searched(FoundFiles found) {
    search.left_out = found.left_out;

    if (!server_search_in(app.server, found.files, found.count, found.more)) {
        forget_project_search();
    }
}

// The server knows only this file, so Swan looks for the name in the others.
static void search_files(Match name) {
    ReferenceSearch by = {load, search_answered};

    if (server_search_references(app.server, app.left.path, name_offset(), by)) {
        search.name = text_of(name);
        search.path = duplicate(app.left.path);
        search.text = buffer_copy(app.left.editor.buffer);
        definition.listed_from = position_at(app.left.editor.buffer, definition.from);
        search_project(search.name, searched);
        search.wait = 0.5;
        platform_after(search.wait, hurry, (void *)++search.count);
    }
}

static void referenced(ReferenceList list, bool private) {
    Match name = name_there();
    bool declared = definition.here;

    for (size_t i = 0; i < list.count && !declared; i++) {
        declared = declares(&list.places[i], name);
    }

    if (declared && (private || !server_wants_headers(app.server))) {
        show_uses(name, list);
        return;
    }

    free_references(&list);

    if (declared) {
        search_files(name);
    } else {
        go_to_new(definition.path, definition.start, definition.end);
    }
}

static void defined(const char *path, Position start, Position end) {
    if (!path) {
        open_note_at(definition.offset, "No definition found.");
        return;
    }

    free(definition.path);
    definition.path = duplicate(path);
    definition.start = start;
    definition.end = end;
    definition.here = is_there_already(path, start);

    // Servers lead from the definition to the declaration and back, so only the references tell whether this is one.
    if (server_find_references(app.server, app.left.path, name_offset(), referenced)) {
        return;
    }

    if (definition.here) {
        go_to(path, start, end);
    } else {
        go_to_new(path, start, end);
    }
}

void leave_definition(void) {
    if (search.listing) {
        return;
    }

    server_forget_definition(app.server);
    forget_project_search();
    forget_reference_list();
    free(search.name);
    free(search.path);
    buffer_free(search.text);
    search.name = NULL;
    search.path = NULL;
    search.text = NULL;
    search.tab = 0;
    search.left_out = false;
}

void forget_definition(void) {
    if (!search.tab) {
        leave_definition();
    }
}

void define_at(size_t offset, size_t from) {
    forget_definition();
    definition.offset = offset;
    definition.from = from;

    if (!server_define(app.server, app.left.path, offset, defined)) {
        open_note_at(offset, "No definition found.");
    }
}

bool awaits_definition(DefinitionPlace *place) {
    *place = (DefinitionPlace){definition.offset, definition.from};

    return server_is_defining(app.server);
}

void go_to_definition(size_t offset, const char *path, Position start, Position end) {
    forget_definition();
    definition.offset = offset;
    definition.from = offset;
    defined(path, start, end);
}

void go_to_reference(const char *path, Position start, Position end) {
    definition.from = app.left.editor.selections[0].head;
    go_to_new(path, start, end);
}

void go_back(void) {
    forget_definition();

    while (definition.visit_count > 0) {
        Visit visit = definition.visits[--definition.visit_count];
        Tab *tab = visit.path ? NULL : tab_with(visit.tab);

        if (visit.path) {
            go_to(visit.path, visit.position, visit.position);
            free(visit.path);
            return;
        }

        // References that were closed are gone, so the way leads on to the place before.
        if (tab) {
            show_tab(tab);
            arrive(visit.position, visit.position);
            return;
        }
    }
}

void stop_defining(void) {
    leave_definition();
    forget_visits();
    free(definition.path);
    memset(&definition, 0, sizeof definition);
}
