#pragma once

#include <spawn.h>
#include <sys/wait.h>

// Swan's Mac code starts and collects its programs through these, because it doesn't tell why one failed.
int seen_spawn(pid_t *pid, const char *file, const posix_spawn_file_actions_t *actions, const posix_spawnattr_t *attributes,
               char *const arguments[], char *const environment[]);
pid_t seen_wait(pid_t pid, int *status, int options);
#define posix_spawnp seen_spawn
#define waitpid seen_wait
