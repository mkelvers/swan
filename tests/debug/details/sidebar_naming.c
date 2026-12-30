static void module_details(Json *json) {
    if (!naming.open) {
        json_text(json, "naming", NULL);
        return;
    }

    size_t length = buffer_length(naming.field.buffer);
    char *text = allocate(length);
    buffer_read(naming.field.buffer, 0, length, text);
    json_open(json, "naming", '{');
    json_bytes(json, "text", text, length);
    json_text(json, "in", naming.in);
    json_text(json, "old", naming.old);
    json_flag(json, "folder", naming.folder);
    json_flag(json, "wrong", naming.wrong);
    json_close(json, '}');
    free(text);
}
