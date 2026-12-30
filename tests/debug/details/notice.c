static void module_details(Json *json) {
    json_open(json, "notices", '[');

    for (size_t i = 0; i < notice.failure_count; i++) {
        json_text(json, NULL, notice.failures[i]);
    }

    json_close(json, ']');
}
