#pragma once

#include "platform/platform.h"

enum { FILE_LIMIT = 512 };

void fake_reset(void);
// A path that ends with a slash is an empty folder.
void fake_file(const char *path, const char *text);
// `path` becomes another path to `target`.
void fake_link(const char *path, const char *target);
// `target` can be the folder that `path` is in.
void fake_folder_link(const char *path, const char *target);
void fake_file_bytes(const char *path, const char *bytes, size_t length);
const char *fake_contents(const char *path);
void fake_finish_work(void);
// Returns false if there is nothing in the background.
bool fake_finish_one(void);
// Leaves out what these lead to.
void fake_finish_begun(void);
void fake_wait(double seconds);
void fake_answer(int button);
void fake_forget_answers(void);
void fake_choose(const char *path);
// These return NULL or false if there is no program.
char *fake_program_read(size_t *length);
bool fake_program_write(const char *bytes, size_t length);
bool fake_program_end(void);
// As the system does when something directly in the folder changes.
void fake_change(const char *folder);
typedef struct {
    char title[1200];
    bool modified;
    char clipboard[4096];
    size_t clipboard_length;
    char pasted[FILE_LIMIT][256];
    size_t pasted_count;
    bool pasted_cut;
    bool changes_fail; // Nothing can be made, moved or deleted.
    int trashed;
    bool writes_fail;
    double filter_seconds;
    double look_seconds; // Added to the time after each look at the clock.
    double show_seconds; // The main thread is busy for this long before it shows what was done in the background.
    bool busy; // Nothing in the background gets done.
    bool quit;
    int questions;
    void (*while_asking)(void);
    char last_question[256];
    char last_detail[256];
    const char *orphans[4]; // Work that an earlier run left behind.
    int recoveries;
    const char *folder; // One that is empty, unless files are in it.
    const char *unreadable; // A folder that can't be listed, or a file that can't be read.
    const char *locked; // A folder that can't be entered, so nobody can tell what is in it.
    char watched[256]; // Empty while nothing is watched, apart from the home folder.
    int lists;
    const char *ignored; // Such as ./out.
    const char *status; // As in `git status --porcelain=v2`, one on each line.
    const char *committed; // The text of every file in the last commit. NULL if the commit has no files.
    bool endings_converted;
    const char *compared; // As in `git diff --raw`, with a line before each path.
    const char *fresh; // One on each line.
    bool main_missing;
    const char *git_folder; // NULL if it is in the workspace.
    int filters;
    Appearance appearance;
    bool start_shown;
    char chosen_in[256];
    bool programs_missing;
    bool programs_unknown; // Until found_programs is called.
    void (*found_programs)(void);
    int runs;
    int programs_started;
    int programs_stopped;
    char program[256];
    char program_folder[256];
} FakeState;
extern FakeState fake;
