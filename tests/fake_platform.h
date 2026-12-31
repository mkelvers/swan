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
void fake_remove_folder_links(void);
// Another program writing into a file that is there.
void fake_rewrite(const char *path, const char *text);
void fake_file_bytes(const char *path, const char *bytes, size_t length);
const char *fake_contents(const char *path);
// The path of each file, or NULL if there is none at that place.
const char *fake_path(size_t index);
void fake_finish_work(void);
// Returns false if there is nothing in the background.
bool fake_finish_one(void);
// Only finishes what is in the background now, not what that starts.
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
    bool changes_fail;
    int trashed;
    bool writes_fail;
    const char *shared; // A file that has other names.
    int shared_writes;
    void (*before_shared)(void);
    bool shared_fails;
    bool copies_fail;
    double filter_seconds;
    double look_seconds; // How much later it is after each look at the clock.
    double show_seconds; // How long the main thread is busy before it shows what was done in the background.
    void (*before_shown)(void); // What happens between the next work in the background and showing it.
    bool busy; // Work in the background doesn’t get done.
    bool newest_first; // The order in which work in the background gets done.
    bool quit;
    bool (*may_quit)(void);
    int questions;
    void (*while_asking)(void);
    void (*while_choosing)(void); // Each time that a place to save is chosen.
    int (*answers)(const char *title, const char *detail, int count); // Instead of fake_answer.
    void (*while_reading)(void);
    void (*while_renaming)(void);
    char last_question[256];
    char last_detail[256];
    bool ignores_case; // The names of files, as most disks of a Mac do.
    const char *orphans[4];
    int recoveries;
    const char *folder; // One that is empty, unless files are in it.
    const char *unreadable; // A folder that can't be listed, or a file that can't be read.
    const char *locked; // A folder that can't be entered, so nobody can tell what is in it.
    char watched[256]; // Empty while nothing is watched, apart from the home folder.
    int lists;
    int stamps;
    int resolved;
    const char *ignored; // What Git ignores in the workspace, such as ./out.
    const char *status; // What Git says about the files that differ from the last commit, one on each line.
    const char *committed; // Every file in the last commit, or NULL if it has none.
    bool endings_converted; // Git makes "\n" of each "\r\n" in the files.
    const char *compared; // What Git says about the files that differ from a commit. Each has a line before its path.
    const char *fresh; // The files that Git doesn't have, one on each line.
    bool main_missing;
    const char *git_folder; // Only if it is outside the workspace.
    int filters;
    Appearance appearance;
    int appearances; // How often it was set.
    bool start_shown;
    int redraws;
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
