#pragma once

#include "editor/text/buffer.h"

#include <stdint.h>

typedef enum {
    MODIFIER_SHIFT = 1,
    MODIFIER_CONTROL = 2,
    MODIFIER_OPTION = 4,
    MODIFIER_COMMAND = 8,
} Modifier;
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
    KEY_F8,
    KEY_F12,
} Key;
typedef struct {
    float cell_width;
    float line_height;
} FontSize;
FontSize platform_font(float points, float scale);
void platform_redraw(void);
// Of the workspace, or of the file if none is open. NULL is a file without a name.
void platform_title(const char *path, bool modified);
typedef enum {
    APPEARANCE_SYSTEM,
    APPEARANCE_LIGHT,
    APPEARANCE_DARK,
} Appearance;
// Of everything, also what the system draws. Swan hears about it through app_set_dark.
void platform_appearance(Appearance appearance);
void platform_show_start(void);
void platform_hide_start(void);
// The caller frees it. NULL if the clipboard has no text.
char *platform_paste(size_t *length);
void platform_copy(const char *text, size_t length);
// Only Swan knows whether they were cut, not other programs. Without any paths it empties the clipboard.
void platform_copy_files(const char *const *paths, size_t count, bool cut);
bool platform_has_files(void);
// The caller frees each path and the list. NULL if the clipboard has none.
char **platform_paste_files(size_t *count, bool *cut);
// These two block until the user has answered. The folder may be NULL. The caller frees the path, which is NULL if the
// user cancelled. This one is for a file or a folder.
char *platform_choose_open(const char *folder);
char *platform_choose_save(const char *folder, const char *suggested);
// Blocks until the user has answered, and returns the index of the button.
int platform_ask(const char *title, const char *detail, const char *const *buttons, int count);
typedef struct {
    int64_t file;
    int64_t size;
    int64_t modified;
    bool shared; // It has other names, and those have the same text.
} FileStamp;
#define ERROR_LIMIT 256
// All zero if the file isn't there or if Swan can't tell. platform_is_missing knows the difference.
FileStamp platform_stamp(const char *path);
// False as well if Swan can't tell, such as in a folder that it may not enter.
bool platform_is_missing(const char *path);
bool platform_is_folder(const char *path);
bool platform_is_link(const char *path);
// An owned path with links resolved, or NULL if it cannot be resolved.
char *platform_resolve(const char *path);
// Returns the path as Git writes it, with an accent as part of its letter. On the disk it can be a character of its
// own. The caller frees it.
char *platform_compose(const char *path);
typedef struct {
    char *name;
    bool folder; // A link to one is one too.
    int64_t file; // As in its FileStamp.
    bool link;
} FolderEntry;
// In any order. The caller frees each name and the list.
bool platform_list(const char *path, FolderEntry **entries, size_t *count, char error[ERROR_LIMIT]);
// The caller frees the bytes.
bool platform_read(const char *path, char **bytes, size_t *length, FileStamp *stamp, char error[ERROR_LIMIT]);
typedef enum {
    WRITE_DOCUMENT,
    // It can end up half written, so the text has to be safe somewhere else first.
    WRITE_SHARED,
    WRITE_RECOVERY,
    WRITE_COPY, // A recovery file that survives a power cut.
} WriteKind;
// The stamp is also set if it fails after the file may have changed.
bool platform_write(const char *path, WriteKind kind, const char *prefix, size_t prefix_length, const Buffer *text,
                    FileStamp *stamp, char error[ERROR_LIMIT]);
void platform_delete(const char *path);
// The path belongs to this run until Swan quits. The caller frees it. NULL if there is no place for it.
char *platform_recovery_new(void);
// Returns another file of an earlier run each time, which then belongs to this run. The caller frees the path. NULL
// once there are no more.
char *platform_recovery_orphan(void);
// The caller frees each of these. NULL if there is no such place.
char *platform_config_folder(void);
char *platform_data_folder(void);
// Makes a new folder each time.
char *platform_temporary_folder(void);
// Deletes everything in the folder that has a name from platform_temporary_folder and was made by a Swan that is gone.
// NULL is the place where those folders are. It can take long, so call it in the background.
void platform_delete_leftovers(const char *folder);
// It stays empty, because nobody can write to it.
const char *platform_empty_folder(void);
// The caller frees the path.
char *platform_resource(const char *name);
// For a part of Swan that is missing or broken.
_Noreturn void platform_broken(const char *path, const char *problem);
bool platform_make_folder(const char *path);
void platform_delete_folder(const char *path);
// Replaces a file or an empty folder at the new path, but fails if that folder has something in it.
bool platform_move(const char *from, const char *to);
// These four fail if the path is taken.
bool platform_new_file(const char *path, char error[ERROR_LIMIT]);
bool platform_new_folder(const char *path, char error[ERROR_LIMIT]);
bool platform_rename(const char *from, const char *to, char error[ERROR_LIMIT]);
// Blocks, so call it in the background. Copies a link as a link. A copy that fails leaves nothing behind.
bool platform_duplicate(const char *from, const char *to, char error[ERROR_LIMIT]);
// Copies only the bytes and the time, in a way that nothing that watches the file notices. Also returns true, without a
// copy, if the file isn't there.
bool platform_copy_file(const char *from, const char *to);
// The caller frees `where`, from which platform_rename can bring it back. It is only set if this returns true.
bool platform_trash(const char *path, char **where, char error[ERROR_LIMIT]);
// Blocks, so call it in the background. Deletes a link, not what it leads to.
bool platform_erase(const char *path, char error[ERROR_LIMIT]);
// Blocks until the program is done, so call it in the background. Before the program there can be settings for Git,
// such as “GIT_DIR=folder”.
bool platform_run(const char *const *arguments);
// Blocks too. The caller frees the output. Returns what the program exits with, or -1 without output if it couldn't run
// to its end.
int platform_filter(const char *const *arguments, const char *input, size_t length, char **output,
                    size_t *output_length);
// Takes a name to look for in the PATH, or a path. Blocks for git, so call it in the background then.
bool platform_has_program(const char *name);
// Finds the programs that the user has in a terminal too, because an app doesn't get the PATH of their shell. Calls
// back on the main thread once, which can be before this returns.
void platform_find_programs(void (*found)(void));
// The system and processor, as languages.toml has them.
const char *platform_name(void);
typedef struct PlatformProcess PlatformProcess;
// Returns NULL if the program can't start. Calls back on the main thread, and never after platform_stop. Once it has
// called `ended`, the process is freed.
PlatformProcess *platform_start(const char *const *arguments, const char *folder,
                                void (*output)(void *context, const char *bytes, size_t length),
                                void (*ended)(void *context), void *context);
// Takes the bytes, and doesn't wait for the program to read them.
void platform_send(PlatformProcess *process, char *bytes, size_t length);
// Frees the process. The program can still read what was sent, but is killed if it doesn't stop by itself soon after.
void platform_stop(PlatformProcess *process);
typedef struct PlatformWatch PlatformWatch;
// Reports the folder that has the change directly in it, or a folder further up if the system lost count. Changes
// behind links aren't noticed. Calls back on the main thread, and never after platform_unwatch, which the callback
// may not call itself. Returns NULL if it can't watch.
PlatformWatch *platform_watch(const char *folder, void (*changed)(void *context, const char *path), void *context);
void platform_unwatch(PlatformWatch *watch);
typedef void (*PlatformFunction)(void);
// The library stays loaded until Swan quits. NULL with an error if it can't be loaded.
PlatformFunction platform_load(const char *path, const char *function, char error[ERROR_LIMIT]);
// Calls `done` on the main thread.
void platform_background(void (*work)(void *), void (*done)(void *), void *context);
// Runs the work on several threads at once, and blocks until all of it is done.
void platform_each(void (*work)(void *context, size_t index), void *context, size_t count);
// Calls back on the main thread.
void platform_after(double seconds, void (*callback)(void *), void *context);
double platform_time(void);
void platform_quit(void);
