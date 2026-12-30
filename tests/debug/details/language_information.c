static void module_details(Json *json) {
    if (!has_popup()) {
        json_text(json, "popup", NULL);
        return;
    }

    json_open(json, "popup", '{');
    json_bytes(json, "text", popup.note.text, popup.note.length);
    json_number(json, "start", (double)popup.place.start);
    json_number(json, "end", (double)popup.place.end);
    json_flag(json, "of_mouse", popup.of_mouse);
    json_close(json, '}');
}
