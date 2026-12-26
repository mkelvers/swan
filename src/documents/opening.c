#include "opening.h"

#include "app.h"
#include "blinking.h"
#include "editor/text/allocate.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/suggesting.h"
#include "saving.h"
#include "searching.h"
#include "starting.h"
#include "view/scroll.h"
#include "workspace.h"

#include <string.h>

void tell(const char *title, const char *detail) {
    static const char *const buttons[] = {"OK"};
    platform_ask(title, detail, buttons, 1);
}

static void open_syntax(void) {
    syntax_close(app.left.syntax);
    app.left.syntax = syntax_open(app.left.path, app.left.editor.buffer);
}

void open_language(void) {
    open_syntax();
    app.server = server_open(app.server, app.left.path, app.left.editor.buffer);

    if (app.right.path && is_on_left(app.right.path)) {
        close_right();
    } else if (app.right.path) {
        server_show(app.server, app.right.path, app.right.editor.buffer);
    }
}

void language_installed(void) {
    if (!app.left.syntax) {
        open_syntax();
        platform_redraw();
    }

    if (app.right.path && !app.right.syntax) {
        app.right.syntax = syntax_open(app.right.path, app.right.editor.buffer);
        platform_redraw();
    }
}

void set_document(char *bytes, size_t length, char *path, FileStamp stamp, bool byte_order_mark) {
    leave_start();
    clear_marks();
    close_suggestions();
    editor_close(&app.left.editor);
    editor_open(&app.left.editor, bytes, length);

    if (!path || !app.left.path || strcmp(path, app.left.path) != 0) {
        forget_visits(true);
    }

    free(app.left.path);
    app.left.path = path;
    open_language();
    app.left.stamp = stamp;
    set_saved(byte_order_mark);
    app.left.view.scroll_x = 0;
    app.left.view.scroll_y = 0;
    app.left.view.widest = 0;
    close_popup();
    set_typing(false);
    find_starts_at(0);
    platform_title(app.left.path, false);
    restart_blink();
    platform_redraw();
}

void app_open(const char *path) {
    if (!may_discard(false)) {
        return;
    }

    if (platform_is_folder(path)) {
        open_workspace(path);
        show_start();
        return;
    }

    // A path that doesn't exist yet becomes a new document that saves there.
    LoadedFile file = {0};
    char error[ERROR_LIMIT];

    if (exists(platform_stamp(path)) && !document_load(path, &file, error)) {
        char title[ERROR_LIMIT];
        snprintf(title, sizeof title, "Couldn’t open “%.150s”", name_of(path));
        tell(title, error);
        return;
    }

    focus_side(&app.left);
    set_document(file.bytes, file.length, duplicate(path), file.stamp, file.byte_order_mark);
}

void new_document(void) {
    if (may_discard(false)) {
        focus_side(&app.left);
        set_document(NULL, 0, NULL, (FileStamp){0}, false);
    }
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
    if (!app.left.path || is_saving() || is_modified()) {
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
