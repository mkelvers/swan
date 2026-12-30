#pragma once

#include "editor/find.h"

// The server may still know no place for it. Returns false if nothing there can be a link.
bool link_around(size_t offset, Match *place);
// visible_link is NULL until the server knows where the link leads.
void point_at_link(size_t offset);
void leave_link(void);
// Valid until the link is left.
const Match *visible_link(void);
bool follow_link(size_t offset);
void stop_linking(void);
