#include "../common/pty.h"
#include "../common/pty_unix.h"
#include "backend.h"
#include <dlfcn.h>
#include <fcntl.h>
#include <stddef.h>

typedef struct {
    ScoopIoRequest request;
    ScoopIoWatch watch;
    void *bytes;
    int64_t count;
    bool transfer, writing;
} DescriptorWait;

static void finish(ScoopIoRequest *native) {
    DescriptorWait *wait = (void *)native;
    int status = scoop_io_watch_close(&wait->watch);
    if (status < 0)
        scoop_io_fail(native->loop, -status);
    scoop_io_complete(native->loop, &native->completion, 0);
}

static void ready(ScoopIoWatch *watch, uint32_t events) {
    (void)events;
    DescriptorWait *wait = (void *)((char *)watch - offsetof(DescriptorWait, watch));
    if (!wait->transfer || scoop_io_pty_try_transfer(&wait->request.completion.event, watch->fd,
                                                     wait->bytes, wait->count, wait->writing))
        scoop_io_request_end(&wait->request);
}

static DescriptorWait *create(ScoopIoLoop *loop, int64_t id) {
    DescriptorWait *wait = calloc(1, sizeof(*wait));
    if (wait) {
        wait->request.finish = finish;
        wait->watch = (ScoopIoWatch){.loop = loop, .fd = -1, .ready = ready};
        scoop_io_request_init(&wait->request, loop, id);
    }
    return wait;
}

static void monitor(DescriptorWait *wait, int fd) {
    wait->watch.fd = fd;
    int status =
        fd < 0 ? -errno : scoop_io_watch_update(&wait->watch, wait->writing ? EPOLLOUT : EPOLLIN);
    if (status < 0)
        scoop_io_request_error(&wait->request, -status);
}

int scoop_io_pty_transfer(ScoopIoLoop *loop, ScoopPlatformPty *pty, int64_t id, void *bytes,
                          int64_t count, bool writing) {
    DescriptorWait *wait = create(loop, id);
    if (!wait)
        return -ENOMEM;
    int fd = scoop_file_handle(writing ? pty->input : pty->output);
    if (scoop_io_pty_try_transfer(&wait->request.completion.event, fd, bytes, count, writing)) {
        scoop_io_request_end(&wait->request);
        return 0;
    }
    // The master is bidirectional. Give each outstanding direction its own epoll key.
    wait->transfer = true;
    wait->writing = writing;
    wait->bytes = bytes;
    wait->count = count;
    monitor(wait, fcntl(fd, F_DUPFD_CLOEXEC, 0));
    return 0;
}

ScoopIoStatus scoop_io_wait_readable_start(ScoopIoLoop *loop, int64_t id, int fd) {
    DescriptorWait *wait = create(loop, id);
    if (!wait)
        return scoop_io_errno(-ENOMEM);
    monitor(wait, fcntl(fd, F_DUPFD_CLOEXEC, 0));
    return scoop_io_errno(0);
}

ScoopIoStatus scoop_io_pty_watch(ScoopIoLoop *loop, ScoopPlatformPty *pty, int64_t id) {
    // Bionic added pidfd_open in API 31. Older kernels may still return ENOSYS.
    typedef int (*OpenPid)(pid_t, unsigned);
    OpenPid open_pid = (OpenPid)dlsym(RTLD_DEFAULT, "pidfd_open");
    int fd = open_pid ? open_pid((pid_t)pty->process.value, 0) : -1;
    if (!open_pid || (fd < 0 && (errno == ENOSYS || errno == EPERM || errno == EACCES)))
        // The owner rechecks waitpid(WNOHANG) and rearms only for a running child.
        return scoop_io_timer_start(loop, id, 0, 50000000);
    if (fd < 0)
        return scoop_io_errno(-errno);
    DescriptorWait *wait = create(loop, id);
    if (!wait) {
        (void)close(fd);
        return scoop_io_errno(-ENOMEM);
    }
    monitor(wait, fd);
    return scoop_io_errno(0);
}
