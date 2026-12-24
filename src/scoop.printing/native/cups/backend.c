// CUPS 2.x. An operation owns its connections, request, and borrowed results.
// Only the dedicated print worker enters libcups. No process-wide callbacks.
#include <cups/cups.h>
#include <cups/pwg.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>

typedef struct {
    cups_dest_t *queues, *dest;
    int count, error, unknown;
    char server[HTTP_MAX_HOST + 32], resource[HTTP_MAX_URI];
    const char *uri;
    http_t *http;
    ipp_t *caps, *ticket, *job;
    int job_id;
    char identity[HTTP_MAX_URI + 128], field[IPP_MAX_NAME];
    char value[IPP_MAX_NAME * 4];
} Context;

typedef struct {
    const char *queue, *instance, *display, *location;
    int32_t is_default, state;
} Queue;

typedef struct {
    int32_t pdf, ranges, copies, collate, orientations, sides, colors, scales;
    int32_t media, resolutions;
} Capabilities;

typedef struct {
    const char *name;
    int32_t width, height;
} Media;

typedef struct {
    int32_t x, y;
} Resolution;

typedef struct {
    int32_t copies, collate, orientation, sides, color, scale, dpi_x, dpi_y;
} Options;

// Keep the callback's data valid even after the operation has released its context.
static _Thread_local int denied;

static const char *no_password(const char *prompt, http_t *http, const char *method,
                               const char *resource, void *data) {
    (void)prompt; (void)http; (void)method; (void)resource; (void)data;
    denied = 1;
    return NULL;
}

static int last_error(void) {
    if (denied) return IPP_STATUS_ERROR_CUPS_AUTHENTICATION_CANCELED;
    int code = cupsLastError();
    return code >= IPP_STATUS_ERROR_BAD_REQUEST ? code : IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
}

static const char *option(cups_dest_t *dest, const char *key) {
    return cupsGetOption(key, dest->num_options, dest->options);
}

static int collect(void *data, unsigned flags, cups_dest_t *dest) {
    Context *ctx = data;
    if ((flags & CUPS_DEST_FLAGS_REMOVED) || !option(dest, "printer-uri-supported")) return 1;
    int n = cupsCopyDest(dest, ctx->count, &ctx->queues);
    if (n <= ctx->count) {
        ctx->error = IPP_STATUS_ERROR_INTERNAL;
        return 0;
    }
    ctx->count = n;
    return 1;
}

Context *scoop_print_cups_open(void) {
    Context *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    denied = 0;
    cupsSetPasswordCB2(no_password, NULL);
    const char *host = cupsServer();
    if (!host || !*host || snprintf(ctx->server, sizeof(ctx->server), "%s:%d", host, ippPort())
            >= (int)sizeof(ctx->server)) {
        ctx->error = IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
        return ctx;
    }

    // Configured destinations only. cupsGetDests2 also initiates DNS-SD on localhost.
    int ok = cupsEnumDests(CUPS_DEST_FLAGS_NONE, 0, NULL, 0, CUPS_PRINTER_DISCOVERED, collect, ctx);
    int status = cupsLastError();
    if (!ctx->error && (!ok || denied || (!ctx->count && status >= IPP_STATUS_ERROR_BAD_REQUEST &&
                                          status != IPP_STATUS_ERROR_NOT_FOUND)))
        ctx->error = last_error();
    return ctx;
}

void scoop_print_cups_close(Context *ctx) {
    if (ctx->http) httpClose(ctx->http);
    if (ctx->caps) ippDelete(ctx->caps);
    if (ctx->job) ippDelete(ctx->job);
    if (ctx->ticket) ippDelete(ctx->ticket);
    cupsFreeDests(ctx->count, ctx->queues);
    free(ctx);
}

const char *scoop_print_cups_server(Context *ctx) { return ctx->server; }
int32_t scoop_print_cups_error(Context *ctx) { return ctx->error; }
int32_t scoop_print_cups_unknown(Context *ctx) { return ctx->unknown; }
const char *scoop_print_cups_field(Context *ctx) { return ctx->field[0] ? ctx->field : NULL; }
int32_t scoop_print_cups_count(Context *ctx) { return ctx->count; }

Queue scoop_print_cups_queue(Context *ctx, int32_t index) {
    cups_dest_t *dest = ctx->queues + index;
    const char *state = option(dest, "printer-state");
    const char *reasons = option(dest, "printer-state-reasons");
    int status = state && state[0] && !state[1] ? state[0] - '0' : 0;
    if (reasons && strstr(reasons, "offline")) status = -1;
    return (Queue){dest->name, dest->instance, option(dest, "printer-info"),
                   option(dest, "printer-location"), dest->is_default, status};
}

static int connect_server(Context *ctx) {
    if (ctx->http) httpClose(ctx->http);
    ctx->http = httpConnect2(cupsServer(), ippPort(), NULL, AF_UNSPEC,
                             cupsEncryption(), 1, 5000, NULL);
    if (!ctx->http) return IPP_STATUS_ERROR_SERVICE_UNAVAILABLE;
    httpSetTimeout(ctx->http, 30.0, NULL, NULL);
    return 0;
}

static int queue_path(const char *uri, char *path, int size, http_uri_coding_t coding) {
    char scheme[32], user[HTTP_MAX_URI], host[HTTP_MAX_HOST];
    int port;
    return uri && httpSeparateURI(coding, uri, scheme, sizeof(scheme), user,
                                  sizeof(user), host, sizeof(host), &port, path, size) == HTTP_URI_STATUS_OK
        && !*user && (!strcmp(scheme, "ipp") || !strcmp(scheme, "ipps"))
        && (!strncmp(path, "/printers/", 10) || !strncmp(path, "/classes/", 9));
}

int32_t scoop_print_cups_select(Context *ctx, int32_t index) {
    if (index < 0 || index >= ctx->count) return IPP_STATUS_ERROR_NOT_FOUND;
    ctx->dest = ctx->queues + index;
    ctx->uri = option(ctx->dest, "printer-uri-supported");
    char decoded[HTTP_MAX_URI];
    if (!queue_path(ctx->uri, ctx->resource, sizeof(ctx->resource), HTTP_URI_CODING_NONE) ||
        !queue_path(ctx->uri, decoded, sizeof(decoded), HTTP_URI_CODING_RESOURCE) ||
        strcasecmp(decoded + (decoded[1] == 'p' ? 10 : 9), ctx->dest->name))
        return IPP_STATUS_ERROR_NOT_FOUND;
    return connect_server(ctx);
}

static ipp_t *request(Context *ctx, ipp_op_t op, int job_id) {
    ipp_t *req = ippNewRequest(op);
    if (!req) return NULL;
    if (!ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", NULL, ctx->uri)
        || (job_id && !ippAddInteger(req, IPP_TAG_OPERATION, IPP_TAG_INTEGER, "job-id", job_id))
        || !ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", NULL, cupsUser())) {
        ippDelete(req);
        return NULL;
    }
    return req;
}

static int status(Context *ctx, ipp_t *response, int effect) {
    if (!response) {
        // A transport failure does not establish whether the scheduler accepted the operation.
        if (effect) ctx->unknown = 1;
        return last_error();
    }
    int code = ippGetStatusCode(response);
    for (ipp_attribute_t *attr = ippFirstAttribute(response); attr; attr = ippNextAttribute(response)) {
        if (ippGetGroupTag(attr) == IPP_TAG_UNSUPPORTED_GROUP && ippGetName(attr)) {
            snprintf(ctx->field, sizeof(ctx->field), "%s", ippGetName(attr));
            if (!code) code = IPP_STATUS_ERROR_ATTRIBUTES_OR_VALUES;
            break;
        }
    }
    return code;
}

static const char *string_attr(ipp_t *data, const char *key, ipp_tag_t tag) {
    ipp_attribute_t *attr = ippFindAttribute(data, key, tag);
    return attr ? ippGetString(attr, 0, NULL) : NULL;
}

static int int_attr(ipp_t *data, const char *key, ipp_tag_t tag, int fallback) {
    ipp_attribute_t *attr = ippFindAttribute(data, key, tag);
    return attr ? ippGetInteger(attr, 0) : fallback;
}

static int count(ipp_attribute_t *attr) { return attr ? ippGetCount(attr) : 0; }

static int has(ipp_t *data, const char *key, ipp_tag_t tag, const char *value) {
    ipp_attribute_t *attr = ippFindAttribute(data, key, tag);
    return attr && ippContainsString(attr, value);
}

int32_t scoop_print_cups_inspect(Context *ctx) {
    ipp_t *req = request(ctx, IPP_OP_GET_PRINTER_ATTRIBUTES, 0);
    if (!req) return IPP_STATUS_ERROR_INTERNAL;
    ctx->caps = cupsDoRequest(ctx->http, req, ctx->resource);
    return status(ctx, ctx->caps, 0);
}

#define KEY(key, value) has(caps, key "-supported", IPP_TAG_KEYWORD, value)
Capabilities scoop_print_cups_capabilities(Context *ctx) {
    ipp_t *caps = ctx->caps;
    ipp_attribute_t *attr = ippFindAttribute(caps, "copies-supported", IPP_TAG_RANGE);
    int max_copies = 1;
    if (attr) {
        int upper;
        int lower = ippGetRange(attr, 0, &upper);
        if (lower <= 1 && upper >= 1) max_copies = upper;
    }
    ipp_attribute_t *ranges = ippFindAttribute(caps, "page-ranges-supported", IPP_TAG_BOOLEAN);
    ipp_attribute_t *orient = ippFindAttribute(caps, "orientation-requested-supported", IPP_TAG_ENUM);
    return (Capabilities){
        has(caps, "document-format-supported", IPP_TAG_MIMETYPE, "application/pdf"),
        ranges && ippGetBoolean(ranges, 0), max_copies,
        KEY("multiple-document-handling", "separate-documents-collated-copies")
            && KEY("multiple-document-handling", "separate-documents-uncollated-copies"),
        orient ? ippContainsInteger(orient, 3) + 2 * ippContainsInteger(orient, 4) : 0,
        KEY("sides", "one-sided") + 2 * KEY("sides", "two-sided-long-edge")
            + 4 * KEY("sides", "two-sided-short-edge"),
        KEY("print-color-mode", "color") + 2 * KEY("print-color-mode", "monochrome"),
        // ActualSize requires a known printable rectangle for the clipping check.
        2 * KEY("print-scaling", "auto-fit")
            + 4 * KEY("print-scaling", "fit"),
        count(ippFindAttribute(caps, "media-supported", IPP_TAG_KEYWORD)),
        count(ippFindAttribute(caps, "printer-resolution-supported", IPP_TAG_RESOLUTION))
    };
}
#undef KEY

// Report sizes only. A scheduler may accept several margin sets for one media,
// and may apply its own scaling, so a single "printable rectangle" is unsafe.
Media scoop_print_cups_media(Context *ctx, int32_t index) {
    ipp_attribute_t *attr = ippFindAttribute(ctx->caps, "media-supported", IPP_TAG_KEYWORD);
    const char *name = ippGetString(attr, index, NULL);
    pwg_media_t *item = name ? pwgMediaForPWG(name) : NULL;
    return item ? (Media){name, item->width, item->length} : (Media){0};
}

Resolution scoop_print_cups_resolution(Context *ctx, int32_t index) {
    ipp_attribute_t *attr = ippFindAttribute(ctx->caps, "printer-resolution-supported", IPP_TAG_RESOLUTION);
    int y = 0;
    ipp_res_t units;
    int x = ippGetResolution(attr, index, &y, &units);
    return units == IPP_RES_PER_INCH ? (Resolution){x, y} : (Resolution){0};
}

const char *scoop_print_cups_value(Context *ctx, const char *key) {
    const char *value = option(ctx->dest, key);
    if (value) return value;
    char name[IPP_MAX_NAME];
    if (!strcmp(key, "printer-uuid")) return string_attr(ctx->caps, key, IPP_TAG_URI);
    snprintf(name, sizeof(name), "%s-default", key);
    ipp_attribute_t *attr = ippFindAttribute(ctx->caps, name, IPP_TAG_ZERO);
    if (attr && ippAttributeString(attr, ctx->value, sizeof(ctx->value)) < sizeof(ctx->value))
        return ctx->value;
    return NULL;
}

// Retain standard job options from lpoptions (including named instances). Never
// copy destination metadata, page ranges, or an unrelated output-file option.
static int inherit_option(Context *ctx, const char *key) {
    const char *value = option(ctx->dest, key);
    if (!value || ippFindAttribute(ctx->ticket, key, IPP_TAG_ZERO)) return 1;
    cups_option_t setting = {(char *)key, (char *)value};
    cupsEncodeOptions2(ctx->ticket, 1, &setting, IPP_TAG_JOB);
    return ippFindAttribute(ctx->ticket, key, IPP_TAG_ZERO) != NULL;
}

int32_t scoop_print_cups_ticket(Context *ctx, Options opt, const char *media) {
    static const char *keys[] = {"copies", "multiple-document-handling", "media",
        "orientation-requested", "sides", "print-color-mode", "print-scaling", "printer-resolution"};
    static const char *collate[] = {NULL, "separate-documents-uncollated-copies",
                                          "separate-documents-collated-copies"};
    static const char *sides[] = {NULL, "one-sided", "two-sided-long-edge", "two-sided-short-edge"};
    static const char *color[] = {NULL, "color", "monochrome"};
    static const char *scale[] = {NULL, "none", "auto-fit", "fit"};

    ipp_t *job = ctx->ticket = ippNew();
    if (!job) return IPP_STATUS_ERROR_INTERNAL;
    if (opt.copies && !ippAddInteger(job, IPP_TAG_JOB, IPP_TAG_INTEGER, "copies", opt.copies))
        return IPP_STATUS_ERROR_INTERNAL;
    if (opt.orientation && !ippAddInteger(job, IPP_TAG_JOB, IPP_TAG_ENUM, "orientation-requested", opt.orientation))
        return IPP_STATUS_ERROR_INTERNAL;
    if (opt.dpi_x && !ippAddResolution(job, IPP_TAG_JOB, "printer-resolution",
                                       IPP_RES_PER_INCH, opt.dpi_x, opt.dpi_y))
        return IPP_STATUS_ERROR_INTERNAL;
    if (opt.collate < 0 || opt.collate > 2 || opt.sides < 0 || opt.sides > 3 ||
        opt.color < 0 || opt.color > 2 || opt.scale < 0 || opt.scale > 3)
        return IPP_STATUS_ERROR_ATTRIBUTES_OR_VALUES;
    const char *values[] = {NULL, collate[opt.collate], *media ? media : NULL, NULL,
        sides[opt.sides], color[opt.color], scale[opt.scale], NULL};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); ++i) {
        if (values[i]) {
            if (!ippAddString(job, IPP_TAG_JOB, IPP_TAG_KEYWORD, keys[i], NULL, values[i]))
                return IPP_STATUS_ERROR_INTERNAL;
        } else if (!inherit_option(ctx, keys[i])) {
            snprintf(ctx->field, sizeof(ctx->field), "%s", keys[i]);
            return IPP_STATUS_ERROR_ATTRIBUTES_OR_VALUES;
        }
    }
    return 0;
}

// Supply both halves directly to IPP to avoid a lossy, bounded option string.
int32_t scoop_print_cups_ranges(Context *ctx, const int32_t *ranges, int64_t size) {
    if (size <= 0 || size > INT_MAX || size % 2 != 0) return IPP_STATUS_ERROR_ATTRIBUTES_OR_VALUES;
    return ippAddRanges(ctx->ticket, IPP_TAG_JOB, "page-ranges", (int)size / 2,
                        ranges, ranges + size / 2) ? 0 : IPP_STATUS_ERROR_INTERNAL;
}

static int unsupported_format(Context *ctx) {
    return !has(ctx->caps, "document-format-supported", IPP_TAG_MIMETYPE, "application/pdf");
}

// cupsDoRequest can loop on negotiations. For changes with side effects we
// deliberately consume only one final response, and never retry a lost reply.
static ipp_t *send_once(Context *ctx, ipp_t *req) {
    http_status_t code = cupsSendRequest(ctx->http, req, ctx->resource, ippLength(req));
    ippDelete(req);
    if (code != HTTP_STATUS_CONTINUE && code != HTTP_STATUS_OK) return NULL;
    return cupsGetResponse(ctx->http, ctx->resource);
}

int32_t scoop_print_cups_check(Context *ctx, const char *title, int32_t create) {
    if (unsupported_format(ctx)) return IPP_STATUS_ERROR_DOCUMENT_FORMAT_NOT_SUPPORTED;
    if (!*title || strlen(title) >= IPP_MAX_NAME) {
        snprintf(ctx->field, sizeof(ctx->field), "job-name");
        return IPP_STATUS_ERROR_ATTRIBUTES_OR_VALUES;
    }
    ipp_t *req = request(ctx, create ? IPP_OP_CREATE_JOB : IPP_OP_VALIDATE_JOB, 0);
    if (!req) return IPP_STATUS_ERROR_INTERNAL;
    if (!ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_NAME, "job-name", NULL, title)
        || !ippAddBoolean(req, IPP_TAG_OPERATION, "ipp-attribute-fidelity", 1)
        || (!create && !ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_MIMETYPE,
                                     "document-format", NULL, "application/pdf"))
        || !ippCopyAttributes(req, ctx->ticket, 0, NULL, NULL)) {
        ippDelete(req);
        return IPP_STATUS_ERROR_INTERNAL;
    }
    ipp_t *response = create ? send_once(ctx, req) : cupsDoRequest(ctx->http, req, ctx->resource);
    int result = status(ctx, response, create);
    if (response && create && ippGetStatusCode(response) < IPP_STATUS_ERROR_BAD_REQUEST) {
        ctx->job_id = int_attr(response, "job-id", IPP_TAG_INTEGER, 0);
        if (ctx->job_id <= 0) {
            ctx->unknown = 1;
            result = IPP_STATUS_ERROR_INTERNAL;
        }
    }
    if (response) ippDelete(response);
    return result;
}

int32_t scoop_print_cups_job_id(Context *ctx) { return ctx->job_id; }

// Reuse of numeric job IDs makes "ID still present" insufficient. Require
// matching queue path and an independent UUID or a creation time plus URI.
int32_t scoop_print_cups_query(Context *ctx, int32_t job_id) {
    if (job_id <= 0) return IPP_STATUS_ERROR_NOT_FOUND;
    static const char *wanted[] = {"job-id", "job-printer-uri", "job-uuid", "job-uri",
        "time-at-creation", "job-state", "job-state-reasons", "job-impressions-completed"};
    ipp_t *req = request(ctx, IPP_OP_GET_JOB_ATTRIBUTES, job_id);
    if (!req) return IPP_STATUS_ERROR_INTERNAL;
    if (!ippAddStrings(req, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes",
                       (int)(sizeof(wanted) / sizeof(*wanted)), NULL, wanted)) {
        ippDelete(req);
        return IPP_STATUS_ERROR_INTERNAL;
    }
    if (ctx->job) ippDelete(ctx->job);
    ctx->job = cupsDoRequest(ctx->http, req, ctx->resource);
    int code = status(ctx, ctx->job, 0);
    if (code) return code;
    ipp_t *job = ctx->job;
    char path[HTTP_MAX_URI];
    const char *printer = string_attr(job, "job-printer-uri", IPP_TAG_URI);
    if (int_attr(job, "job-id", IPP_TAG_INTEGER, 0) != job_id ||
        !queue_path(printer, path, sizeof(path), HTTP_URI_CODING_NONE) || strcmp(ctx->resource, path))
        return IPP_STATUS_ERROR_NOT_FOUND;

    const char *uuid = string_attr(job, "job-uuid", IPP_TAG_URI);
    const char *uri = string_attr(job, "job-uri", IPP_TAG_URI);
    int created = int_attr(job, "time-at-creation", IPP_TAG_INTEGER, -1);
    int length;
    if (uuid && *uuid) length = snprintf(ctx->identity, sizeof(ctx->identity), "uuid/%s", uuid);
    else if (uri && *uri && created >= 0)
        length = snprintf(ctx->identity, sizeof(ctx->identity), "time/%d/%s", created, uri);
    else {
        // The queue and fresh ID match, but the scheduler hides tracking metadata.
        // Permit this upload without granting future control over a reusable number.
        ctx->identity[0] = '\0';
        return 0;
    }
    if (length < 0 || length >= (int)sizeof(ctx->identity)) return IPP_STATUS_ERROR_NOT_FOUND;
    ctx->job_id = job_id;
    return 0;
}

const char *scoop_print_cups_identity(Context *ctx) { return ctx->identity; }

int32_t scoop_print_cups_state(Context *ctx) {
    return int_attr(ctx->job, "job-state", IPP_TAG_ENUM, 0);
}

int32_t scoop_print_cups_completed(Context *ctx) {
    return int_attr(ctx->job, "job-impressions-completed", IPP_TAG_INTEGER, -1);
}

const char *scoop_print_cups_reason(Context *ctx) {
    ipp_attribute_t *reasons = ippFindAttribute(ctx->job, "job-state-reasons", IPP_TAG_KEYWORD);
    if (!reasons) return NULL;
    ippAttributeString(reasons, ctx->value, sizeof(ctx->value));
    return ctx->value;
}

int32_t scoop_print_cups_cancel(Context *ctx) {
    if (!ctx->job || !ctx->identity[0] || ctx->job_id <= 0) return IPP_STATUS_ERROR_NOT_FOUND;
    ipp_t *req = request(ctx, IPP_OP_CANCEL_JOB, ctx->job_id);
    if (!req) return IPP_STATUS_ERROR_INTERNAL;
    ipp_t *response = send_once(ctx, req);
    int result = status(ctx, response, 1);
    if (response) ippDelete(response);
    return result;
}

int32_t scoop_print_cups_start(Context *ctx) {
    if (ctx->job_id <= 0) return IPP_STATUS_ERROR_NOT_FOUND;
    ipp_t *req = request(ctx, IPP_OP_SEND_DOCUMENT, ctx->job_id);
    if (!req) return IPP_STATUS_ERROR_INTERNAL;
    if (!ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_MIMETYPE, "document-format", NULL, "application/pdf")
        || !ippAddBoolean(req, IPP_TAG_OPERATION, "last-document", 1)) {
        ippDelete(req);
        return IPP_STATUS_ERROR_INTERNAL;
    }
    http_status_t code = cupsSendRequest(ctx->http, req, ctx->resource, CUPS_LENGTH_VARIABLE);
    ippDelete(req);
    return code == HTTP_STATUS_CONTINUE ? 0 : last_error();
}

int32_t scoop_print_cups_write(Context *ctx, const char *bytes, int64_t length, int64_t offset, int64_t size) {
    if (offset < 0 || offset >= length || size <= 0 || size > length - offset)
        return IPP_STATUS_ERROR_INTERNAL;
    return cupsWriteRequestData(ctx->http, bytes + offset, (size_t)size) == HTTP_STATUS_CONTINUE
        ? 0 : last_error();
}

int32_t scoop_print_cups_finish(Context *ctx) {
    ipp_t *response = cupsGetResponse(ctx->http, ctx->resource);
    int result = status(ctx, response, 1);
    if (response) ippDelete(response);
    return result;
}

// Do not finish an interrupted chunked upload. Drop its connection before
// checking identity and cancelling the incomplete job on a new connection.
int32_t scoop_print_cups_reconnect(Context *ctx) {
    return connect_server(ctx);
}
