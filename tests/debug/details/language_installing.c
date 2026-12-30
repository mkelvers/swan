static void module_details(Json *json) {
    json_open(json, "installing", '[');

    for (size_t i = 0; i < installing.count; i++) {
        json_open(json, NULL, '{');
        json_text(json, "name", installing.steps[i].source.name);
        json_flag(json, "current", i == installing.current);
        json_flag(json, "server", installing.steps[i].server);
        json_close(json, '}');
    }

    json_close(json, ']');
}
