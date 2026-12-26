#include "previewing.h"

#include "definitions.h"
#include "editor/text/allocate.h"
#include "information.h"
#include "mouse.h"
#include "view/preview.h"
#include "view/scroll.h"

static Side previewed; // It has a path while it is open.

void start_previewing(void) {
    editor_open(&previewed.editor, NULL, 0);
}

bool has_preview(void) {
    return previewed.path;
}

void close_preview(void) {
    if (previewed.path) {
        unload_side(&previewed);
        platform_redraw();
    }
}

static Box preview_place(void) {
    const Side *preview = &previewed;
    float header = source_header_height(&preview->view);

    return (Box){preview->x, preview->y - header, preview->view.width, preview->view.height + header};
}

bool over_preview(float x, float y) {
    return previewed.path && inside(preview_place(), x, y);
}

bool over_preview_header(float x, float y) {
    return over_preview(x, y) && y < previewed.y;
}

void open_preview(const Side *side, size_t from, const char *path, Position position) {
    Side *preview = &previewed;
    char error[ERROR_LIMIT];
    close_popup();

    if (!load_side(preview, path, error)) {
        tell_unreadable(path, error);
        return;
    }

    Box anchor = view_character(&side->view, &side->editor, from);
    anchor.x += side->x;
    anchor.y += side->y;
    size_t offset = position_offset(preview->editor.buffer, position);
    size_t line = buffer_line_at(preview->editor.buffer, offset);
    editor_select(&preview->editor, offset, offset);

    View *view = &preview->view;
    *view = (View){.width = app.width, .height = app.height, .scale = side->view.scale, .font = side->view.font};
    Box box = preview_box(view, anchor, &preview->editor, line);
    float header = source_header_height(view);
    preview->x = box.x;
    preview->y = box.y + header;
    view->width = box.width;
    view->height = box.height - header;
    size_t first = preview_first_line(view, preview->editor.buffer, line);
    view->scroll_y = (double)first * (double)view->font.line_height;
    restart_scrolling();
    mark_word(side, from);
    mark_word(preview, offset);
}

void open_previewed(void) {
    char *path = duplicate(previewed.path);
    const Editor *editor = &previewed.editor;
    Position position = position_at(editor->buffer, editor->selections[0].head);
    close_preview();
    go_to_new(path, position);
    free(path);
}

void scroll_preview(float x, long rows) {
    View *view = &previewed.view;
    scroll_by(view, &previewed.editor, (double)x, (double)rows * (double)view->font.line_height);
    platform_redraw();
}

bool run_in_preview(Command command) {
    long page = (long)view_page(&previewed.view);

    switch (command) {
    case COMMAND_NEWLINE:
        open_previewed();
        return true;
    case COMMAND_CANCEL:
        close_preview();
        return true;
    case COMMAND_UP:
        scroll_preview(0, -1);
        return true;
    case COMMAND_DOWN:
        scroll_preview(0, 1);
        return true;
    case COMMAND_PAGE_UP:
        scroll_preview(0, -page);
        return true;
    case COMMAND_PAGE_DOWN:
        scroll_preview(0, page);
        return true;
    default:
        return false;
    }
}

void draw_open_preview(Frame *frame, const Theme *theme) {
    if (previewed.path) {
        Match marks[MARK_LIMIT];
        DrawOptions options = {.syntax = previewed.syntax, .marks = marks};
        options.mark_count = marks_on(&previewed, marks);
        draw_preview(frame, preview_place(), &previewed.view, &previewed.editor, theme, previewed.path, options);
    }
}

void stop_previewing(void) {
    syntax_close(previewed.syntax);
    editor_close(&previewed.editor);
    free(previewed.path);
    previewed = (Side){0};
}
