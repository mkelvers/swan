static void module_details(Json *json) {
    json_open(json, "visits", '[');

    for (size_t i = 0; i < definition.visit_count; i++) {
        json_open(json, NULL, '{');
        json_text(json, "path", definition.visits[i].path);
        json_number(json, "line", (double)definition.visits[i].position.line + 1);
        json_close(json, '}');
    }

    json_close(json, ']');
}
