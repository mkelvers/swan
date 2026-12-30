#pragma once

#include "editor/find.h"

// The server may still know no place for it. Returns false if nothing there can be a link.
bool link_around(size_t offset, Match *place);
// Call it while Command is held. visible_link is NULL until the server knows where it leads.
void point_at_link(size_t offset);
void leave_link(void);
// NULL if there is none. Valid until the link is left.
const Match *visible_link(void);
// Returns false if the offset isn't in the link.
bool follow_link(size_t offset);
void stop_linking(void);
