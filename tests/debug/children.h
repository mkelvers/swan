#pragma once

#include <spawn.h>
#include <sys/wait.h>

// Swan's Mac code doesn't tell why a program failed, so these record it.
int seen_spawn(pid_t *pid, const char *file, const posix_spawn_file_actions_t *actions, const posix_spawnattr_t *attributes,
               char *const arguments[], char *const environment[]);
pid_t seen_wait(pid_t pid, int *status, int options);
#define posix_spawnp seen_spawn
#define waitpid seen_wait
