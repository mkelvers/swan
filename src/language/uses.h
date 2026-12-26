#pragma once

#include "server/server.h"

// Finds the other places of the name that the cursor is on, a moment after the cursor stops there. Call it whenever the
// cursor or the text may have changed.
void update_uses(void);
void clear_uses(void);
const Use *visible_uses(size_t *count);
void stop_uses(void);
