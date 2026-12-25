#ifndef SCOOP_ASYNCIO_TTY_UNIX_H
#define SCOOP_ASYNCIO_TTY_UNIX_H
#include "deadline.h"
#include <errno.h>

typedef struct {
    ScoopIoRequest request;
    ScoopIoEndpoint *endpoint;
    void *bytes;
    int64_t count;
    ScoopIoDeadline deadline;
#ifdef SCOOP_ASYNCIO_EPOLL
    ScoopIoWatch resize, timer;
    bool ended;
#else
    struct __kernel_timespec timeout;
    bool immediate;
#endif
    bool writing, timed;
} TtyIo;

static bool failed(ScoopIoEvent *event, int error) {
    event->kind = SCOOP_IO_POSIX_ERROR;
    event->code = error;
    return true;
}

static bool try_receive(TtyIo *request) {
    ScoopIoEndpoint *endpoint = request->endpoint;
    ScoopIoEvent *event = &request->request.completion.event;
    if (endpoint->eof) {
        event->kind = SCOOP_IO_EOF;
        return true;
    }
    int ready;
    do {
        ready = scoop_terminal_wait(endpoint->terminal, 0);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0)
        return failed(event, errno);
    if (ready & 2) {
        scoop_terminal_size size = scoop_terminal_get_size(endpoint->terminal);
        if (size.columns < 0)
            return failed(event, errno);
        if (size.columns != endpoint->columns || size.rows != endpoint->rows) {
            endpoint->columns = size.columns;
            endpoint->rows = size.rows;
            event->kind = SCOOP_IO_TTY_RESIZE;
            event->count = (size.columns << 32) | size.rows;
            return true;
        }
    }
    if (!(ready & 5))
        return false;
    int64_t count =
        scoop_terminal_read(endpoint->terminal, request->bytes, request->count, ready & 4);
    if (count < 0)
        return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK ? false
                                                                         : failed(event, errno);
    endpoint->eof = count == 0;
    event->kind = count ? SCOOP_IO_BYTES : SCOOP_IO_EOF;
    event->count = count;
    return true;
}

static bool try_write(TtyIo *request) {
    int64_t count =
        scoop_terminal_try_write(request->endpoint->terminal, request->bytes, request->count);
    ScoopIoEvent *event = &request->request.completion.event;
    if (count < 0)
        return errno == EAGAIN || errno == EWOULDBLOCK ? false : failed(event, errno);
    event->kind = SCOOP_IO_BYTES;
    event->count = count;
    return true;
}

#endif
