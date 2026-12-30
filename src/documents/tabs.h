#pragma once

#include "document.h"
#include "listing.h"
#include "old_lines.h"
#include "recovery.h"
#include "sides.h"

typedef struct {
    uint64_t id;
    Side side; // Only while another tab is current. The current one is on the left side of the window.
    Listing *listing; // NULL if it is a file.
    OldLines *old_lines; // NULL if no change is open.
    uint64_t saved; // The revision that the file has.
    bool half_written; // The file, because a save stopped in the middle.
    bool byte_order_mark;
    SaveJob *save; // NULL unless it is being saved.
    bool save_again;
    bool save_again_as;
    RecoveryJob *recovery; // NULL unless its recovery file is being written.
    char *recovery_path;
    bool recovery_on_disk;
    uint64_t recovery_revision;
    bool recovery_moved; // The file has another path than the one that is being written.
    int64_t file; // As in its FileStamp. Only for tab_of.
    uint64_t asked_in;
} Tab;
size_t tab_count(void);
Tab *tab_at(size_t index);
// NULL if no file is open.
Tab *current_tab(void);
// NULL if the current tab is a file, or if there is none.
Listing *current_listing(void);
// NULL if it was closed.
Tab *tab_with(uint64_t id);
// The one that has the file, or NULL.
Tab *tab_of(const char *path);
// While it is on, tab_of asks the disk only once which file each tab has, so nothing else may run on the main thread.
// Returns whether it was on.
bool keep_stamps(bool keep);
Side *side_of(Tab *tab);
const char *display_name(Tab *tab);
bool is_modified(Tab *tab);
// Adds an empty one after the current one, and goes to it.
void add_tab(void);
void show_tab(Tab *tab);
void move_current_tab(size_t index);
// Neither asks about unsaved changes.
void remove_tab(Tab *tab);
void remove_all_tabs(void);
void stop_tabs(void);
