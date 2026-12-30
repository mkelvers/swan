static void add_batches(Json *json, const char *name, const Batch *batch) {
    json_open(json, name, '[');

    for (; batch; batch = batch->next) {
        for (size_t i = 0; i < batch->count; i++) {
            json_open(json, NULL, '{');
            json_text(json, "from", batch->changes[i].before);
            json_text(json, "to", batch->changes[i].after);
            json_close(json, '}');
        }
    }

    json_close(json, ']');
}

static void module_details(Json *json) {
    json_open(json, "file_changes", '{');
    add_batches(json, "done", history.done);
    add_batches(json, "undone", history.undone);
    json_close(json, '}');
}
