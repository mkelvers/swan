#pragma once

#include "editor/find.h"

// The name or the file name that could lead somewhere from this offset. Returns false if there is none.
bool link_around(size_t offset, Match *place);
// While Command is held, for what the mouse is on. It becomes a link once the server knows where it leads.
void point_at_link(size_t offset);
void leave_link(void);
// NULL if there is none.
const Match *visible_link(void);
// Returns false if the offset isn't in the link.
bool follow_link(size_t offset);
void stop_linking(void);
