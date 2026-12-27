#include "dragging.h"

#include "changing.h"
#include "editor/text/allocate.h"
#include "platform/platform.h"
#include "sidebar.h"
#include "sides.h"
#include "view/file_list.h"
#include "view/words.h"

#include <math.h>
#include <string.h>

#define REACH 4.0f
#define EDGE_ROWS 1.5f
#define SCROLL_ROWS 0.2f
#define OPEN_SECONDS 0.7

static struct {
    char *pressed;
    float start_x;
    float start_y;
    float x;
    float y;
    bool moving;
    char *folder; // Under the mouse, or NULL.
    double since;
    bool fits;
} drag;

void press_file(const char *path, float x, float y) {
    cancel_files();
    drag.pressed = duplicate(path);
    drag.start_x = x;
    drag.start_y = y;
}

// Whether any of them would move.
static bool would_move(const char *folder) {
    size_t count;
    char **paths = selected_paths(&count);
    bool moves = false;
    bool into_itself = false;

    for (size_t i = 0; i < count; i++) {
        char *own = folder_of(paths[i]);
        moves |= strcmp(own, folder) != 0;
        into_itself |= rest_of_path(paths[i], folder) != NULL;
        free(own);
    }

    free_paths(paths, count);

    return moves && !into_itself;
}

static void look_under(void) {
    char *folder = folder_at(drag.x, drag.y);

    if (!folder || !drag.folder || strcmp(folder, drag.folder) != 0) {
        drag.since = platform_time();
    }

    free(drag.folder);
    drag.folder = folder;
    drag.fits = folder && would_move(folder);
}

void drag_files(float x, float y) {
    if (!drag.pressed) {
        return;
    }

    drag.x = x;
    drag.y = y;

    if (!drag.moving) {
        if (hypotf(x - drag.start_x, y - drag.start_y) < REACH) {
            return;
        }

        drag.moving = true;
        select_for_drag(drag.pressed);
    }

    look_under();
    platform_redraw();
}

bool keep_dragging_files(void) {
    if (!drag.moving) {
        return false;
    }

    float row = file_row_height(&app.left.view);

    if (over_sidebar(drag.x, drag.y) && drag.y < EDGE_ROWS * row) {
        scroll_sidebar(-SCROLL_ROWS * row);
    } else if (over_sidebar(drag.x, drag.y) && drag.y > app.height - EDGE_ROWS * row) {
        scroll_sidebar(SCROLL_ROWS * row);
    }

    look_under();

    if (drag.fits && platform_time() - drag.since > OPEN_SECONDS) {
        open_folder(drag.folder);
    }

    return true;
}

bool cancel_files(void) {
    bool moving = drag.moving;
    free(drag.pressed);
    free(drag.folder);
    memset(&drag, 0, sizeof drag);

    if (moving) {
        platform_redraw();
    }

    return moving;
}

void release_files(void) {
    if (!drag.pressed) {
        return;
    }

    char *pressed = duplicate(drag.pressed);
    char *folder = drag.fits ? duplicate(drag.folder) : NULL;

    // It ends first, as a question can come up.
    if (!cancel_files()) {
        click_file(pressed);
    } else if (folder) {
        size_t count;
        char **paths = selected_paths(&count);
        move_files(paths, count, folder);
        free_paths(paths, count);
    }

    free(pressed);
    free(folder);
}

const char *drop_folder(void) {
    return drag.moving && drag.fits ? drag.folder : NULL;
}

void draw_dragged_files(Frame *frame, const Theme *theme) {
    static const float beside = 14;
    static const float side = 8;

    if (!drag.moving) {
        return;
    }

    size_t count;
    char **paths = selected_paths(&count);
    const View *view = &app.left.view;
    char counted[32];
    snprintf(counted, sizeof counted, "%zu items", count);
    const char *name = count == 1 ? name_of(paths[0]) : counted;
    size_t columns = count_columns(name, 40);
    float x = view_snap(view, (double)(drag.x + beside));
    float y = view_snap(view, (double)drag.y);
    float width = ceilf((float)columns * view->font.cell_width) + 2 * side;
    frame_rectangle(frame, x - 1, y - 1, width + 2, file_row_height(view) + 2, theme->border);
    frame_rectangle(frame, x, y, width, file_row_height(view), theme->raised);
    draw_words(frame, view, x + side, y + 2, name, columns, theme->text);
    free_paths(paths, count);
}
