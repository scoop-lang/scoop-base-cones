#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <BasicServicesKit/ohprint.h>
#include <accesstoken/ability_access_control.h>
#include <syscap_ndk.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// Each operation owns its list, current printer and staged PDF. Only the underlying
// OH_Print client is process-wide. This adapter never starts discovery or listeners.
typedef struct {
    Print_StringList ids;
    Print_PrinterInfo *info;
    bool acquired;
    bool listed;
    int error;
    int fd;
    char revision[256];
} HmosContext;

typedef struct {
    const char *name, *location;
    int isDefault, state;
} HmosInfo;

typedef struct {
    const char *medium, *source, *type, *revision;
    int copies, orientations, sides, colors, mediaCount, orientation;
} HmosCaps;

typedef struct {
    const char *id;
    int width, height;
} HmosMedia;

typedef struct {
    int copies, orientation, sides, color;
} HmosOptions;

enum { HM_UNSUPPORTED = -1, HM_UNAVAILABLE = -2, HM_DATA = -3, HM_IO = -4 };
static pthread_mutex_t clientLock = PTHREAD_MUTEX_INITIALIZER;
static unsigned clients;

int scoop_print_hmos_supported(void) {
    return canIUse("SystemCapability.Print.PrintFramework");
}

static int acquire_client(void) {
    if (!scoop_print_hmos_supported()) return HM_UNSUPPORTED;
    if (!OH_AT_CheckSelfPermission("ohos.permission.PRINT")) return PRINT_ERROR_NO_PERMISSION;
    pthread_mutex_lock(&clientLock);
    int result = clients ? PRINT_ERROR_NONE : OH_Print_Init();
    if (result == PRINT_ERROR_NONE) ++clients;
    pthread_mutex_unlock(&clientLock);
    return result;
}

HmosContext *scoop_print_hmos_open(void) {
    HmosContext *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    ctx->fd = -1;
    ctx->error = acquire_client();
    if (ctx->error) return ctx;
    ctx->acquired = true;
    ctx->error = OH_Print_QueryPrinterList(&ctx->ids);
    if (ctx->error) return ctx;
    ctx->listed = true;
    if (ctx->ids.count > INT_MAX || (ctx->ids.count && !ctx->ids.list)) ctx->error = HM_DATA;
    return ctx;
}

void scoop_print_hmos_close(HmosContext *ctx) {
    if (ctx->fd >= 0) close(ctx->fd);
    if (ctx->info) OH_Print_ReleasePrinterInfo(ctx->info);
    if (ctx->listed || ctx->ids.list) OH_Print_ReleasePrinterList(&ctx->ids);
    if (ctx->acquired) {
        pthread_mutex_lock(&clientLock);
        if (--clients == 0) OH_Print_Release();
        pthread_mutex_unlock(&clientLock);
    }
    free(ctx);
}

int scoop_print_hmos_error(HmosContext *ctx) { return ctx->error; }
int scoop_print_hmos_count(HmosContext *ctx) { return (int)ctx->ids.count; }

const char *scoop_print_hmos_id(HmosContext *ctx, int index) {
    if (index < 0 || (uint32_t)index >= ctx->ids.count) return NULL;
    const char *id = ctx->ids.list[index];
    return id && *id ? id : NULL;
}

int scoop_print_hmos_select(HmosContext *ctx, int index) {
    if (ctx->info) {
        OH_Print_ReleasePrinterInfo(ctx->info);
        ctx->info = NULL;
    }
    // Restrict direct printing to already added devices. Never try to connect
    // a caller-provided URI, launch the manager or prompt to install a printer.
    const char *id = scoop_print_hmos_id(ctx, index);
    if (!id) return HM_DATA;
    int status = OH_Print_QueryPrinterInfo(id, &ctx->info);
    if (status) return status;
    if (!ctx->info || !ctx->info->printerId || strcmp(ctx->info->printerId, id))
        return PRINT_ERROR_INVALID_PRINTER;
    return PRINT_ERROR_NONE;
}

HmosInfo scoop_print_hmos_info(HmosContext *ctx) {
    Print_PrinterInfo *p = ctx->info;
    return (HmosInfo){ p->printerName, p->location, p->isDefaultPrinter, (int)p->printerState };
}

HmosCaps scoop_print_hmos_caps(HmosContext *ctx) {
    const Print_PrinterCapability *caps = &ctx->info->capability;
    const Print_DefaultValue *d = &ctx->info->defaultValue;
    // Include defaults passed to StartPrintJob in the preflight comparison.
    snprintf(ctx->revision, sizeof(ctx->revision),
             "%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u",
             d->defaultCopies, (unsigned)d->defaultOrientation, (unsigned)d->defaultDuplexMode,
             (unsigned)d->defaultColorMode, (unsigned)d->defaultPrintQuality,
             d->defaultMargin.leftMargin, d->defaultMargin.topMargin,
             d->defaultMargin.rightMargin, d->defaultMargin.bottomMargin,
             d->defaultResolution.horizontalDpi, d->defaultResolution.verticalDpi);
    HmosCaps out = {
        d->defaultPageSizeId, d->defaultPaperSource, d->defaultMediaType, ctx->revision,
        caps->supportedCopies > 0 && caps->supportedCopies <= INT_MAX ? (int)caps->supportedCopies : 1,
        0, 0, 0, caps->supportedPageSizes && caps->supportedPageSizesCount <= INT_MAX
                  ? (int)caps->supportedPageSizesCount : 0,
        (int)d->defaultOrientation
    };
    for (uint32_t i = 0; caps->supportedOrientations && i < caps->supportedOrientationsCount; ++i) {
        unsigned n = caps->supportedOrientations[i];
        if (n <= ORIENTATION_MODE_LANDSCAPE) out.orientations |= 1 << n;
    }
    for (uint32_t i = 0; caps->supportedDuplexModes && i < caps->supportedDuplexModesCount; ++i) {
        unsigned n = caps->supportedDuplexModes[i];
        if (n <= DUPLEX_MODE_TWO_SIDED_SHORT_EDGE) out.sides |= 1 << n;
    }
    for (uint32_t i = 0; caps->supportedColorModes && i < caps->supportedColorModesCount; ++i) {
        unsigned n = caps->supportedColorModes[i];
        if (n <= COLOR_MODE_COLOR) out.colors |= 1 << n;
    }
    return out;
}

HmosMedia scoop_print_hmos_media(HmosContext *ctx, int index) {
    const Print_PrinterCapability *caps = &ctx->info->capability;
    if (index < 0 || (uint32_t)index >= caps->supportedPageSizesCount || !caps->supportedPageSizes)
        return (HmosMedia){0};
    const Print_PageSize *p = &caps->supportedPageSizes[index];
    if (!p->id || !*p->id || p->width > INT_MAX || p->height > INT_MAX) return (HmosMedia){0};
    return (HmosMedia){ p->id, (int)p->width, (int)p->height };
}

// No pathname, sandbox-wide temporary directory or retained pointer to Scoop storage.
int scoop_print_hmos_write(HmosContext *ctx, const uint8_t *bytes, int64_t length,
                           int64_t offset, int64_t size) {
    if (!bytes || length <= 0 || offset < 0 || offset > length || size <= 0 || size > length - offset)
        return HM_DATA;
    if (ctx->fd < 0) {
        ctx->fd = memfd_create("print.pdf", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        if (ctx->fd < 0) return HM_IO;
    }
    while (size) {
        ssize_t n = write(ctx->fd, bytes + offset, (size_t)size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return HM_IO;
        size -= n;
        offset += n;
    }
    return PRINT_ERROR_NONE;
}

int scoop_print_hmos_submit(HmosContext *ctx, const char *title, const char *medium, HmosOptions options) {
    Print_PrinterInfo *p = ctx->info;
    if (!p || p->printerState == PRINTER_UNAVAILABLE) return HM_UNAVAILABLE;
    if (!OH_AT_CheckSelfPermission("ohos.permission.PRINT")) return PRINT_ERROR_NO_PERMISSION;
    const int seals = F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_WRITE | F_SEAL_SEAL;
    if (ctx->fd < 0 || fcntl(ctx->fd, F_ADD_SEALS, seals) < 0 || lseek(ctx->fd, 0, SEEK_SET) != 0)
        return HM_IO;
    const Print_DefaultValue *d = &p->defaultValue;
    uint32_t fd = (uint32_t)ctx->fd;
    Print_PrintJob job = {
        .jobName = (char *)title,
        .fdList = &fd, .fdListCount = 1,
        .printerId = p->printerId,
        .copyNumber = options.copies > 0 ? (uint32_t)options.copies : d->defaultCopies,
        .paperSource = d->defaultPaperSource,
        .mediaType = d->defaultMediaType,
        .pageSizeId = *medium ? (char *)medium : d->defaultPageSizeId,
        .colorMode = options.color < 0 ? d->defaultColorMode : (Print_ColorMode)options.color,
        .duplexMode = options.sides < 0 ? d->defaultDuplexMode : (Print_DuplexMode)options.sides,
        .resolution = d->defaultResolution,
        .printMargin = d->defaultMargin,
        .orientationMode = options.orientation < 0 ? d->defaultOrientation :
            (Print_OrientationMode)options.orientation,
        .printQuality = d->defaultPrintQuality,
        .documentFormat = DOCUMENT_FORMAT_PDF
    };
    if (!job.copyNumber) job.copyNumber = 1;
    // OpenHarmony marshals the fd via WriteFileDescriptor during the synchronous
    // StartNativePrintJob IPC. The client retains its own fd until after this call.
    return OH_Print_StartPrintJob(&job);
}
