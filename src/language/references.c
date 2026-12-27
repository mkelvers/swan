#include "references.h"

#include "blinking.h"
#include "definitions.h"
#include "documents/document.h"
#include "documents/opening.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "project.h"
#include "searching.h"
#include "view/scroll.h"
#include "workspace.h"

#include <string.h>

enum { LINES_AROUND = 2 };

typedef struct {
    char *path;
    Buffer *text; // NULL if it couldn't be read.
    Syntax *syntax;
    const Language *language;
    bool colored; // Only files that were in sight are.
} Source;

typedef struct {
    size_t source; // NOWHERE if the line leads to no file.
    size_t line;
    bool place;
} Target;
#define NOWHERE SIZE_MAX

struct References {
    char *name;
    char *from; // The file that it was asked in.
    bool project; // The language of a file in it depends on what the project has.
    Source *sources;
    size_t source_count;
    ListedLine *lines;
    Target *targets; // One for each line.
    size_t line_count;
    size_t line_capacity;
    Use *uses;
    size_t use_count;
    size_t highest_number;
    // Taken by the editor of the tab.
    char *text;
    size_t length;
    size_t capacity;
};

void references_free(References *references) {
    if (!references) {
        return;
    }

    for (size_t i = 0; i < references->source_count; i++) {
        syntax_close(references->sources[i].syntax);
        buffer_free(references->sources[i].text);
        free(references->sources[i].path);
    }

    free(references->sources);
    free(references->lines);
    free(references->targets);
    free(references->uses);
    free(references->text);
    free(references->name);
    free(references->from);
    free(references);
}

const char *references_name(const References *references) {
    return references->name;
}

const char *references_from(const References *references) {
    return references->project ? references->from : NULL;
}

void references_headers_known(References *references) {
    if (references) {
        references->project = false;

        for (size_t i = 0; i < references->source_count; i++) {
            references->sources[i].colored = false;
        }
    }
}

static char *add_space(References *list, size_t length) {
    if (list->length + length > list->capacity) {
        list->capacity = (list->length + length) * 2;
        list->text = reallocate(list->text, list->capacity);
    }

    char *space = list->text + list->length;
    list->length += length;

    return space;
}

// The text of the line comes after it.
static void add_line(References *list, ListedLine line, Target target) {
    if (list->line_count > 0) {
        *add_space(list, 1) = '\n';
    }

    if (list->line_count == list->line_capacity) {
        list->line_capacity = list->line_capacity * 2 + 64;
        list->lines = reallocate(list->lines, list->line_capacity * sizeof *list->lines);
        list->targets = reallocate(list->targets, list->line_capacity * sizeof *list->targets);
    }

    list->lines[list->line_count] = line;
    list->targets[list->line_count++] = target;
    list->highest_number = line.number > list->highest_number ? line.number : list->highest_number;
}

// A message can have several lines, but it gets only one.
static void add_words(References *list, const char *words) {
    size_t length = strlen(words);
    char *space = add_space(list, length);

    for (size_t i = 0; i < length; i++) {
        space[i] = words[i] == '\n' || words[i] == '\r' ? ' ' : words[i];
    }
}

static const char *path_in_workspace(const char *path) {
    const char *folder = workspace_folder();
    size_t length = folder ? strlen(folder) : 0;
    bool inside = length > 0 && strncmp(path, folder, length) == 0 && path[length] == '/';

    return inside ? path + length + 1 : path;
}

static void add_file_name(References *list, size_t source) {
    const char *path = path_in_workspace(list->sources[source].path);
    add_line(list, (ListedLine){.muted = (size_t)(name_of(path) - path)}, (Target){source, 0, false});
    add_words(list, path);
}

static size_t last_line(const Buffer *text) {
    size_t last = buffer_line_count(text) - 1;
    bool empty = last > 0 && buffer_line_start(text, last) == buffer_line_end(text, last);

    return empty ? last - 1 : last;
}

static size_t line_of(const Buffer *text, const Reference *place) {
    size_t last = last_line(text);

    return place->start.line < last ? place->start.line : last;
}

static void add_code(References *list, size_t source, size_t line, const Reference *places, size_t count) {
    const Buffer *text = list->sources[source].text;
    size_t start = buffer_line_start(text, line);
    size_t length = buffer_line_end(text, line) - start;
    add_line(list, (ListedLine){.start = start, .number = line + 1, .strong = count > 0},
             (Target){source, line, count > 0});
    size_t shown = list->length;
    buffer_read(text, start, length, add_space(list, length));

    for (size_t i = 0; i < count; i++) {
        size_t from = position_offset(text, places[i].start);
        size_t to = position_offset(text, places[i].end);
        from = from < start ? start : from > start + length ? start + length : from;
        to = to > start + length ? start + length : to;

        if (to > from) {
            list->uses[list->use_count++] = (Use){shown + from - start, shown + to - start};
        }
    }
}

static void add_places(References *list, size_t source, const Reference *places, size_t count) {
    const Buffer *text = list->sources[source].text;
    size_t last = last_line(text);
    size_t next = 0;
    bool first = true;

    for (size_t i = 0; i < count;) {
        size_t line = line_of(text, &places[i]);
        size_t from = line > LINES_AROUND ? line - LINES_AROUND : 0;

        if (!first && from > next) {
            add_line(list, (ListedLine){0}, (Target){.source = NOWHERE});
        }

        next = first || from > next ? from : next;
        first = false;

        for (size_t end = line + LINES_AROUND; next <= end && next <= last; next++) {
            size_t here = 0;

            while (i + here < count && line_of(text, &places[i + here]) == next) {
                here++;
            }

            add_code(list, source, next, places + i, here);
            i += here;
            end = here > 0 ? next + LINES_AROUND : end;
        }
    }
}

static void add_unreadable(References *list, size_t source, const Reference *places, size_t count, const char *error) {
    for (size_t i = 0; i < count; i++) {
        size_t line = places[i].start.line;
        add_line(list, (ListedLine){.number = line + 1, .muted = SIZE_MAX, .strong = true}, (Target){source, line, true});
        add_words(list, error);
    }
}

// The server knows the unsaved changes of the current file only.
static Buffer *text_of(const char *path, char error[ERROR_LIMIT]) {
    LoadedFile file;

    if (tab_of(path) == current_tab()) {
        return buffer_copy(app.left.editor.buffer);
    }

    return document_load(path, &file, error) ? buffer_new(file.bytes, file.length) : NULL;
}

static void add_source(References *list, const Reference *places, size_t count) {
    char error[ERROR_LIMIT];
    size_t source = list->source_count++;
    list->sources[source] = (Source){.path = duplicate(places->path), .text = text_of(places->path, error)};

    if (list->line_count > 0) {
        add_line(list, (ListedLine){0}, (Target){.source = NOWHERE});
    }

    add_file_name(list, source);

    if (list->sources[source].text) {
        add_places(list, source, places, count);
    } else {
        add_unreadable(list, source, places, count, error);
    }
}

static References *new_references(const char *name, const Reference *places, size_t count) {
    References *list = allocate(sizeof *list);
    Reference *used = allocate(count * sizeof *used);
    size_t used_count = 0;

    for (size_t i = 0; i < count; i++) {
        if (!places[i].declaration) {
            used[used_count++] = places[i];
        }
    }

    *list = (References){.name = duplicate(name),
                         .from = app.left.path ? duplicate(app.left.path) : NULL,
                         .sources = allocate(used_count * sizeof(Source)),
                         .uses = allocate(used_count * sizeof(Use))};

    for (size_t i = 0; i < used_count;) {
        size_t same = 1;

        while (i + same < used_count && strcmp(used[i + same].path, used[i].path) == 0) {
            same++;
        }

        add_source(list, used + i, same);
        i += same;
    }

    free(used);

    return list;
}

static Tab *tab_for(const char *name) {
    for (size_t i = 0; i < tab_count(); i++) {
        const References *references = tab_at(i)->references;

        if (references && strcmp(references->name, name) == 0) {
            return tab_at(i);
        }
    }

    return NULL;
}

static size_t next_place(const References *list, size_t line, bool down) {
    size_t next = line;

    while (down ? next + 1 < list->line_count : next > 0) {
        next += down ? 1 : (size_t)-1;

        if (list->targets[next].place) {
            return next;
        }
    }

    return line;
}

static void select_line(size_t line) {
    size_t start = buffer_line_start(app.left.editor.buffer, line);
    editor_select(&app.left.editor, start, start);
    platform_redraw();
}

void show_references(const char *name, const Reference *places, size_t count) {
    // It reads the current file, so it comes before going to another tab.
    References *list = new_references(name, places, count);
    Tab *tab = tab_for(name);

    if (tab) {
        show_tab(tab);
        references_free(tab->references);
        editor_close(&app.left.editor);
    } else {
        add_tab();
        tab = current_tab();
        editor_close(&app.left.editor);
        show_language();
    }

    tab->references = list;
    editor_open(&app.left.editor, list->text, list->length);
    list->text = NULL;
    app.left.editor.read_only = true;
    tab->saved = app.left.editor.revision;
    app.left.view.scroll_x = 0;
    app.left.view.scroll_y = 0;
    app.left.view.widest = 0;
    app.left.view.highest_number = list->highest_number;
    select_line(next_place(list, 0, true));
    find_starts_at(0);
    update_title();
    restart_blink();
}

// The one at the offset, or else the first one on its line.
static const Use *use_near(const References *list, size_t offset) {
    const Buffer *text = app.left.editor.buffer;
    size_t line = buffer_line_at(text, offset);
    const Use *found = NULL;

    for (size_t i = 0; i < list->use_count; i++) {
        const Use *use = &list->uses[i];

        if (buffer_line_at(text, use->start) == line && (!found || (offset >= use->start && offset < use->end))) {
            found = use;
        }
    }

    return found;
}

void open_reference(size_t offset) {
    const References *list = current_references();
    const Buffer *text = app.left.editor.buffer;
    size_t line = buffer_line_at(text, offset);

    if (list->targets[line].source == NOWHERE) {
        return;
    }

    // The name of a file leads to the first place in it.
    if (list->lines[line].number == 0) {
        line = next_place(list, line, true);
        offset = buffer_line_start(text, line);
    }

    Target target = list->targets[line];
    const Use *use = use_near(list, offset);
    Position start = {target.line, use ? position_at(text, use->start).unit : 0};
    Position end = {target.line, use ? position_at(text, use->end).unit : 0};
    select_line(line);
    char *path = duplicate(list->sources[target.source].path);
    go_to_reference(path, start, end);
    free(path);
}

// Returns false if what is there leads nowhere.
static bool line_under(float x, float y, size_t *line) {
    const View *view = &app.left.view;
    const References *list = current_references();
    double top = (double)(y - app.left.y - VIEW_TOP) + view->scroll_y;
    *line = top < 0 ? SIZE_MAX : (size_t)(top / (double)view->font.line_height);

    return x >= app.left.x && y >= app.left.y && *line < list->line_count && list->targets[*line].source != NOWHERE;
}

void click_reference(float x, float y) {
    size_t line;

    if (line_under(x, y, &line)) {
        open_reference(view_offset_at(&app.left.view, &app.left.editor, x - app.left.x, y - app.left.y));
    }
}

void select_reference_at(float x, float y) {
    size_t line;

    if (line_under(x, y, &line)) {
        select_line(line);
    }
}

bool move_in_references(Command command) {
    if (command != COMMAND_UP && command != COMMAND_DOWN) {
        return false;
    }

    size_t line = buffer_line_at(app.left.editor.buffer, app.left.editor.selections[0].head);
    select_line(next_place(current_references(), line, command == COMMAND_DOWN));
    scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_NEAREST);

    return true;
}

static void color(References *list, Source *source) {
    FileLanguage written = language_in(source->path, source->text, NULL);
    source->colored = true;
    list->project = list->project || written.project;

    if (source->syntax && written.language == source->language) {
        return;
    }

    for (size_t i = 0; i < list->line_count; i++) {
        list->lines[i].syntax = list->lines[i].syntax == source->syntax ? NULL : list->lines[i].syntax;
    }

    syntax_close(source->syntax);
    source->syntax = syntax_open(written.language, source->text);
    source->language = written.language;
}

void prepare_references(DrawOptions *options) {
    References *list = current_references();
    const View *view = &app.left.view;
    size_t first = (size_t)(view->scroll_y / (double)view->font.line_height);
    size_t rows = (size_t)(view->height / view->font.line_height) + 2;
    first -= first > 0;
    bool project = list->project;

    for (size_t i = first; i < list->line_count && i <= first + rows; i++) {
        if (list->lines[i].number == 0 || list->lines[i].muted > 0) {
            continue;
        }

        Source *source = &list->sources[list->targets[i].source];

        if (!source->colored) {
            color(list, source);
        }

        list->lines[i].syntax = source->syntax;
    }

    if (list->project && !project) {
        share_project();
    }

    options->lines = list->lines;
    options->uses = list->uses;
    options->use_count = list->use_count;
    options->cursor_visible = false;
}
