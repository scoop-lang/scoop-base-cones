#include "endpoint.h"
#include "../common/tty_unix.h"
#include <stddef.h>
#include <sys/timerfd.h>

static void finish(ScoopIoRequest *request) {
    TtyIo *io = (void *)request;
    // A resize, input and timeout may all appear in the same epoll snapshot.
    io->ended = true;
    int status = scoop_io_watch_update(&io->resize, 0);
    if (status < 0)
        scoop_io_fail(request->loop, -status);
    status = scoop_io_watch_close(&io->timer);
    if (status < 0)
        scoop_io_fail(request->loop, -status);
    scoop_io_endpoint_finished(request, io->endpoint, io->writing);
}

static void ready(ScoopIoRequest *request, uint32_t events) {
    (void)events;
    TtyIo *io = (void *)request;
    if (!io->ended && (io->writing ? try_write(io) : try_receive(io)))
        scoop_io_request_end(request);
}

static void resized(ScoopIoWatch *watch, uint32_t events) {
    TtyIo *io = (void *)((char *)watch - offsetof(TtyIo, resize));
    ready(&io->request, events);
}

static void arm_timeout(TtyIo *io) {
    int64_t ns = scoop_io_remaining(io->deadline);
    if (!ns) {
        io->request.completion.event.kind = SCOOP_IO_TTY_TIMEOUT;
        scoop_io_request_end(&io->request);
        return;
    }
    struct itimerspec spec = {.it_value = {.tv_sec = ns / 1000000000, .tv_nsec = ns % 1000000000}};
    if (timerfd_settime(io->timer.fd, 0, &spec, NULL) < 0)
        scoop_io_request_error(&io->request, errno);
}

static void expired(ScoopIoWatch *watch, uint32_t events) {
    TtyIo *io = (void *)((char *)watch - offsetof(TtyIo, timer));
    if (io->ended)
        return;
    if (events & (EPOLLERR | EPOLLHUP))
        scoop_io_request_error(&io->request, EIO);
    else
        arm_timeout(io);
}

static int submit(ScoopIoEndpoint *endpoint, int64_t id, void *bytes, int64_t count, bool writing,
                  int64_t seconds, int nanos) {
    TtyIo *io = calloc(1, sizeof(*io));
    if (!io)
        return -ENOMEM;
    io->endpoint = endpoint;
    io->bytes = bytes;
    io->count = count;
    io->writing = writing;
    io->timed = seconds >= 0;
    if (io->timed)
        io->deadline = scoop_io_deadline(seconds, nanos);
    io->request.ready = ready;
    io->request.finish = finish;
    io->resize = (ScoopIoWatch){
        .loop = endpoint->loop, .fd = endpoint->terminal->notify_read, .ready = resized};
    io->timer = (ScoopIoWatch){.loop = endpoint->loop, .fd = -1, .ready = expired};
    scoop_io_request_init(&io->request, endpoint->loop, id);
    endpoint->active++;
    if (writing)
        endpoint->output = &io->request;
    else
        endpoint->input = &io->request;
    if (writing ? try_write(io) : try_receive(io)) {
        scoop_io_request_end(&io->request);
        return 0;
    }
    if (io->timed && !scoop_io_remaining(io->deadline)) {
        io->request.completion.event.kind = SCOOP_IO_TTY_TIMEOUT;
        scoop_io_request_end(&io->request);
        return 0;
    }
    int status = scoop_io_endpoint_update(endpoint);
    if (!status && !writing)
        status = scoop_io_watch_update(&io->resize, EPOLLIN);
    if (!status && io->timed) {
        io->timer.fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
        status = io->timer.fd < 0 ? -errno : scoop_io_watch_update(&io->timer, EPOLLIN);
    }
    if (status < 0)
        scoop_io_request_error(&io->request, -status);
    else if (io->timed)
        arm_timeout(io);
    return 0;
}

int scoop_io_tty_receive(ScoopIoEndpoint *endpoint, int64_t id, void *bytes, int64_t count,
                         int64_t seconds, int nanos) {
    return submit(endpoint, id, bytes, count, false, seconds, nanos);
}
int scoop_io_tty_write(ScoopIoEndpoint *endpoint, int64_t id, void *bytes, int64_t count) {
    return submit(endpoint, id, bytes, count, true, -1, 0);
}
void scoop_io_tty_cancel_read(ScoopIoEndpoint *endpoint, int64_t id) {
    scoop_io_endpoint_cancel(endpoint, id);
}
void scoop_io_tty_cancel_write(ScoopIoEndpoint *endpoint, int64_t id) {
    scoop_io_endpoint_cancel(endpoint, id);
}
int scoop_io_tty_close(ScoopIoEndpoint *endpoint, int64_t id) {
    return scoop_io_endpoint_close(endpoint, id);
}
