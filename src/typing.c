#include "typing.h"

#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "documents/recovering.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "editor/pairs.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/references.h"
#include "language/suggesting.h"
#include "language/uses.h"
#include "searching.h"
#include "sidebar/menu.h"
#include "sidebar/naming.h"
#include "sidebar/sidebar.h"
#include "view/scroll.h"

static char *input_text;

void refresh(uint64_t revision_before) {
    if (app.left.editor.revision != revision_before) {
        set_typing(true);
        syntax_update(app.left.syntax, app.left.editor.buffer);
        server_update(app.server, app.left.editor.buffer);
        update_title();
        find_starts_at(selection_start(&app.left.editor.selections[0]));
        Tab *tab = current_tab();

        if (tab && is_modified(tab)) {
            schedule_recovery();
        } else if (tab) {
            drop_recovery(tab);
        }
    }

    update_uses();
    restart_blink();
    platform_redraw();
}

void app_text(const char *text, size_t length, size_t start, size_t end) {
    forget_reference_list();

    if (has_panel()) {
        type_in_panel(text, length, start, end);
        return;
    }

    if (has_menu()) {
        return;
    }

    if (is_naming()) {
        type_in_name(text, length, start, end);
        return;
    }

    leave_rows();

    if (!current_tab()) {
        return;
    }

    Editor *editor = focused();

    if (editor->read_only) {
        return;
    }

    leave_link();
    uint64_t before = app.left.editor.revision;
    uint64_t field_before = find_field()->revision;
    bool composed = editor->composition.length > 0;
    close_popup();
    editor_compose(editor, "", 0, 0);

    if (start != NO_REPLACEMENT) {
        editor_select(editor, start, end);
        editor_insert(editor, text, length, EDIT_OTHER);
    } else if (composed || editor == find_field()) {
        editor_insert(editor, text, length, EDIT_TYPE);
    } else {
        bool opens = length == 1 && pairs_closing(text[0]);
        bool may_add = !opens || syntax_may_pair(app.left.syntax, editor->selections[0].head, text[0]);
        pairs_type(editor, text, length, may_add);
    }

    if (editor == find_field()) {
        if (editor->revision != field_before) {
            update_find();
        }
    } else {
        scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_NEAREST);
    }

    refresh(before);

    if (editor == find_field() || start != NO_REPLACEMENT) {
        close_suggestions();
    } else {
        suggest_after_typing(text, length);
    }
}

void app_compose(const char *text, size_t length, size_t cursor) {
    forget_reference_list();

    if (has_panel()) {
        compose_in_panel(text, length, cursor);
        return;
    }

    if (has_menu()) {
        return;
    }

    if (is_naming()) {
        compose_in_name(text, length, cursor);
        return;
    }

    leave_rows();

    if (!current_tab()) {
        return;
    }

    leave_link();
    uint64_t before = app.left.editor.revision;
    close_popup();
    close_suggestions();
    editor_compose(focused(), text, length, cursor);

    if (focused() == &app.left.editor) {
        scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_NEAREST);
    }

    refresh(before);
}

InputContext app_input_context(void) {
    enum { BEFORE = 512, LIMIT = 4096 };
    const Editor *editor = focused();
    const Buffer *buffer = editor->buffer;
    size_t start = selection_start(&editor->selections[0]);
    size_t end = selection_end(&editor->selections[0]);
    size_t line_start = buffer_line_start(buffer, buffer_line_at(buffer, start));
    size_t base = line_start;

    if (start - line_start > BEFORE) {
        size_t column = walk_previous(buffer, start - BEFORE);
        base = column > line_start ? column : line_start;
    }

    free(input_text);
    input_text = allocate(LIMIT);
    size_t length = buffer_read(buffer, base, LIMIT, input_text);
    size_t selected = end - base < length ? end - base : length;

    return (InputContext){input_text, length, start - base, selected, base, &editor->composition};
}

Box app_cursor_box(void) {
    if (has_panel()) {
        return panel_cursor();
    }

    if (is_naming()) {
        return name_cursor();
    }

    Box cursor = in_find_field() ? find_cursor() : view_cursor(&app.left.view, &app.left.editor);
    cursor.x += app.left.x;
    cursor.y += app.left.y;

    return cursor;
}

void stop_typing(void) {
    free(input_text);
    input_text = NULL;
}
