#pragma once

#include "text/buffer.h"

#include <stdint.h>

// Everything the editor needs from the operating system. Each system implements
// this once, in its own folder, and drives the editor through app.h.

typedef enum {
    MODIFIER_SHIFT = 1,
    MODIFIER_CONTROL = 2,
    MODIFIER_OPTION = 4,
    MODIFIER_COMMAND = 8,
} Modifier;

// Printable keys are their lowercase code point. The rest start past Unicode.
typedef enum {
    KEY_LEFT = 0x110000,
    KEY_RIGHT,
    KEY_UP,
    KEY_DOWN,
    KEY_HOME,
    KEY_END,
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_BACKSPACE,
    KEY_DELETE,
    KEY_ENTER,
    KEY_TAB,
    KEY_ESCAPE,
} Key;

typedef struct {
    float cell_width;
    float line_height;
} FontSize;

// Loads the editor font and returns the size of one character cell in points.
// `scale` is how many pixels a point has.
FontSize platform_font(float points, float scale);

// Asks for app_draw() to be called soon. Repeated calls become one draw.
void platform_redraw(void);

// `path` is NULL for a document that was never saved.
void platform_title(const char *path, bool modified);

// The caller frees the result. NULL means there is no text to paste.
char *platform_paste(size_t *length);
void platform_copy(const char *text, size_t length);

// These wait for an answer. The caller frees the path; NULL means cancelled.
char *platform_choose_open(void);
char *platform_choose_save(const char *suggested);

// Shows up to three buttons, most likely first, and returns the one pressed.
int platform_ask(const char *title, const char *detail, const char *const *buttons, int count);

// Identifies one version of a file on disk. All zero means there is no file.
typedef struct {
    int64_t file;
    int64_t size;
    int64_t modified;
} FileStamp;

#define ERROR_LIMIT 256

FileStamp platform_stamp(const char *path);

// The caller frees `bytes`. On failure `error` says why in plain words.
bool platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]);

typedef enum {
    WRITE_DOCUMENT, // Reaches the disk before returning and keeps permissions.
    WRITE_RECOVERY, // Readable only by the user. Favours speed over a power cut.
} WriteKind;

// Writes `prefix` followed by `text`. The file at `path` is always either the old
// version or the complete new one, whatever happens. Safe on any thread.
bool platform_write(const char *path, WriteKind kind, const char *prefix, size_t prefix_length, const Buffer *text,
                    FileStamp *stamp, char error[ERROR_LIMIT]);

void platform_delete(const char *path);

// Where this run keeps its unsaved work. NULL when no such place can be made.
const char *platform_recovery_path(void);

// Unsaved work left by a run that ended badly, or NULL. The caller frees it.
char *platform_recovery_orphan(void);

// Runs `work` on another thread and then `done` on the main one.
void platform_background(void (*work)(void *), void (*done)(void *), void *context);

// Runs `callback` once on the main thread after a delay.
void platform_after(double seconds, void (*callback)(void *), void *context);

// Seconds since some fixed point. Never goes backwards.
double platform_time(void);

void platform_quit(void);
