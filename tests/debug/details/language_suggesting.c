static void module_details(Json *json) {
    size_t count;
    bool incomplete;
    const Suggestion *all = app.server ? server_suggestions(app.server, &count, &incomplete) : NULL;
    json_open(json, "suggestion_list", '{');
    json_flag(json, "visible", suggestions_visible());
    json_number(json, "count", (double)suggest.list.count);
    json_number(json, "selected", (double)suggest.list.selected);
    json_open(json, "labels", '[');

    for (size_t i = suggest.list.top; all && i < suggest.list.count && i < suggest.list.top + 20; i++) {
        json_text(json, NULL, all[suggest.list.shown[i]].label);
    }

    json_close(json, ']');
    json_close(json, '}');
}
