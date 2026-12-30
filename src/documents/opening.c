#include "opening.h"

#include "app.h"
#include "blinking.h"
#include "closing.h"
#include "editor/text/allocate.h"
#include "git/endings.h"
#include "git/lines.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/project.h"
#include "language/suggesting.h"
#include "language/uses.h"
#include "recovering.h"
#include "searching.h"
#include "sidebar/sidebar.h"
#include "starting.h"
#include "tabs.h"
#include "typing.h"
#include "view/scroll.h"

#include <math.h>
#include <string.h>

// Anything can happen while a question is open, also in the background.
static int ask(const char *title, const char *detail, const char *const *buttons, int count) {
    forget_definition();
    bool kept = keep_stamps(false);
    int answer = platform_ask(title, detail, buttons, count);
    keep_stamps(kept);

    return answer;
}

void tell(const char *title, const char *detail) {
    static const char *const buttons[] = {"OK"};
    ask(title, detail, buttons, 1);
}

void tell_unopened(const char *path, const char *error) {
    char title[ERROR_LIMIT];
    snprintf(title, sizeof title, "Couldn’t open “%.150s”", name_of(path));
    tell(title, error);
}

int ask_about(const char *title, const char *const *names, size_t count, const char *detail,
              const char *const *buttons, int button_count) {
    enum { NAME_LIMIT = 10, REST = 40 };
    size_t listed = count < 2 ? 0 : count < NAME_LIMIT ? count : NAME_LIMIT;
    size_t size = strlen(detail) + REST;

    for (size_t i = 0; i < listed; i++) {
        size += strlen(names[i]) + 1;
    }

    char *text = allocate(size);
    size_t length = 0;

    for (size_t i = 0; i < listed; i++) {
        length += (size_t)snprintf(text + length, size - length, "%s\n", names[i]);
    }

    if (listed > 0 && count > listed) {
        length += (size_t)snprintf(text + length, size - length, "and %zu more\n", count - listed);
    }

    snprintf(text + length, size - length, "%s%s", listed > 0 ? "\n" : "", detail);
    int answer = ask(title, text, buttons, button_count);
    free(text);

    return answer;
}

static void open_syntax(void) {
    syntax_close(app.left.syntax);
    app.left.syntax = syntax_open(app.left.path, app.left.editor.buffer);
}

void close_unneeded_server(void) {
    // The list of uses in sight can still be growing after its file was closed.
    if (server_exists(app.left.path, app.left.editor.buffer) || server_is_searching(app.server)) {
        return;
    }

    for (size_t i = 0; i < tab_count(); i++) {
        const Side *side = side_of(tab_at(i));

        if (server_fits(app.server, side->path, side->editor.buffer)) {
            return;
        }
    }

    server_close(app.server);
    app.server = NULL;
}

static bool servers_started;
// How many times several files are being opened. The system can ask for more while an error is shown.
static size_t openings;

void show_language(void) {
    if (!app.left.syntax) {
        open_syntax();
    }

    // The files before the last one would each start a server that nobody needs.
    if (openings > 0) {
        server_rest(app.server);
        return;
    }

    if (servers_started && server_exists(app.left.path, app.left.editor.buffer)) {
        app.server = server_open(app.server, app.left.path, app.left.editor.buffer);
    } else {
        server_rest(app.server);
    }

    close_unneeded_server();
    share_project();
}

void start_servers(void) {
    servers_started = true;
    show_language();
}

void stop_servers(void) {
    servers_started = false;
}

void open_language(void) {
    open_syntax();
    show_language();
}

void language_installed(void) {
    if (!app.left.syntax) {
        open_syntax();
    }

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        const Side *side = side_of(tab);
        syntax_language_installed(side->syntax);
        listing_language_installed(tab->listing);
        old_lines_language_installed(tab->old_lines, side->path);
    }

    platform_redraw();
}

void set_document(char *bytes, size_t length, char *path, FileStamp stamp, bool byte_order_mark) {
    leave_link();
    clear_uses();
    close_suggestions();
    editor_close(&app.left.editor);
    editor_open(&app.left.editor, bytes, length);
    free(app.left.path);
    app.left.path = path;
    open_language();
    app.left.stamp = stamp;
    Tab *tab = current_tab();
    tab->byte_order_mark = byte_order_mark;
    tab->saved = app.left.editor.revision;
    app.left.view.scroll_x = 0;
    app.left.view.scroll_y = 0;
    app.left.view.widest = 0;
    close_popup();
    set_typing(false);
    find_starts_at(0);
    update_uses();
    update_title();
    restart_blink();
    platform_redraw();
}

bool open_file(const char *path, char error[ERROR_LIMIT]) {
    Tab *open = tab_of(path);
    LoadedFile file;

    if (open) {
        show_tab(open);
        return true;
    }

    if (!document_load(path, &file, error)) {
        return false;
    }

    add_tab();
    set_document(file.bytes, file.length, duplicate(path), file.stamp, file.byte_order_mark);

    return true;
}

void app_open(const char *path) {
    forget_definition();

    if (platform_is_folder(path)) {
        change_workspace(path);
        return;
    }

    leave_rows();
    char error[ERROR_LIMIT];

    // A path that doesn't exist yet becomes a new document that saves there.
    if (!tab_of(path) && !exists(platform_stamp(path))) {
        add_tab();
        set_document(NULL, 0, duplicate(path), (FileStamp){0}, false);
    } else if (!open_file(path, error)) {
        tell_unopened(path, error);
    }
}

const char *folder_to_open(const char *const *paths, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!platform_is_folder(paths[i])) {
            return NULL;
        }
    }

    return count > 0 ? paths[0] : NULL;
}

void app_open_all(const char *const *paths, size_t count) {
    const char *folder = folder_to_open(paths, count);
    const char *shown = NULL;

    if (folder) {
        app_open(folder);
        return;
    }

    openings++;
    bool kept = keep_stamps(true);

    for (size_t i = 0; i < count; i++) {
        if (platform_is_folder(paths[i])) {
            continue;
        }

        // Going to a tab that is there already would put the next ones beside it, and not beside each other.
        if (!tab_of(paths[i])) {
            app_open(paths[i]);
        }

        shown = tab_of(paths[i]) ? paths[i] : shown;
    }

    if (shown) {
        app_open(shown);
    }

    keep_stamps(kept);
    openings--;

    if (current_tab()) {
        show_language();
    }
}

void new_document(void) {
    add_tab();
    set_document(NULL, 0, NULL, (FileStamp){0}, false);
}

#define FOLLOW_LIMIT ((size_t)4 * 1024 * 1024)

static char *text_of(const Buffer *buffer, size_t start, size_t end) {
    char *text = allocate(end - start);
    buffer_read(buffer, start, end - start, text);

    return text;
}

static bool same_line(const Buffer *old, size_t old_line, const Buffer *now, size_t line) {
    size_t old_start = buffer_line_start(old, old_line);
    size_t old_end = buffer_line_end(old, old_line);

    if (line >= buffer_line_count(now)) {
        return false;
    }

    size_t start = buffer_line_start(now, line);
    size_t end = buffer_line_end(now, line);

    if (end - start != old_end - old_start) {
        return false;
    }

    char *old_text = text_of(old, old_start, old_end);
    char *text = text_of(now, start, end);
    bool same = memcmp(old_text, text, end - start) == 0;
    free(old_text);
    free(text);

    return same;
}

// How a line ends doesn't matter for where it went.
static char *text_to_follow(const Buffer *buffer, size_t *length) {
    char *text = allocate(buffer_length(buffer) + 1);
    *length = unify_endings(text, buffer_read(buffer, 0, buffer_length(buffer), text));

    if (*length > 0 && text[*length - 1] != '\n') {
        text[(*length)++] = '\n';
    }

    return text;
}

static void follow_lines(const Buffer *old, const Buffer *now, size_t *lines, size_t line_count) {
    // Reading so much would hold up the window.
    if (buffer_length(old) > FOLLOW_LIMIT || buffer_length(now) > FOLLOW_LIMIT) {
        return;
    }

    size_t old_length;
    size_t length;
    size_t count;
    char *old_text = text_to_follow(old, &old_length);
    char *text = text_to_follow(now, &length);
    LineChange *changes = lines_compare(old_text, old_length, text, length, &count);

    for (size_t i = 0; i < line_count; i++) {
        lines[i] = lines_follow(changes, count, lines[i]);
    }

    free(changes);
    free(old_text);
    free(text);
}

void show_newer(LoadedFile file) {
    Editor *editor = &app.left.editor;
    View *view = &app.left.view;
    Buffer *newer = buffer_new(file.bytes, file.length);
    Change change;
    Tab *tab = current_tab();
    uint64_t before = editor->revision;
    DefinitionPlace awaited;
    bool awaits = false;
    app.left.stamp = file.stamp;
    tab->byte_order_mark = file.byte_order_mark;

    // It is an edit like any other, so that the colors stay and undo can bring the old text back.
    if (buffer_difference(editor->buffer, newer, &change)) {
        leave_link();
        clear_uses();
        close_suggestions();
        close_popup();
        awaits = awaits_definition(&awaited);
        double line_height = (double)view->font.line_height;
        size_t old_top = view_line_in(view, (size_t)(view->scroll_y / line_height));
        size_t old_cursor = buffer_line_at(editor->buffer, editor->selections[0].head);
        size_t lines[] = {old_top, old_cursor, awaits ? buffer_line_at(editor->buffer, awaited.offset) : 0};
        size_t old_name = lines[2];
        follow_lines(editor->buffer, newer, lines, sizeof lines / sizeof *lines);
        size_t top = lines[0];
        size_t cursor = lines[1];

        awaits = awaits && same_line(editor->buffer, old_name, newer, lines[2]);

        if (awaits) {
            size_t moved = buffer_line_start(newer, lines[2]) - buffer_line_start(editor->buffer, old_name);
            awaited.offset += moved;
            awaited.from += moved;
        }

        Selection selection = editor->selections[0];
        size_t start = buffer_line_start(editor->buffer, old_cursor);
        bool one_line = selection_start(&selection) >= start &&
                        selection_end(&selection) <= buffer_line_end(editor->buffer, old_cursor);
        bool kept = same_line(editor->buffer, old_cursor, newer, cursor);
        size_t anchor = selection.anchor - start;
        size_t head = selection.head - start;
        char *text = text_of(newer, change.start, change.new_end);
        editor_checkpoint(editor, EDIT_OTHER, change.start);
        editor_change(editor, change.start, change.old_end, text, change.new_end - change.start);
        free(text);

        // A selection of several lines moves with the text around it.
        if (one_line) {
            size_t last = buffer_line_count(editor->buffer) - 1;
            cursor = cursor < last ? cursor : last;
            start = buffer_line_start(editor->buffer, cursor);
            editor_select(editor, kept ? start + anchor : start, kept ? start + head : start);
        }

        // At the very top, what is added there comes into sight.
        if (view->scroll_y > 0) {
            view->scroll_y = fmax(0, view->scroll_y + ((double)top - (double)old_top) * line_height);
        }

        scroll_by(view, editor, 0, 0);
    }

    editor_detect_style(editor);
    buffer_free(newer);
    tab->saved = editor->revision;
    refresh(before);
    server_saved(app.server);
    drop_recovery(tab);
    set_typing(false);

    // The server's answer would be about the old text.
    if (awaits) {
        define_at(awaited.offset, awaited.from);
    }
}

void reload_if_changed(void) {
    Tab *tab = current_tab();

    // What an input method is still writing would end up somewhere else.
    if (!app.left.path || tab->save || is_modified(tab) || app.left.editor.composition.length > 0) {
        return;
    }

    FileStamp now = platform_stamp(app.left.path);
    LoadedFile file;
    char error[ERROR_LIMIT];

    if (!exists(now) || same_stamp(now, app.left.stamp) || !document_load(app.left.path, &file, error)) {
        return;
    }

    show_newer(file);
}
