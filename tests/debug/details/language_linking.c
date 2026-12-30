static void module_details(Json *json) {
    json_text(json, "link_to", pointed.pointing ? pointed.path : NULL);
}
