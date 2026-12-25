#define _GNU_SOURCE 1
#include "process_native.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

/* Bionic only provides posix_spawn_file_actions_addchdir_np from API 34. Use
 * the PTY fork/exec path so changing directories never affects the host. */
static int prepare(int index, ScoopPlatformStdio source, int *child, int *parent) {
    if (source.kind == 4) {
        *child = STDOUT_FILENO;
        return 0;
    }
    if (source.kind == 2) {
        int32_t pipes[2];
        if (scoop_platform_pipe_open(pipes) < 0)
            return errno;
        *child = pipes[index == 0 ? 0 : 1];
        *parent = pipes[index == 0 ? 1 : 0];
        return 0;
    }
    int fd = index;
    if (source.kind == 1) {
        fd = open("/dev/null", (index == 0 ? O_RDONLY : O_WRONLY) | O_CLOEXEC);
        if (fd < 0)
            return errno;
        if (fd > STDERR_FILENO) {
            *child = fd;
            return 0;
        }
    } else if (source.kind == 3) {
        fd = scoop_file_handle(source.handle);
    }
    *child = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    int error = *child < 0 ? errno : 0;
    if (source.kind == 1)
        (void)close(fd);
    // Inherit a closed standard stream as closed.
    return source.kind == 0 && error == EBADF ? 0 : error;
}

ScoopPlatformSpawnResult scoop_platform_process_spawn(const char *executable, char *arguments,
                                                      int64_t argument_count, char *environment,
                                                      int64_t environment_count,
                                                      const char *directory,
                                                      const ScoopPlatformStdio redirects[3],
                                                      ScoopPlatformFileHandle result[3]) {
    char **argv = scoop_process_string_vector(arguments, argument_count);
    if (!argv)
        return scoop_process_failure(errno);
    char **envp = scoop_process_string_vector(environment, environment_count);
    int child[3] = {-1, -1, -1}, parent[3] = {-1, -1, -1};
    int error = envp ? 0 : errno;
    for (int i = 0; i < 3 && !error; i++)
        error = prepare(i, redirects[i], &child[i], &parent[i]);
    ScoopPlatformSpawnResult spawned =
        error ? scoop_process_failure(error)
              : scoop_process_fork(executable, argv, envp, directory, child, false);
    for (int i = 0; i < 3; i++) {
        if (child[i] > STDERR_FILENO)
            (void)close(child[i]);
        if (!spawned.error)
            result[i] = scoop_file_wrap(parent[i]);
        else if (parent[i] >= 0)
            (void)close(parent[i]);
    }
    free(envp);
    free(argv);
    return spawned;
}
