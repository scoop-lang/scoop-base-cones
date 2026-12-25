#define _GNU_SOURCE 1
#include "process_native.h"
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#elif defined(__linux__)
#include <sys/syscall.h>
// Some libc development environments omit the Linux UAPI header for this syscall.
#ifndef CLOSE_RANGE_CLOEXEC
#define CLOSE_RANGE_CLOEXEC (1U << 2)
#endif
#endif

int scoop_platform_process_suspend(void) {
    return kill(getpid(), SIGTSTP);
}

/* The private caller supplies exactly count checked, NUL-terminated byte strings. */
char **scoop_process_string_vector(char *data, int64_t count) {
    if (count < 0 || (uint64_t)count >= SIZE_MAX / sizeof(char *)) {
        errno = EOVERFLOW;
        return NULL;
    }
    char **vector = calloc((size_t)count + 1, sizeof(*vector));
    if (vector == NULL)
        return NULL;
    for (int64_t index = 0; index < count; ++index) {
        vector[index] = data;
        data += strlen(data) + 1;
    }
    return vector;
}

static void close_extra_descriptors(int keep, int limit) {
#ifdef __APPLE__
    struct proc_fdinfo entries[128];
    // proc_pidinfo fills caller storage through a single kernel call.
    int bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, entries, sizeof(entries));
    if (bytes > 0 && (size_t)bytes < sizeof(entries)) {
        size_t count = (size_t)bytes / sizeof(*entries);
        for (size_t index = 0; index < count; index++) {
            int fd = entries[index].proc_fd;
            if (fd > STDERR_FILENO && fd != keep)
                (void)close(fd);
        }
        return;
    }
#elif defined(SYS_close_range) && !defined(__ANDROID__)
    if (syscall(SYS_close_range, STDERR_FILENO + 1U, UINT_MAX, CLOSE_RANGE_CLOEXEC) == 0)
        return;
#endif
    for (int fd = STDERR_FILENO + 1; fd < limit; fd++) {
        if (fd != keep)
            (void)close(fd);
    }
}

/* The parent prepares all allocations and descriptors before forking. */
static _Noreturn void exec_child(const char *executable, char **argv, char **envp,
                                 const char *directory, const int descriptors[3], bool terminal,
                                 int errors, int fd_limit) {
    if (terminal && (setsid() < 0 || ioctl(descriptors[0], TIOCSCTTY, 0) < 0))
        goto fail;
    for (int target = 0; target < 3; target++) {
        if (descriptors[target] >= 0 && dup2(descriptors[target], target) < 0)
            goto fail;
    }
    sigset_t mask;
    (void)sigemptyset(&mask);
    struct sigaction normal = {.sa_handler = SIG_DFL};
    (void)sigemptyset(&normal.sa_mask);
    if (chdir(directory) == 0 && sigaction(SIGPIPE, &normal, NULL) == 0 &&
        sigprocmask(SIG_SETMASK, &mask, NULL) == 0) {
        close_extra_descriptors(errors, fd_limit);
        execve(executable, argv, envp);
    }
fail:;
    int error = errno;
    while (write(errors, &error, sizeof(error)) < 0 && errno == EINTR) {
    }
    _exit(127);
}

static int child_start_result(int descriptor) {
    int error;
    ssize_t count;
    do {
        count = read(descriptor, &error, sizeof(error));
    } while (count < 0 && errno == EINTR);
    if (count == 0)
        return 0;
    if (count < 0)
        return errno;
    return count == sizeof(error) ? error : EIO;
}

ScoopPlatformSpawnResult scoop_process_fork(const char *executable, char **argv, char **envp,
                                            const char *directory, const int descriptors[3],
                                            bool terminal) {
    long limit = sysconf(_SC_OPEN_MAX);
    if (limit <= 0 || limit > INT_MAX)
        return scoop_process_failure(EINVAL);
    int32_t errors[2];
    if (scoop_platform_pipe_open(errors) < 0)
        return scoop_process_failure(errno);
    pid_t child = fork();
    if (child == 0) {
        (void)close(errors[0]);
        exec_child(executable, argv, envp, directory, descriptors, terminal, errors[1], (int)limit);
    }
    int error = child < 0 ? errno : 0;
    (void)close(errors[1]);
    if (!error)
        error = child_start_result(errors[0]);
    (void)close(errors[0]);
    if (error) {
        if (child > 0) {
            ScoopPlatformProcess process = {(uint64_t)child};
            (void)scoop_platform_process_signal(process, true);
            (void)scoop_platform_process_wait(process, false);
        }
        return scoop_process_failure(error);
    }
    return (ScoopPlatformSpawnResult){{(uint64_t)child}, 0};
}
