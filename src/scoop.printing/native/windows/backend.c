// A single worker owns a snapshot and its returned strings. No UI, DC or spool job.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winspool.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

typedef struct {
    int32_t state, copies, collate, duplex, color, orientation, paper, direction;
    int32_t media_count, resolution_count;
} WinCaps;

typedef struct { int32_t id, width, height; } WinMedia;
typedef struct { int32_t x, y; } WinResolution;

typedef struct {
    DWORD error, count;
    WCHAR *default_name;
    PRINTER_INFO_4W *printers;
    char *name, *location;
    WinCaps caps;
    WORD *media;
    POINT *sizes, *resolutions;
} WinPrint;

static DWORD last_error(void) {
    DWORD error = GetLastError();
    return error ? error : ERROR_GEN_FAILURE;
}

// Keep incomplete or malformed names from aliasing a different installed queue.
static DWORD copy_name(LPCWSTR input, char **target) {
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input, -1, NULL, 0, NULL, NULL);
    if (size < 1) return last_error();
    char *text = malloc((size_t)size);
    if (!text) return ERROR_OUTOFMEMORY;
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input, -1, text, size, NULL, NULL)) {
        DWORD error = last_error();
        free(text);
        return error;
    }
    free(*target);
    *target = text;
    return ERROR_SUCCESS;
}

static DWORD read_default(WinPrint *ctx) {
    DWORD length = 0;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (GetDefaultPrinterW(ctx->default_name, &length))
            return ctx->default_name && *ctx->default_name ? ERROR_SUCCESS : ERROR_INVALID_DATA;
        DWORD error = last_error();
        if (error == ERROR_FILE_NOT_FOUND) {
            free(ctx->default_name);
            ctx->default_name = NULL;
            return ERROR_SUCCESS;
        }
        if (error != ERROR_INSUFFICIENT_BUFFER) return error;
        if (!length || length > 65536) return ERROR_INVALID_DATA;
        free(ctx->default_name);
        ctx->default_name = calloc(length, sizeof(WCHAR));
        if (!ctx->default_name) return ERROR_OUTOFMEMORY;
    }
    return ERROR_RETRY;
}

// Level 4 uses the installed/connected list without opening every remote printer.
static DWORD list_queues(WinPrint *ctx) {
    DWORD capacity = 0;
    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD needed = 0;
        if (EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, NULL, 4,
                          (LPBYTE)ctx->printers, capacity, &needed, &ctx->count)) {
            if (ctx->count > capacity / sizeof(PRINTER_INFO_4W)) return ERROR_INVALID_DATA;
            return ERROR_SUCCESS;
        }
        DWORD error = last_error();
        if (error != ERROR_INSUFFICIENT_BUFFER) return error;
        if (!needed || needed > 64U * 1024U * 1024U) return ERROR_INVALID_DATA;
        free(ctx->printers);
        ctx->printers = malloc(needed);
        if (!ctx->printers) return ERROR_OUTOFMEMORY;
        capacity = needed;
    }
    return ERROR_RETRY;
}

WinPrint *scoop_print_win_open(void) {
    WinPrint *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    ctx->error = read_default(ctx);
    if (!ctx->error) ctx->error = list_queues(ctx);
    return ctx;
}

void scoop_print_win_close(WinPrint *ctx) {
    free(ctx->resolutions);
    free(ctx->sizes);
    free(ctx->media);
    free(ctx->location);
    free(ctx->name);
    free(ctx->printers);
    free(ctx->default_name);
    free(ctx);
}

int32_t scoop_print_win_error(WinPrint *ctx) { return (int32_t)ctx->error; }
int32_t scoop_print_win_count(WinPrint *ctx) { return (int32_t)ctx->count; }

int32_t scoop_print_win_has_default(WinPrint *ctx) { return ctx->default_name != NULL; }

// The string lasts until the next lookup or the end of this snapshot.
const char *scoop_print_win_name(WinPrint *ctx, int32_t index) {
    if ((DWORD)index >= ctx->count || !ctx->printers[index].pPrinterName) {
        ctx->error = ERROR_INVALID_DATA;
        return NULL;
    }
    ctx->error = copy_name(ctx->printers[index].pPrinterName, &ctx->name);
    return ctx->error ? NULL : ctx->name;
}

int32_t scoop_print_win_default(WinPrint *ctx, int32_t index) {
    return ctx->default_name && (DWORD)index < ctx->count && ctx->printers[index].pPrinterName &&
        CompareStringOrdinal(ctx->printers[index].pPrinterName, -1, ctx->default_name, -1, TRUE) == CSTR_EQUAL;
}

static DWORD printer_details(HANDLE printer, PRINTER_INFO_2W **info) {
    DWORD capacity = 0;
    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD needed = 0;
        if (GetPrinterW(printer, 2, (LPBYTE)*info, capacity, &needed))
            return capacity >= sizeof(**info) ? ERROR_SUCCESS : ERROR_INVALID_DATA;
        DWORD error = last_error();
        if (error != ERROR_INSUFFICIENT_BUFFER) return error;
        if (needed < sizeof(**info) || needed > 64U * 1024U * 1024U) return ERROR_INVALID_DATA;
        free(*info);
        *info = malloc(needed);
        if (!*info) return ERROR_OUTOFMEMORY;
        capacity = needed;
    }
    return ERROR_RETRY;
}

static int32_t queue_state(DWORD status) {
    if (status & (PRINTER_STATUS_OFFLINE | PRINTER_STATUS_NOT_AVAILABLE)) return -1;
    if (status & (PRINTER_STATUS_PAUSED | PRINTER_STATUS_ERROR | PRINTER_STATUS_PENDING_DELETION |
                  PRINTER_STATUS_USER_INTERVENTION | PRINTER_STATUS_PAPER_JAM |
                  PRINTER_STATUS_PAPER_OUT | PRINTER_STATUS_NO_TONER)) return 5;
    if (status & (PRINTER_STATUS_PRINTING | PRINTER_STATUS_PROCESSING | PRINTER_STATUS_BUSY)) return 4;
    return status == 0 ? 3 : 0;
}

static int capability(PRINTER_INFO_2W *info, WORD field, void *output) {
    return DeviceCapabilitiesW(info->pPrinterName, info->pPortName, field, output, info->pDevMode);
}

// DeviceCapabilities has no output-length argument. Reserve the complete WORD code space
// even for a short first reply, then reject changing counts rather than pairing stale lists.
enum { MAX_ENTRIES = 65536 };

static DWORD read_caps(WinPrint *ctx, PRINTER_INFO_2W *info) {
    if (!info->pDevMode) return ERROR_UNKNOWN_PRINTER_DRIVER;
    if (!info->pPrinterName || !info->pPortName) return ERROR_INVALID_DATA;
    WinCaps *caps = &ctx->caps;
    caps->state = queue_state(info->Status);
    if (info->pLocation && *info->pLocation) {
        DWORD error = copy_name(info->pLocation, &ctx->location);
        if (error) return error;
    }
    caps->copies = capability(info, DC_COPIES, NULL);
    caps->collate = capability(info, DC_COLLATE, NULL);
    caps->duplex = capability(info, DC_DUPLEX, NULL);
    caps->color = capability(info, DC_COLORDEVICE, NULL);
    caps->orientation = capability(info, DC_ORIENTATION, NULL);
    if (info->pDevMode->dmFields & DM_PAPERSIZE) caps->paper = info->pDevMode->dmPaperSize;
    if (info->pDevMode->dmFields & DM_ORIENTATION) caps->direction = info->pDevMode->dmOrientation;

    int n = capability(info, DC_PAPERS, NULL);
    if (n > 0 && n <= MAX_ENTRIES && capability(info, DC_PAPERSIZE, NULL) == n) {
        ctx->media = calloc(MAX_ENTRIES, sizeof(WORD));
        ctx->sizes = calloc(MAX_ENTRIES, sizeof(POINT));
        if (!ctx->media || !ctx->sizes) return ERROR_OUTOFMEMORY;
        if (capability(info, DC_PAPERS, ctx->media) == n &&
            capability(info, DC_PAPERSIZE, ctx->sizes) == n)
            caps->media_count = n;
    }
    n = capability(info, DC_ENUMRESOLUTIONS, NULL);
    if (n > 0 && n <= MAX_ENTRIES) {
        ctx->resolutions = calloc(MAX_ENTRIES, sizeof(POINT));
        if (!ctx->resolutions) return ERROR_OUTOFMEMORY;
        if (capability(info, DC_ENUMRESOLUTIONS, ctx->resolutions) == n)
            caps->resolution_count = n;
    }
    return ERROR_SUCCESS;
}

// Only a queue from this enumeration may be opened. Never connect to an arbitrary input string.
int32_t scoop_print_win_inspect(WinPrint *ctx, int32_t index) {
    if ((DWORD)index >= ctx->count) return ERROR_INVALID_INDEX;
    HANDLE printer = NULL;
    if (!OpenPrinterW(ctx->printers[index].pPrinterName, &printer, NULL)) return (int32_t)last_error();
    PRINTER_INFO_2W *info = NULL;
    DWORD error = printer_details(printer, &info);
    if (!error) error = read_caps(ctx, info);
    free(info);
    if (!ClosePrinter(printer) && !error) error = last_error();
    return (int32_t)error;
}

WinCaps scoop_print_win_caps(WinPrint *ctx) { return ctx->caps; }
const char *scoop_print_win_location(WinPrint *ctx) { return ctx->location; }

WinMedia scoop_print_win_media(WinPrint *ctx, int32_t index) {
    if (index < 0 || index >= ctx->caps.media_count) return (WinMedia){0};
    return (WinMedia){ctx->media[index], ctx->sizes[index].x, ctx->sizes[index].y};
}

WinResolution scoop_print_win_resolution(WinPrint *ctx, int32_t index) {
    if (index < 0 || index >= ctx->caps.resolution_count) return (WinResolution){0};
    return (WinResolution){ctx->resolutions[index].x, ctx->resolutions[index].y};
}

// Windows DEVMODE values, with zero meaning absent except for collate (-1).
typedef struct {
    int32_t copies, collate, paper, orientation, sides, color, x_dpi, y_dpi;
} WinOptions;

typedef struct {
    int32_t width, height, left, top, printable_width, printable_height, x_dpi, y_dpi;
} WinGeometry;

static int port_is(LPCWSTR port, LPCWSTR name) {
    size_t n = wcslen(name);
    return _wcsnicmp(port, name, n) == 0 && (port[n] == L'\0' || port[n] == L',');
}

static DWORD unattended(PRINTER_INFO_2W *info) {
    if (!info->pPortName || !*info->pPortName || !info->pDriverName ||
        (info->Attributes & PRINTER_ATTRIBUTE_FAX)) return ERROR_REQUIRES_INTERACTIVE_WINDOWSTATION;
    for (LPCWSTR p = info->pPortName; p; ) {
        if (port_is(p, L"FILE:") || port_is(p, L"PORTPROMPT:") || port_is(p, L"XPSPort:") ||
            port_is(p, L"SHRFAX:") || port_is(p, L"FILE"))
            return ERROR_REQUIRES_INTERACTIVE_WINDOWSTATION;
        p = wcschr(p, L',');
        if (p) ++p;
    }
    if (_wcsicmp(info->pDriverName, L"Microsoft Print To PDF") == 0 ||
        _wcsnicmp(info->pDriverName, L"Microsoft XPS", 13) == 0 ||
        _wcsnicmp(info->pDriverName, L"Send To OneNote", 15) == 0)
        return ERROR_REQUIRES_INTERACTIVE_WINDOWSTATION;
    return ERROR_SUCCESS;
}

static DWORD configure(HANDLE printer, LPWSTR name, WinOptions wanted,
                       DEVMODEW *input, DEVMODEW *output, WinOptions *actual) {
    if (DocumentPropertiesW(NULL, printer, name, input, NULL, DM_OUT_BUFFER) != IDOK)
        return ERROR_INVALID_DATA;
    if (wanted.paper) input->dmFields &= ~(DM_PAPERLENGTH | DM_PAPERWIDTH | DM_FORMNAME);
    // Reject silent driver substitution, including resampling an asymmetric DPI request.
    if (wanted.copies > SHRT_MAX || wanted.paper > SHRT_MAX ||
        wanted.x_dpi > SHRT_MAX || wanted.y_dpi > SHRT_MAX) return ERROR_NOT_SUPPORTED;
#define SET_MODE(flag, field, value, present) \
    if (present) { input->dmFields |= (flag); input->field = (short)(value); }
    SET_MODE(DM_COPIES, dmCopies, wanted.copies, wanted.copies)
    SET_MODE(DM_COLLATE, dmCollate, wanted.collate, wanted.collate >= 0)
    SET_MODE(DM_PAPERSIZE, dmPaperSize, wanted.paper, wanted.paper)
    SET_MODE(DM_ORIENTATION, dmOrientation, wanted.orientation, wanted.orientation)
    SET_MODE(DM_DUPLEX, dmDuplex, wanted.sides, wanted.sides)
    SET_MODE(DM_COLOR, dmColor, wanted.color, wanted.color)
    SET_MODE(DM_PRINTQUALITY, dmPrintQuality, wanted.x_dpi, wanted.x_dpi)
    SET_MODE(DM_YRESOLUTION, dmYResolution, wanted.y_dpi, wanted.y_dpi)
#undef SET_MODE
    if (input->dmFields & DM_SCALE) input->dmScale = 100;
    if (DocumentPropertiesW(NULL, printer, name, output, input, DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK)
        return ERROR_NOT_SUPPORTED;
    if ((output->dmFields & DM_SCALE) && output->dmScale != 100) return ERROR_NOT_SUPPORTED;
#define READ_MODE(flag, field, fallback) ((output->dmFields & (flag)) ? output->field : (fallback))
    *actual = (WinOptions){
        READ_MODE(DM_COPIES, dmCopies, 0), READ_MODE(DM_COLLATE, dmCollate, -1),
        READ_MODE(DM_PAPERSIZE, dmPaperSize, 0), READ_MODE(DM_ORIENTATION, dmOrientation, 0),
        READ_MODE(DM_DUPLEX, dmDuplex, 0), READ_MODE(DM_COLOR, dmColor, 0),
        READ_MODE(DM_PRINTQUALITY, dmPrintQuality, 0), READ_MODE(DM_YRESOLUTION, dmYResolution, 0)
    };
#undef READ_MODE
    if ((wanted.copies && wanted.copies != actual->copies) ||
        (wanted.collate >= 0 && wanted.collate != actual->collate) ||
        (wanted.paper && wanted.paper != actual->paper) ||
        (wanted.orientation && wanted.orientation != actual->orientation) ||
        (wanted.sides && wanted.sides != actual->sides) ||
        (wanted.color && wanted.color != actual->color) ||
        (wanted.x_dpi && wanted.x_dpi != actual->x_dpi) ||
        (wanted.y_dpi && wanted.y_dpi != actual->y_dpi)) return ERROR_NOT_SUPPORTED;
    return ERROR_SUCCESS;
}

typedef struct { HDC dc; WinOptions actual; } WinConfigured;

WinConfigured scoop_print_win_create(WinPrint *ctx, int32_t index, WinOptions settings) {
    WinConfigured result = {0};
    if ((DWORD)index >= ctx->count) {
        ctx->error = ERROR_INVALID_INDEX;
        return result;
    }
    LPWSTR name = ctx->printers[index].pPrinterName;
    HANDLE printer = NULL;
    if (!OpenPrinterW(name, &printer, NULL)) {
        ctx->error = last_error();
        return result;
    }
    PRINTER_INFO_2W *info = NULL;
    DWORD error = printer_details(printer, &info);
    if (!error) error = unattended(info);
    if (!error) {
        LONG size = DocumentPropertiesW(NULL, printer, name, NULL, NULL, 0);
        if (size < (LONG)sizeof(DEVMODEW) || size > 1024 * 1024) {
            error = ERROR_INVALID_DATA;
        } else {
            DEVMODEW *input = calloc(1, size), *output = calloc(1, size);
            if (!input || !output) {
                error = ERROR_OUTOFMEMORY;
            } else {
                error = configure(printer, name, settings, input, output, &result.actual);
                if (!error) {
                    result.dc = CreateDCW(L"WINSPOOL", name, NULL, output);
                    if (!result.dc) error = last_error();
                }
            }
            free(output);
            free(input);
        }
    }
    free(info);
    ClosePrinter(printer);
    ctx->error = error;
    return result;
}

void scoop_print_win_delete(HDC dc) { DeleteDC(dc); }

WinGeometry scoop_print_win_geometry(HDC dc) {
    if (GetDeviceCaps(dc, TECHNOLOGY) != DT_RASPRINTER) return (WinGeometry){0};
    return (WinGeometry){
        GetDeviceCaps(dc, PHYSICALWIDTH), GetDeviceCaps(dc, PHYSICALHEIGHT),
        GetDeviceCaps(dc, PHYSICALOFFSETX), GetDeviceCaps(dc, PHYSICALOFFSETY),
        GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES),
        GetDeviceCaps(dc, LOGPIXELSX), GetDeviceCaps(dc, LOGPIXELSY)
    };
}

typedef struct { int32_t id, error; } WinStart;

WinStart scoop_print_win_start(HDC dc, const char *title) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, NULL, 0);
    if (n <= 0) return (WinStart){0, ERROR_INVALID_DATA};
    WCHAR *name = calloc((size_t)n, sizeof(WCHAR));
    if (!name) return (WinStart){0, ERROR_OUTOFMEMORY};
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, name, n)) {
        free(name);
        return (WinStart){0, ERROR_INVALID_DATA};
    }
    DOCINFOW doc = {0};
    doc.cbSize = sizeof(doc);
    doc.lpszDocName = name;
    SetLastError(0);
    int id = StartDocW(dc, &doc);
    DWORD error = id > 0 ? 0 : last_error();
    free(name);
    return (WinStart){id, (int32_t)error};
}

int32_t scoop_print_win_page_begin(HDC dc) {
    SetLastError(0);
    return StartPage(dc) > 0 ? 0 : (int32_t)last_error();
}
int32_t scoop_print_win_page_end(HDC dc) {
    SetLastError(0);
    return EndPage(dc) > 0 ? 0 : (int32_t)last_error();
}
int32_t scoop_print_win_end(HDC dc) {
    SetLastError(0);
    return EndDoc(dc) > 0 ? 0 : (int32_t)last_error();
}
int32_t scoop_print_win_abort(HDC dc) {
    SetLastError(0);
    return AbortDoc(dc) > 0 ? 0 : (int32_t)last_error();
}

typedef struct {
    int32_t x, y, width, height;
    int32_t columns, rows, skip;
} WinStrip;

int32_t scoop_print_win_strip(HDC dc, WinStrip tile, const void *pixels, int64_t length) {
    if (tile.columns < 1 || tile.rows < 1 || tile.skip < 0 ||
        tile.width < 1 || tile.height < 1 || length < 1 ||
        (int64_t)tile.columns * 4 > length / ((int64_t)tile.rows + tile.skip))
        return ERROR_INVALID_DATA;
    BITMAPINFO bitmap = {0};
    bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmap.bmiHeader.biWidth = tile.columns;
    bitmap.bmiHeader.biHeight = -tile.rows;
    bitmap.bmiHeader.biPlanes = 1;
    bitmap.bmiHeader.biBitCount = 32;
    bitmap.bmiHeader.biCompression = BI_RGB;
    const BYTE *begin = (const BYTE *)pixels + (size_t)tile.skip * tile.columns * 4;
    SetLastError(0);
    int count = StretchDIBits(dc, tile.x, tile.y, tile.width, tile.height,
                              0, 0, tile.columns, tile.rows, begin, &bitmap, DIB_RGB_COLORS, SRCCOPY);
    return count > 0 ? 0 : (int32_t)last_error();
}

typedef struct {
    int64_t submitted;
    int32_t error, status, pages, requested;
} WinJob;

static DWORD job_details(HANDLE printer, DWORD id, JOB_INFO_2W **info) {
    DWORD capacity = 0;
    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD needed = 0;
        if (GetJobW(printer, id, 2, (LPBYTE)*info, capacity, &needed))
            return capacity >= sizeof(**info) ? ERROR_SUCCESS : ERROR_INVALID_DATA;
        DWORD error = last_error();
        if (error != ERROR_INSUFFICIENT_BUFFER) return error;
        if (needed < sizeof(**info) || needed > 64U * 1024U * 1024U) return ERROR_INVALID_DATA;
        free(*info);
        *info = malloc(needed);
        if (!*info) return ERROR_OUTOFMEMORY;
        capacity = needed;
    }
    return ERROR_RETRY;
}

// Capture the UTC submission time before EndDoc. Never delete a reusable ID on its own.
WinJob scoop_print_win_job(WinPrint *ctx, int32_t index, int32_t id,
                           int64_t expected, int32_t remove) {
    WinJob result = {0};
    if ((DWORD)index >= ctx->count || id < 1 || (remove && expected <= 0)) {
        result.error = ERROR_INVALID_PARAMETER;
        return result;
    }
    HANDLE printer = NULL;
    if (!OpenPrinterW(ctx->printers[index].pPrinterName, &printer, NULL)) {
        result.error = (int32_t)last_error();
        return result;
    }
    JOB_INFO_2W *info = NULL;
    DWORD error = job_details(printer, (DWORD)id, &info);
    if (!error) {
        FILETIME submitted;
        if (info->JobId != (DWORD)id || !SystemTimeToFileTime(&info->Submitted, &submitted)) {
            error = ERROR_NOT_FOUND;
        } else {
            result.submitted = (int64_t)(((uint64_t)submitted.dwHighDateTime << 32) |
                                         submitted.dwLowDateTime);
            result.status = (int32_t)info->Status;
            result.pages = (int32_t)info->PagesPrinted;
            if (result.submitted <= 0 || (expected && expected != result.submitted)) {
                error = ERROR_NOT_FOUND;
            } else if (remove && !(info->Status & (JOB_STATUS_PRINTED | JOB_STATUS_DELETED))) {
                result.requested = 1;
                if (!SetJobW(printer, (DWORD)id, 0, NULL, JOB_CONTROL_DELETE))
                    error = last_error();
            }
        }
    }
    free(info);
    ClosePrinter(printer);
    result.error = (int32_t)error;
    return result;
}

// A native panel supplies an already configured printer DC. Inspect only the port.
int32_t scoop_print_win_guard(WinPrint *ctx, int32_t index) {
    if ((DWORD)index >= ctx->count) return ERROR_INVALID_INDEX;
    HANDLE printer = NULL;
    if (!OpenPrinterW(ctx->printers[index].pPrinterName, &printer, NULL)) return (int32_t)last_error();
    PRINTER_INFO_2W *info = NULL;
    DWORD error = printer_details(printer, &info);
    if (!error) error = unattended(info);
    free(info);
    ClosePrinter(printer);
    return (int32_t)error;
}
