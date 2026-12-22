#include "wait.h"
#include <errno.h>

typedef struct {
    ScoopIoWait wait;
    int fd;
} ReadWait;

static void finish(ScoopIoWait *wait) { scoop_io_request_finish(&wait->request); }
static void ready(void *context) { scoop_io_wait_end(context); }
static void cancel_wait(ScoopIoRequest *request) { scoop_io_wait_end((void *)request); }

static void start(void *context) {
    ReadWait *read = context;
    ScoopIoWait *wait = &read->wait;
    ScoopIoLoop *loop = wait->request.loop;
    if (!scoop_io_request_start(&wait->request))
        scoop_io_wait_end(wait);
    else {
        int status = scoop_io_wait_fd(wait, read->fd, false, ready);
        if (status < 0)
            scoop_io_wait_error(wait, -status);
    }
    scoop_io_action_end(loop);
}

ScoopIoStatus scoop_io_wait_readable_start(ScoopIoLoop *loop, int64_t id, int fd) {
    ReadWait *read = calloc(1, sizeof(*read));
    if (!read)
        return scoop_io_errno(-ENOMEM);
    read->fd = fd;
    read->wait.finish = finish;
    scoop_io_request_submit(&read->wait.request, loop, id, start, cancel_wait);
    return scoop_io_errno(0);
}
