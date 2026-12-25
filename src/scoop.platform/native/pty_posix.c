#define _GNU_SOURCE 1
#include "pty.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* Fork must leave the parent's stdio layout intact, even when a stream is closed. */
static int above_stdio(int descriptor) {
    if (descriptor < 0 || descriptor > STDERR_FILENO)
        return descriptor;
    int copy = fcntl(descriptor, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    int error = errno;
    (void)close(descriptor);
    errno = error;
    return copy;
}

static int open_slave(int master) {
    if (grantpt(master) < 0 || unlockpt(master) < 0)
        return -1;
#ifdef __APPLE__
    char name[128];
    if (ioctl(master, TIOCPTYGNAME, name) < 0)
        return -1;
#else
    char name[PATH_MAX];
    int error = ptsname_r(master, name, sizeof(name));
    if (error) {
        errno = error;
        return -1;
    }
#endif
    return above_stdio(open(name, O_RDWR | O_NOCTTY | O_CLOEXEC));
}

static int set_size(int fd, int32_t columns, int32_t rows) {
    struct winsize size = {.ws_col = (unsigned short)columns, .ws_row = (unsigned short)rows};
    int status;
    do {
        status = ioctl(fd, TIOCSWINSZ, &size);
    } while (status < 0 && errno == EINTR);
    return status;
}

ScoopPlatformPtyOpened scoop_platform_pty_spawn(const char *executable, char *arguments,
                                                int64_t argument_count, char *environment,
                                                int64_t environment_count, const char *directory,
                                                int32_t columns, int32_t rows) {
    ScoopPlatformPty *pty = calloc(1, sizeof(*pty));
    if (!pty)
        return (ScoopPlatformPtyOpened){NULL, ENOMEM};
    pty->process.value = UINT64_MAX;
    pty->input.value = pty->output.value = UINT64_MAX;
    char **argv = scoop_process_string_vector(arguments, argument_count);
    char **envp = NULL;
    int slave = -1;
    if (!argv)
        goto fail;
    envp = scoop_process_string_vector(environment, environment_count);
    if (!envp)
        goto fail;
    int master = above_stdio(posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK));
    if (master < 0)
        goto fail;
    pty->input = pty->output = scoop_file_wrap(master);
    slave = open_slave(master);
    if (slave < 0 || set_size(slave, columns, rows) < 0)
        goto fail;
    const int descriptors[] = {slave, slave, slave};
    ScoopPlatformSpawnResult child =
        scoop_process_fork(executable, argv, envp, directory, descriptors, true);
    if (child.error) {
        errno = child.error;
        goto fail;
    }
    pty->process = child.process;
    (void)close(slave);
    free(envp);
    free(argv);
    return (ScoopPlatformPtyOpened){pty, 0};

fail:;
    int failure = errno;
    if (slave >= 0)
        (void)close(slave);
    free(envp);
    free(argv);
    (void)scoop_platform_pty_close(pty);
    return (ScoopPlatformPtyOpened){NULL, failure};
}

int32_t scoop_platform_pty_resize(ScoopPlatformPty *pty, int32_t columns, int32_t rows) {
    return set_size(scoop_file_handle(pty->output), columns, rows) < 0 ? errno : 0;
}
