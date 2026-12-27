#include "opening.h"

#include "app.h"
#include "blinking.h"
#include "closing.h"
#include "editor/text/allocate.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/project.h"
#include "language/references.h"
#include "language/suggesting.h"
#include "language/uses.h"
#include "searching.h"
#include "starting.h"
#include "tabs.h"
#include "view/scroll.h"
#include "workspace.h"

#include <string.h>

void tell(const char *title, const char *detail) {
    static const char *const buttons[] = {"OK"};
    platform_ask(title, detail, buttons, 1);
}

void tell_unopened(const char *path, const char *error) {
    char title[ERROR_LIMIT];
    snprintf(title, sizeof title, "Couldn’t open “%.150s”", name_of(path));
    tell(title, error);
}

int ask_about(const char *title, const char *const *names, size_t count, const char *detail,
              const char *const buttons[3]) {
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
    int answer = platform_ask(title, text, buttons, 3);
    free(text);

    return answer;
}

static void open_syntax(void) {
    syntax_close(app.left.syntax);
    app.left.syntax = syntax_open(app.left.written.language, app.left.editor.buffer);
}

void close_unneeded_server(void) {
    if (server_exists(app.left.written.language, app.left.path, app.left.editor.buffer)) {
        return;
    }

    for (size_t i = 0; i < tab_count(); i++) {
        const Side *side = side_of(tab_at(i));

        if (server_fits(app.server, side->written.language, side->path, side->editor.buffer)) {
            return;
        }
    }

    server_close(app.server);
    app.server = NULL;
}

static void use_language(FileLanguage written) {
    bool same = written.language == app.left.written.language;
    app.left.written = written;

    if (!app.left.syntax || !same) {
        open_syntax();
    }

    if (server_exists(app.left.written.language, app.left.path, app.left.editor.buffer)) {
        app.server = server_open(app.server, app.left.written.language, app.left.path, app.left.editor.buffer);
    } else {
        server_rest(app.server);
    }

    close_unneeded_server();
    share_project();
}

void show_language(void) {
    // Without a workspace, nothing tells about changes.
    if (!workspace_folder()) {
        project_changed(NULL);
    }

    use_language(language_in(app.left.path, app.left.editor.buffer, NULL));
}

void open_language(void) {
    syntax_close(app.left.syntax);
    app.left.syntax = NULL;
    show_language();
}

void update_language(void) {
    FileLanguage written = language_in(app.left.path, app.left.editor.buffer, &app.left.written);

    if (written.language != app.left.written.language) {
        use_language(written);
        return;
    }

    bool share = written.project && !app.left.written.project;
    app.left.written = written;

    if (share) {
        share_project();
    }

    syntax_update(app.left.syntax, app.left.editor.buffer);
    server_update(app.server, app.left.editor.buffer);
}

void headers_known(void) {
    for (size_t i = 0; i < tab_count(); i++) {
        references_headers_known(tab_at(i)->references);
    }

    if (app.left.path) {
        const Language *before = app.left.written.language;
        use_language(language_in(app.left.path, app.left.editor.buffer, NULL));

        // The server has forgotten what it was asked about the text in the other language.
        if (app.left.written.language != before) {
            clear_uses();
            update_uses();
        }
    }

    platform_redraw();
}

void language_installed(void) {
    if (!app.left.syntax) {
        open_syntax();
        platform_redraw();
    }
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
    if (platform_is_folder(path)) {
        change_workspace(path);
        return;
    }

    char error[ERROR_LIMIT];

    // A path that doesn't exist yet becomes a new document that saves there.
    if (!tab_of(path) && !exists(platform_stamp(path))) {
        add_tab();
        set_document(NULL, 0, duplicate(path), (FileStamp){0}, false);
    } else if (!open_file(path, error)) {
        tell_unopened(path, error);
    }
}

void new_document(void) {
    add_tab();
    set_document(NULL, 0, NULL, (FileStamp){0}, false);
}

void show_newer(LoadedFile file) {
    double scroll_y = app.left.view.scroll_y;
    size_t line = buffer_line_at(app.left.editor.buffer, app.left.editor.selections[0].head);
    set_document(file.bytes, file.length, duplicate(app.left.path), file.stamp, file.byte_order_mark);
    size_t last = buffer_line_count(app.left.editor.buffer) - 1;
    size_t head = buffer_line_start(app.left.editor.buffer, line < last ? line : last);
    editor_select(&app.left.editor, head, head);
    scroll_by(&app.left.view, &app.left.editor, 0, scroll_y);
}

void reload_if_changed(void) {
    Tab *tab = current_tab();

    if (!app.left.path || tab->save || is_modified(tab)) {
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
