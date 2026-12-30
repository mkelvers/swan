#pragma once

// Git can write to the index when it only compares files. It locks it for that, so another Git can fail, and runs
// hooks that the repository can choose. Swan gives it a copy instead, which it can't write to either.
// The owned path of a copy. It leads nowhere if there is no index yet. Returns NULL if there can't be one.
char *index_copy(const char *index);
// Deletes the copy and frees its path, which can be NULL.
void index_copy_delete(char *copy);
