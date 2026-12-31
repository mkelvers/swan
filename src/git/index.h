#pragma once

// Git can write to the index when it only compares files. It locks it for that, so another Git can fail, and runs hooks
// that the repository can choose. Swan gives it a copy instead. The caller frees its path, which leads nowhere if there
// is no index yet. NULL if there can't be one.
char *index_copy(const char *index);
// Frees the path, which can be NULL.
void index_copy_delete(char *copy);
