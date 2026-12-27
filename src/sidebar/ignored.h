#pragma once

#include "tree.h"

// Asks Git which rows it ignores. It waits for Git, so call it in the background with a copy of the tree.
void find_ignored(Tree *tree, const char *folder);
