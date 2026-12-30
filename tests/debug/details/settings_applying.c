static void module_details(Json *json) {
    json_open(json, "settings", '{');
    json_text(json, "path", own.path);

    for (SettingId id = 0; id < SETTING_COUNT; id++) {
        const Setting *setting = setting_at(id);
        double value = own.working.values[id];

        if (setting->kind == SETTING_CHOICE) {
            json_text(json, setting->name, setting->choices[(int)value]);
        } else {
            json_number(json, setting->name, value);
        }
    }

    json_close(json, '}');
}
