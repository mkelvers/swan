#pragma once

#include "tree.h"

// Asks Git which rows it ignores, and which ones differ from the last commit. It waits for Git, so call it in the
// background with a copy of the tree.
void track_rows(Tree *tree, const char *folder);
