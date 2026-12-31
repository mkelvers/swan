#include "generated/settings_table.h"

static void module_details(Json *json) {
    json_open(json, "settings", '{');
    json_text(json, "path", own.path);

    for (SettingId id = 0; id < SETTING_COUNT; id++) {
        const Setting *setting = &settings_table[id];
        const char *place = (const char *)&own.shown + setting->place;

        if (setting->kind == SETTING_CHOICE) {
            int choice;
            memcpy(&choice, place, sizeof choice);
            json_text(json, setting->name, setting->choices[choice]);
        } else if (setting->kind == SETTING_TEXT) {
            json_text(json, setting->name, place);
        } else {
            float number;
            memcpy(&number, place, sizeof number);
            json_number(json, setting->name, number);
        }
    }

    json_close(json, '}');
}
