#pragma once

#include "generated/settings.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    SETTING_NUMBER,
    SETTING_CHOICE,
} SettingKind;
typedef struct {
    const char *name;
    const char *wanted; // Completes "has to be …" in a message.
    size_t place; // The offset in Settings.
    size_t size;
    SettingKind kind;
    double least;
    double most;
    double initial; // 0 unless it is a number.
    const char *const *choices; // Ends with NULL. The value of the setting is an index.
} Setting;
Settings settings_default(void);
// Reports every problem. A setting with a wrong value stays as it is, and one that isn't in the text gets its default.
// Returns false and changes nothing if the text isn't TOML.
bool settings_read(const char *text, size_t length, Settings *settings, void (*report)(const char *problem));
typedef struct {
    size_t start;
    size_t end;
    char text[64];
} SettingEdit;
// The edit is empty if the number has that value already. Returns false if the text isn't TOML, or has something else
// in the number's place.
bool settings_edit(const char *text, size_t length, SettingId id, double value, SettingEdit *edit);
// The caller frees the bytes.
char *settings_edited(const char *text, size_t length, const SettingEdit *edit, size_t *new_length);
// The caller frees it.
char *settings_template(void);
