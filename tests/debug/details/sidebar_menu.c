static void module_details(Json *json) {
    json_open(json, "menu", '[');

    for (size_t i = 0; shown.open && i < shown.menu.count; i++) {
        json_open(json, NULL, '{');
        json_text(json, "name", shown.rows[i].name);
        json_flag(json, "enabled", shown.rows[i].enabled);
        json_flag(json, "selected", i == shown.menu.selected);
        json_close(json, '}');
    }

    json_close(json, ']');
}
