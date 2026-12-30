static void module_details(Json *json) {
    json_open(json, "marks", '{');
    json_text(json, "path", marks.path);
    json_flag(json, "ready", marks.ready);
    json_flag(json, "in_last_commit", marks.committed.text);
    json_open(json, "changes", '[');

    for (size_t i = 0; i < marks.count; i++) {
        json_open(json, NULL, '{');
        json_number(json, "line", (double)marks.list[i].start + 1);
        json_number(json, "lines", (double)marks.list[i].count);
        json_number(json, "old_line", (double)marks.list[i].old_start + 1);
        json_number(json, "old_lines", (double)marks.list[i].old_count);
        json_close(json, '}');
    }

    json_close(json, ']');
    json_close(json, '}');
}
