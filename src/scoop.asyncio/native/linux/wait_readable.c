#include "backend.h"
#include <errno.h>
#include <poll.h>

typedef struct {
    ScoopIoRequest request;
    int fd;
} ReadWait;

static void prepare(ScoopIoRequest *request, unsigned index, struct io_uring_sqe *sqe) {
    (void)index;
    ReadWait *read = (void *)request;
    io_uring_prep_poll_add(sqe, read->fd, POLLIN);
}

static void result(ScoopIoRequest *request, unsigned index, int status) {
    (void)index;
    if (request->ended)
        return;
    if (status < 0)
        scoop_io_request_error(request, -status);
    else if (status & POLLNVAL)
        scoop_io_request_error(request, EBADF);
    else if (status & (POLLIN | POLLHUP | POLLERR))
        scoop_io_request_end(request);
    else
        scoop_io_request_error(request, EIO);
}

static void finish(ScoopIoRequest *request) {
    scoop_io_complete(request->loop, &request->completion, 0);
}

ScoopIoStatus scoop_io_wait_readable_start(ScoopIoLoop *loop, int64_t id, int fd) {
    ReadWait *read = calloc(1, sizeof(*read));
    if (!read)
        return scoop_io_errno(-ENOMEM);
    read->fd = fd;
    read->request.prepare = prepare;
    read->request.result = result;
    read->request.finish = finish;
    scoop_io_request_init(&read->request, loop, id);
    scoop_io_request_queue(&read->request, 0);
    return scoop_io_errno(0);
}
