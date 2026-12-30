#include "listing.h"

#include "blinking.h"
#include "document.h"
#include "editor/text/allocate.h"
#include "language/definitions.h"
#include "opening.h"
#include "searching.h"
#include "starting.h"
#include "tabs.h"
#include "view/scroll.h"

#include <string.h>

#define OPEN_SECONDS 0.004

// Of texts that were read again. Their colors take many times as much.
#ifndef READ_AGAIN_LIMIT
#define READ_AGAIN_LIMIT ((size_t)2 * 1024 * 1024)
#endif

typedef struct {
    char *path;
    Buffer *text;
    FileStamp stamp; // Zero if the text can't be read again.
    size_t name; // The line with its name.
    Syntax *syntax;
    bool colored; // Only files that were in sight are.
    bool read_again; // Its text can go when it is out of sight.
} Source;

typedef struct {
    Listing *list; // NULL once nobody waits for them.
    size_t count;
    struct {
        size_t source;
        char *path;
        FileStamp stamp;
        Buffer *text; // NULL if the file isn't the same any more.
    } files[];
} ReadingAgain;

struct Listing {
    ListingKind kind;
    char *name;
    char *folder;
    Source *sources;
    size_t source_count;
    size_t source_capacity;
    ListedLine *lines;
    Target *targets; // One for each line.
    size_t *codes;   // The source that each line is from.
    size_t line_count;
    size_t line_capacity;
    Use *uses;
    size_t use_count;
    size_t use_capacity;
    size_t highest_number;
    bool more;
    char *text;
    size_t length;
    size_t capacity;
    ReadingAgain *reading; // NULL if it isn't running.
    size_t read_again_bytes;
    size_t first_source_shown;
    size_t last_source_shown;
    Buffer *shown; // The text once the list is finished, until the editor of the tab takes it.
};

Listing *listing_new(ListingKind kind, const char *name, const char *folder) {
    Listing *list = allocate(sizeof *list);
    *list = (Listing){.kind = kind, .name = duplicate(name), .folder = folder ? duplicate(folder) : NULL};

    return list;
}

static void free_list(void *context) {
    Listing *list = context;

    for (size_t i = 0; i < list->source_count; i++) {
        syntax_close(list->sources[i].syntax);
        buffer_free(list->sources[i].text);
        free(list->sources[i].path);
    }

    free(list->sources);
    free(list->lines);
    free(list->targets);
    free(list->codes);
    free(list->uses);
    free(list->text);
    buffer_free(list->shown);
    free(list->name);
    free(list->folder);
    free(list);
}

static void nothing_to_do(void *list) {
    (void)list;
}

void listing_free(Listing *list) {
    if (!list) {
        return;
    }

    if (list->reading) {
        list->reading->list = NULL;
    }

    // The languages share the text of their files, which only the main thread may let go of then.
    for (size_t i = 0; i < list->source_count; i++) {
        Source *source = &list->sources[i];

        if (source->colored) {
            syntax_let_go(source->syntax);
            buffer_free(source->text);
            source->text = NULL;
        }
    }

    // The colors of 400 files take 14 ms, and the texts of 10,000 files 12 ms.
    platform_background(free_list, nothing_to_do, list);
}

ListingKind listing_kind(const Listing *list) {
    return list->kind;
}

const char *listing_name(const Listing *list) {
    return list->name;
}

const char *listing_folder(const Listing *list) {
    return list->folder;
}

size_t listing_add_source(Listing *list, const char *path, Buffer *text, FileStamp stamp) {
    if (list->source_count == list->source_capacity) {
        list->source_capacity = list->source_capacity * 2 + 16;
        list->sources = reallocate(list->sources, list->source_capacity * sizeof *list->sources);
    }

    list->sources[list->source_count] = (Source){.path = duplicate(path), .text = text, .stamp = stamp};

    return list->source_count++;
}

static char *add_space(Listing *list, size_t length) {
    if (list->length + length > list->capacity) {
        list->capacity = (list->length + length) * 2;
        list->text = reallocate(list->text, list->capacity);
    }

    char *space = list->text + list->length;
    list->length += length;

    return space;
}

void listing_add_line(Listing *list, ListedLine line, Target target) {
    if (list->line_count > 0) {
        // A carriage return at the end of the last line would otherwise count as a part of its break.
        if (list->length > 0 && list->text[list->length - 1] == '\r') {
            *add_space(list, 1) = '\r';
        }

        *add_space(list, 1) = '\n';
    }

    if (list->line_count == list->line_capacity) {
        list->line_capacity = list->line_capacity * 2 + 64;
        list->lines = reallocate(list->lines, list->line_capacity * sizeof *list->lines);
        list->targets = reallocate(list->targets, list->line_capacity * sizeof *list->targets);
        list->codes = reallocate(list->codes, list->line_capacity * sizeof *list->codes);
    }

    list->lines[list->line_count] = line;
    list->codes[list->line_count] = NOWHERE;
    list->targets[list->line_count++] = target;
    list->highest_number = line.number > list->highest_number ? line.number : list->highest_number;
}

// A message can have several lines, but it gets only one.
void listing_add_words(Listing *list, const char *words) {
    size_t length = strlen(words);

    if (length == 0) {
        return;
    }

    char *space = add_space(list, length);

    for (size_t i = 0; i < length; i++) {
        space[i] = words[i] == '\n' || words[i] == '\r' ? ' ' : words[i];
    }
}

void listing_add_gap(Listing *list) {
    if (list->line_count > 0) {
        listing_add_line(list, (ListedLine){0}, (Target){.source = NOWHERE});
    }
}

void listing_add_name(Listing *list, size_t source, LineState state) {
    // What is gone can't be opened.
    Target target = {state == LINE_REMOVED ? NOWHERE : source, 0, false};
    const char *path = list->sources[source].path;
    const char *rest = list->folder ? rest_of_path(list->folder, path) : NULL;
    path = rest && *rest == '/' ? rest + 1 : path;
    listing_add_gap(list);
    list->sources[source].name = list->line_count;
    listing_add_line(list, (ListedLine){.muted = (size_t)(name_of(path) - path), .name = true, .state = state},
                     target);
    listing_add_words(list, path);
}

size_t listing_add_code(Listing *list, size_t source, size_t line, ListedLine look, Target target) {
    const Buffer *text = list->sources[source].text;
    size_t start = buffer_line_start(text, line);
    size_t length = buffer_line_end(text, line) - start;
    look.start = start;
    listing_add_line(list, look, target);
    list->codes[list->line_count - 1] = source;
    size_t shown = list->length;

    if (length > 0) {
        buffer_read(text, start, length, add_space(list, length));
    }

    return shown;
}

void listing_add_use(Listing *list, Use use) {
    if (list->use_count == list->use_capacity) {
        list->use_capacity = list->use_capacity * 2 + 16;
        list->uses = reallocate(list->uses, list->use_capacity * sizeof *list->uses);
    }

    list->uses[list->use_count++] = use;
}

void listing_forget_text(Listing *list, size_t source) {
    if (exists(list->sources[source].stamp)) {
        buffer_free(list->sources[source].text);
        list->sources[source].text = NULL;
    }
}

void listing_finish(Listing *list) {
    // Every text has a line.
    if (list->line_count == 0) {
        listing_add_line(list, (ListedLine){0}, (Target){.source = NOWHERE});
    }

    list->shown = buffer_new(list->text, list->length);
    list->text = NULL;
}

static bool same_folder(const char *a, const char *b) {
    return a && b ? strcmp(a, b) == 0 : a == b;
}

static Tab *tab_for(const Listing *list) {
    for (size_t i = 0; i < tab_count(); i++) {
        const Listing *other = tab_at(i)->listing;

        // The name of the main branch can change, but not which list it is.
        if (other && other->kind == list->kind && same_folder(other->folder, list->folder) &&
            (list->kind != LISTING_USES || strcmp(other->name, list->name) == 0)) {
            return tab_at(i);
        }
    }

    return NULL;
}

static size_t next_place(const Listing *list, size_t line, bool down) {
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

static void put_in_tab(Listing *list) {
    Tab *tab = current_tab();
    listing_free(tab->listing);
    editor_close(&app.left.editor);
    tab->listing = list;

    editor_open_buffer(&app.left.editor, list->shown);
    list->shown = NULL;
    app.left.editor.read_only = true;
    tab->saved = app.left.editor.revision;
    app.left.view.widest = 0;
    app.left.view.highest_number = list->highest_number;
}

void show_listing(Listing *list) {
    Tab *tab = tab_for(list);

    if (tab) {
        show_tab(tab);
    } else {
        add_tab();
        show_language();
    }

    put_in_tab(list);
    app.left.view.scroll_x = 0;
    app.left.view.scroll_y = 0;
    select_line(next_place(list, 0, true));
    find_starts_at(0);
    update_title();
    restart_blink();
}

// The files are in the order of their paths. Without this one it is the next one, or else the number of files.
static size_t source_from(const Listing *list, const char *path) {
    size_t low = 0;
    size_t high = list->source_count;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (strcmp(list->sources[middle].path, path) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

static bool same_target(const Listing *list, size_t a, size_t b) {
    return list->targets[a].source == list->targets[b].source && list->targets[a].line == list->targets[b].line &&
           !list->lines[a].name && !list->lines[b].name;
}

// The first line for this line of a source, or else for the one before it, which can be the name of the source.
static size_t line_for(const Listing *list, size_t source, size_t line) {
    size_t name = list->sources[source].name;
    size_t next = source + 1;

    // One that is only there for its old lines has no name.
    while (next < list->source_count && list->sources[next].name <= name) {
        next++;
    }

    size_t low = name + 1;
    size_t high = next < list->source_count ? list->sources[next].name : list->line_count;

    while (low < high) {
        size_t middle = (low + high) / 2;
        size_t known = middle;

        while (known > low && list->targets[known].source == NOWHERE) {
            known--;
        }

        if (list->targets[known].source == NOWHERE || list->targets[known].line <= line) {
            low = middle + 1;
        } else {
            high = known;
        }
    }

    size_t found = low - 1;

    while (found > name && (list->targets[found].source == NOWHERE || same_target(list, found - 1, found))) {
        found--;
    }

    return found;
}

// The line that leads to the same place in another version of the list.
static size_t line_again(const Listing *old, size_t line, const Listing *list) {
    size_t last = list->line_count - 1;
    size_t known = line < old->line_count ? line : old->line_count - 1;

    while (known > 0 && old->targets[known].source == NOWHERE) {
        known--;
    }

    Target target = old->targets[known];

    if (target.source == NOWHERE) {
        return line < last ? line : last;
    }

    // Lines that were removed all lead to the one after them.
    size_t first = known;

    while (first > 0 && same_target(old, first - 1, known)) {
        first--;
    }

    const char *path = old->sources[target.source].path;
    size_t source = source_from(list, path);

    if (source == list->source_count) {
        return last;
    }

    if (strcmp(list->sources[source].path, path) != 0) {
        return list->sources[source].name;
    }

    size_t found = old->lines[known].name ? list->sources[source].name : line_for(list, source, target.line);

    for (size_t i = first; i < known && found < last && same_target(list, found, found + 1); i++) {
        found++;
    }

    found += line - known;

    return found < last ? found : last;
}

static bool same_list(const Listing *old, const Listing *list) {
    Change change;

    if (old->line_count != list->line_count || strcmp(old->name, list->name) != 0) {
        return false;
    }

    for (size_t i = 0; i < list->line_count; i++) {
        ListedLine a = old->lines[i];
        ListedLine b = list->lines[i];

        if (a.number != b.number || a.state != b.state || a.start != b.start ||
            old->targets[i].line != list->targets[i].line) {
            return false;
        }
    }

    return !buffer_difference(app.left.editor.buffer, list->shown, &change);
}

// Opening the languages again would show all of it without colors for a moment. Both have their files in the same order.
static void keep_colors(Listing *old, Listing *list) {
    for (size_t i = 0, next = 0; i < list->source_count; i++) {
        Source *source = &list->sources[i];

        while (next < old->source_count && strcmp(old->sources[next].path, source->path) < 0) {
            next++;
        }

        if (next == old->source_count || strcmp(old->sources[next].path, source->path) != 0) {
            continue;
        }

        Source *before = &old->sources[next++];
        Change change;

        if (!before->colored) {
            continue;
        }

        if (!source->text && exists(source->stamp) && same_stamp(source->stamp, before->stamp)) {
            source->text = before->text;
            source->read_again = true;
            list->read_again_bytes += buffer_length(source->text);
            before->text = NULL;
        }

        if (!source->text) {
            continue;
        }

        source->syntax = before->syntax;
        source->colored = true;
        before->syntax = NULL;

        if (before->text && buffer_difference(before->text, source->text, &change)) {
            syntax_update(source->syntax, source->text);
        }
    }
}

// The offset of the same character in another version of the list.
static size_t offset_again(const Listing *old, size_t offset, const Listing *list) {
    Position position = position_at(app.left.editor.buffer, offset);
    position.line = line_again(old, position.line, list);

    return position_offset(list->shown, position);
}

void renew_listing(Listing *list) {
    Listing *old = current_listing();
    View *view = &app.left.view;
    Selection selection = app.left.editor.selections[0];
    double line_height = (double)view->font.line_height;
    size_t top = (size_t)(view->scroll_y / line_height);

    // Comparing hundreds of thousands of uses takes too long, and replacing them is just as good.
    if (list->kind != LISTING_USES && same_list(old, list)) {
        listing_free(list);
        return;
    }

    // Somebody at the very top of the changes wants to see new ones there.
    bool stays = view->scroll_y > 0 || list->kind == LISTING_USES;
    size_t new_top = stays ? line_again(old, top, list) : 0;
    bool selects = selection.anchor != selection.head;
    selection.head = offset_again(old, selection.head, list);
    selection.anchor = selects ? offset_again(old, selection.anchor, list) : selection.head;
    keep_colors(old, list);
    put_in_tab(list);
    view->scroll_y += ((double)new_top - (double)top) * line_height;
    scroll_by(view, &app.left.editor, 0, 0);
    editor_select(&app.left.editor, selection.anchor, selection.head);
    find_starts_at(selection_start(&selection));
    update_title();
    platform_redraw();
}

void mark_listing(bool more) {
    current_listing()->more = more;
    platform_redraw();
}

// The use at the offset, or else the first one on its line.
static const Use *use_near(const Listing *list, size_t offset) {
    const Buffer *text = app.left.editor.buffer;
    size_t line = buffer_line_at(text, offset);
    size_t start = buffer_line_start(text, line);
    size_t end = buffer_line_end(text, line);
    size_t low = 0;
    size_t high = list->use_count;
    const Use *found = NULL;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (list->uses[middle].start < start) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    for (const Use *use = list->uses + low; use < list->uses + list->use_count && use->start < end; use++) {
        found = !found || (offset >= use->start && offset < use->end) ? use : found;
    }

    return found;
}

void open_from_listing(size_t offset) {
    const Listing *list = current_listing();
    const Buffer *text = app.left.editor.buffer;
    size_t line = buffer_line_at(text, offset);

    if (list->targets[line].source == NOWHERE) {
        return;
    }

    // The name of a file leads to the first place in it.
    if (list->lines[line].name && next_place(list, line, true) > line &&
        list->targets[next_place(list, line, true)].source == list->targets[line].source) {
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
    const Listing *list = current_listing();
    double top = (double)(y - app.left.y - VIEW_TOP) + view->scroll_y;
    *line = top < 0 ? SIZE_MAX : (size_t)(top / (double)view->font.line_height);

    return x >= app.left.x && y >= app.left.y && *line < list->line_count && list->targets[*line].source != NOWHERE;
}

void click_listed(float x, float y) {
    size_t line;

    if (line_under(x, y, &line)) {
        open_from_listing(view_offset_at(&app.left.view, &app.left.editor, x - app.left.x, y - app.left.y));
    }
}

void select_listed_at(float x, float y) {
    size_t line;

    if (line_under(x, y, &line)) {
        select_line(line);
    }
}

bool move_in_listing(Command command) {
    if (command != COMMAND_UP && command != COMMAND_DOWN) {
        return false;
    }

    size_t line = buffer_line_at(app.left.editor.buffer, app.left.editor.selections[0].head);
    select_line(next_place(current_listing(), line, command == COMMAND_DOWN));
    scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_NEAREST);

    return true;
}

void listing_language_installed(Listing *list) {
    for (size_t i = 0; list && i < list->source_count; i++) {
        Source *source = &list->sources[i];
        source->colored = source->syntax;
        syntax_language_installed(source->syntax);
    }
}

static void draw_again(void *unused) {
    (void)unused;
    platform_redraw();
}

static void forget_out_of_sight(Listing *list) {
    Listing *gone = listing_new(list->kind, "", NULL);

    for (size_t i = 0; i < list->source_count; i++) {
        Source *source = &list->sources[i];

        if (!source->read_again || (i >= list->first_source_shown && i <= list->last_source_shown)) {
            continue;
        }

        list->read_again_bytes -= buffer_length(source->text);
        size_t moved = listing_add_source(gone, source->path, source->text, source->stamp);
        gone->sources[moved].syntax = source->syntax;
        gone->sources[moved].colored = source->colored;
        source->text = NULL;
        source->syntax = NULL;
        source->colored = false;
        source->read_again = false;

        for (size_t j = source->name; j < list->line_count && (list->codes[j] == i || list->codes[j] == NOWHERE); j++) {
            list->lines[j].syntax = NULL;
        }
    }

    listing_free(gone);
}

static void read_texts(void *context) {
    ReadingAgain *reading = context;

    for (size_t i = 0; i < reading->count; i++) {
        char error[ERROR_LIMIT];
        LoadedFile file;

        // A new file can be too large to read for nothing.
        if (!same_stamp(platform_stamp(reading->files[i].path), reading->files[i].stamp) ||
            !document_load(reading->files[i].path, &file, error)) {
            continue;
        }

        if (same_stamp(file.stamp, reading->files[i].stamp)) {
            reading->files[i].text = buffer_new(file.bytes, file.length);
        } else {
            free(file.bytes);
        }
    }
}

static void texts_read(void *context) {
    ReadingAgain *reading = context;
    Listing *list = reading->list;

    for (size_t i = 0; i < reading->count; i++) {
        Buffer *text = reading->files[i].text;

        if (list) {
            Source *source = &list->sources[reading->files[i].source];
            source->text = text;
            source->read_again = text;
            source->stamp = text ? source->stamp : (FileStamp){0};
            list->read_again_bytes += text ? buffer_length(text) : 0;
        } else {
            buffer_free(text);
        }

        free(reading->files[i].path);
    }

    if (list) {
        list->reading = NULL;

        if (list->read_again_bytes > READ_AGAIN_LIMIT) {
            forget_out_of_sight(list);
        }

        platform_redraw();
    }

    free(reading);
}

static void read_again(Listing *list, size_t first, size_t last) {
    ReadingAgain *reading = allocate(sizeof *reading + (last - first) * sizeof *reading->files);
    *reading = (ReadingAgain){.list = list};

    for (size_t i = first; i < last; i++) {
        size_t code = list->codes[i];
        const Source *source = code == NOWHERE ? NULL : &list->sources[code];
        bool added = reading->count > 0 && reading->files[reading->count - 1].source == code;

        if (source && !source->text && exists(source->stamp) && !added) {
            reading->files[reading->count].source = code;
            reading->files[reading->count].path = duplicate(source->path);
            reading->files[reading->count].stamp = source->stamp;
            reading->files[reading->count++].text = NULL;
        }
    }

    if (reading->count == 0) {
        free(reading);
        return;
    }

    list->reading = reading;
    platform_background(read_texts, texts_read, reading);
}

void prepare_listing(DrawOptions *options) {
    Listing *list = current_listing();
    const View *view = &app.left.view;
    size_t first = (size_t)(view->scroll_y / (double)view->font.line_height);
    size_t rows = (size_t)(view->height / view->font.line_height) + 2;
    first -= first > 0;
    double deadline = platform_time() + OPEN_SECONDS;
    bool late = false;
    bool unopened = false;
    first = first < list->line_count ? first : list->line_count;
    size_t last = first + rows < list->line_count ? first + rows + 1 : list->line_count;

    if (!list->reading) {
        read_again(list, first, last);
    }

    list->first_source_shown = SIZE_MAX;
    list->last_source_shown = 0;

    for (size_t i = first; i < last; i++) {
        size_t code = list->codes[i];

        if (code == NOWHERE) {
            continue;
        }

        list->first_source_shown = code < list->first_source_shown ? code : list->first_source_shown;
        list->last_source_shown = code > list->last_source_shown ? code : list->last_source_shown;
        Source *source = &list->sources[code];

        if (!source->colored && source->text && !late) {
            source->syntax = syntax_open(source->path, source->text);
            source->colored = true;
            late = platform_time() >= deadline;
        }

        unopened |= !source->colored && source->text;
        list->lines[i].syntax = source->syntax;
    }

    if (unopened) {
        platform_after(0, draw_again, NULL);
    }

    options->lines = list->lines;
    options->uses = list->uses;
    options->use_count = list->use_count;
    options->cursor_visible = false;
    options->more = list->more;
}
