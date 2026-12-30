static void module_details(Json *json) {
    json_open(json, "notices", '[');

    for (size_t i = 0; i < notice.failure_count; i++) {
        const Failure *failure = &notice.failures[i];
        size_t size = strlen(failure->name) + strlen(failure->problem) + sizeof ": ";
        char *text = allocate(size);
        snprintf(text, size, "%s: %s", failure->name, failure->problem);
        json_text(json, NULL, text);
        free(text);
    }

    json_close(json, ']');
}
