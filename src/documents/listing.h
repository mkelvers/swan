#pragma once

#include "editor/commands.h"
#include "view/draw.h"

typedef struct Listing Listing;
typedef enum {
    LISTING_USES,
    LISTING_CHANGES,
    LISTING_BRANCH_CHANGES,
} ListingKind;
typedef struct {
    size_t source; // NOWHERE if it leads to no file.
    size_t line;
    bool is_stop;
} Target;
#define NOWHERE SIZE_MAX
// A list can be made in the background, but only the main thread may put it in a tab. `folder` can be NULL.
Listing *listing_new(ListingKind kind, const char *name, const char *folder);
void listing_free(Listing *list);
ListingKind listing_kind(const Listing *list);
const char *listing_name(const Listing *list);
const char *listing_folder(const Listing *list);
// Takes the text, which is NULL if nothing of the file is shown. The stamp is zero if the text isn't the one on the
// disk. Add the sources in the order of strcmp on their paths.
size_t listing_add_source(Listing *list, const char *path, Buffer *text, FileStamp stamp);
void listing_add_line(Listing *list, ListedLine line, Target target);
void listing_add_words(Listing *list, const char *words);
void listing_add_name(Listing *list, size_t source, LineState state);
// Returns the offset of the line in the text of the list.
size_t listing_add_code(Listing *list, size_t source, size_t line, ListedLine look, Target target);
// Add them in the order of the text.
void listing_add_use(Listing *list, Use use);
// Only lets go of a text that can be read again. Its lines have no colors if the file has changed by then.
void listing_forget_text(Listing *list, size_t source);
void listing_language_installed(Listing *list);
void listing_add_gap(Listing *list);
// Call it last, before the list goes into a tab.
void listing_finish(Listing *list);
// These two take the list.
void show_listing(Listing *list);
// Also needs a list of the same kind in the current tab, which it replaces.
void renew_listing(Listing *list);
// The rest needs a list in the current tab.
void mark_listing(bool more);
void open_from_listing(size_t offset);
void click_listed(float x, float y);
void select_listed_at(float x, float y);
bool move_in_listing(Command command);
void prepare_listing(DrawOptions *options);
