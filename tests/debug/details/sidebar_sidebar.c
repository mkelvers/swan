static const char *path_shown(const char *path) {
    const char *rest = workspace_folder() ? rest_of_path(workspace_folder(), path) : NULL;

    return rest && *rest ? rest + 1 : path;
}

static void module_details(Json *json) {
    static const char *const states[] = {
        [GIT_SAME] = "same", [GIT_NEW] = "new", [GIT_CHANGED] = "changed", [GIT_CONFLICT] = "conflict"};
    json_open(json, "rows", '[');

    for (size_t i = 0; i < sidebar.tree.count; i++) {
        const TreeRow *row = &sidebar.tree.rows[i];
        json_open(json, NULL, '{');
        json_text(json, "path", path_shown(row->path));
        json_flag(json, "folder", row->folder);
        json_flag(json, "open", row->open);
        json_number(json, "depth", (double)row->depth);
        json_text(json, "git", states[row->state]);
        json_flag(json, "ignored", row->ignored);
        json_flag(json, "selected", row->selected);
        json_close(json, '}');
    }

    json_close(json, ']');
}

bool row_place(const char *path, float *y, float *top, float *bottom) {
    for (size_t i = 0; i < sidebar.tree.count; i++) {
        if (strcmp(path_shown(sidebar.tree.rows[i].path), path) == 0) {
            size_t place = i + (has_new_name() && i >= name_row());
            *y = (float)row_top(place) + file_row_height(&app.left.view) / 2;
            *top = list_box().y;
            *bottom = list_box().y + list_box().height;
            return true;
        }
    }

    return false;
}
