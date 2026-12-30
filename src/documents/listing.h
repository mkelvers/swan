#pragma once

#include "editor/commands.h"
#include "view/draw.h"

// A text of its own in a tab, put together from parts of several files. Its lines can lead to lines of files.
typedef struct Listing Listing;
typedef enum {
    LISTING_USES,
    LISTING_CHANGES,        // Since the last commit.
    LISTING_BRANCH_CHANGES, // Since the main branch.
} ListingKind;
typedef struct {
    size_t source; // NOWHERE if it leads to no file.
    size_t line;
    bool place; // Up and Down stop there.
} Target;
#define NOWHERE SIZE_MAX
// Making one can happen in the background, up to where it goes into a tab. Files are named as they are inside the
// folder, which can be NULL.
Listing *listing_new(ListingKind kind, const char *name, const char *folder);
void listing_free(Listing *list);
ListingKind listing_kind(const Listing *list);
const char *listing_name(const Listing *list);
const char *listing_folder(const Listing *list);
// It takes the text, which is NULL if nothing of the file is shown. The stamp is that of the file when the text was read,
// or zero if its text is another one. Returns the number of the source.
size_t listing_add_source(Listing *list, const char *path, Buffer *text, FileStamp stamp);
// Its words come after it, and can be left out.
void listing_add_line(Listing *list, ListedLine line, Target target);
void listing_add_words(Listing *list, const char *words);
void listing_add_name(Listing *list, size_t source, LineState state);
// A line of a source. Returns where it is in the text of the list.
size_t listing_add_code(Listing *list, size_t source, size_t line, ListedLine look, Target target);
void listing_add_use(Listing *list, Use use);
// Lets go of the whole text of a source if it can be read again. That happens when its lines come into sight, and they
// have no colors if the file has changed by then.
void listing_forget_text(Listing *list, size_t source);
void listing_language_installed(Listing *list);
// An empty line, unless the list is still empty.
void listing_add_gap(Listing *list);
// Nothing can be added after that, and only then can it go into a tab.
void listing_finish(Listing *list);
// Goes to the tab that has this one already, or to a new one.
void show_listing(Listing *list);
// Puts it in the place of the one in the current tab, which has its files in the same order. The lines in the window
// stay there, and so does the selection.
void renew_listing(Listing *list);
// The rest is for the one in the current tab.
// Three dots at its end say that there is more than it has.
void mark_listing(bool more);
void open_from_listing(size_t offset);
void click_listed(float x, float y);
void select_listed_at(float x, float y);
// Goes to the next place for a command that goes a line up or down. Returns false for all others.
bool move_in_listing(Command command);
void prepare_listing(DrawOptions *options);
