static void module_details(Json *json) {
    if (!panel.open) {
        json_text(json, "panel", NULL);
        return;
    }

    json_open(json, "panel", '{');
    json_open(json, "names", '[');

    for (size_t i = 0; i < panel.found_count; i++) {
        json_text(json, NULL, panel.found[i]->name);
    }

    json_close(json, ']');
    json_number(json, "selected", (double)panel.selected);
    json_close(json, '}');
}
