#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    SETTING_FONT_SIZE,
    SETTING_THEME,
    SETTING_COUNT,
} SettingId;
typedef enum {
    SETTING_NUMBER,
    SETTING_CHOICE,
} SettingKind;
typedef struct {
    const char *name;
    const char *comment; // For a new file.
    SettingKind kind;
    double least;
    double most;
    const char *choices[4]; // Ends with a NULL. The value is the index of one.
    double initial;
} Setting;
typedef struct {
    double values[SETTING_COUNT];
} Settings;
const Setting *setting_at(SettingId id);
Settings settings_default(void);
// Reports every problem. If there is one, it returns false and leaves the settings alone.
bool settings_read(const char *text, size_t length, Settings *settings, void (*report)(const char *problem));
typedef struct {
    size_t start;
    size_t end;
    char text[64];
} SettingEdit;
// Finds what to replace to give a number another value. If it has that value already, that is nothing with nothing.
// Returns false if the text isn't TOML, or has something else in the number's place.
bool settings_edit(const char *text, size_t length, SettingId id, double value, SettingEdit *edit);
// Owned bytes.
char *settings_edited(const char *text, size_t length, const SettingEdit *edit, size_t *new_length);
// The text of a new file, which the caller frees.
char *settings_template(void);
