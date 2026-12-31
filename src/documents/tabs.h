#pragma once

#include "document.h"
#include "listing.h"
#include "old_lines.h"
#include "recovery.h"
#include "sides.h"

typedef struct {
    uint64_t id;
    Side side; // Only while another tab is current. That of the current tab is app.left.
    Listing *listing; // NULL if it is a file.
    OldLines *old_lines;
    uint64_t saved;
    bool half_written;
    bool byte_order_mark;
    SaveJob *save;
    bool save_again;
    bool save_again_as;
    bool save_waits; // Until its old file is deleted.
    bool closes; // Once it is saved.
    RecoveryJob *recovery;
    char *recovery_path;
    bool recovery_on_disk;
    uint64_t recovery_revision;
    bool recovery_moved;
    int64_t file; // Only for tab_of.
    uint64_t asked_in;
} Tab;
size_t tab_count(void);
Tab *tab_at(size_t index);
// NULL if no tab is open.
Tab *current_tab(void);
// NULL if the current tab is a file, or if there is no tab.
Listing *current_listing(void);
// NULL if it was closed.
Tab *tab_with(uint64_t id);
// NULL if no tab has the file.
Tab *tab_of(const char *path);
// While it is on, tab_of asks the disk only once which file each tab has, so nothing else may run on the main thread.
// Returns whether it was on.
bool keep_stamps(bool keep);
Side *side_of(Tab *tab);
const char *display_name(Tab *tab);
bool is_modified(Tab *tab);
// Also while the save waits.
bool is_being_saved(const Tab *tab);
void add_tab(void);
void show_tab(Tab *tab);
void move_current_tab(size_t index);
// These two don't ask about unsaved changes.
void remove_tab(Tab *tab);
void remove_all_tabs(void);
void stop_tabs(void);
