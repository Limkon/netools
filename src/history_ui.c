#include "network_tools.h"
#include "history_ui.h"
#include "history.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <stdlib.h>
#include <stdio.h>

static int history_directory(wchar_t* path) {
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, NULL, SHGFP_TYPE_CURRENT, path))) return 0;
    if (wcscat_s(path, MAX_PATH, L"\\NetToolPro") != 0) return 0;
    if (!CreateDirectoryW(path, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;
    if (wcscat_s(path, MAX_PATH, L"\\History") != 0) return 0;
    return CreateDirectoryW(path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}
static int select_path(HWND owner, wchar_t* path, int save) {
    wchar_t directory[MAX_PATH];
    OPENFILENAMEW dialog = {0};
    dialog.lStructSize = sizeof(dialog); dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"NetToolPro 快照 (*.nth)\0*.nth\0\0";
    dialog.lpstrFile = path; dialog.nMaxFile = MAX_PATH; dialog.lpstrDefExt = L"nth";
    dialog.lpstrInitialDir = history_directory(directory) ? directory : NULL;
    dialog.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
}
static int capture(HWND list, unsigned task, int complete, const wchar_t* description, History* h) {
    h->task = task; h->complete = complete != 0;
    h->columns = Header_GetItemCount(ListView_GetHeader(list));
    h->count = ListView_GetItemCount(list);
    if (!task || !h->columns || h->columns > 6 || h->count > HISTORY_MAX_ROWS) return 0;
    h->description = _wcsdup(description ? description : L"");
    h->cells = calloc((size_t)h->count * 6 + 1, sizeof(*h->cells));
    if (!h->description || !h->cells) return 0;
    wchar_t text[513];
    for (unsigned c = 0; c < 6; ++c) {
        text[0] = 0;
        HDITEMW item = {0}; item.mask = HDI_TEXT; item.pszText = text; item.cchTextMax = 513;
        if (c < h->columns) Header_GetItem(ListView_GetHeader(list), c, &item);
        h->headers[c] = _wcsdup(text);
        if (!h->headers[c]) return 0;
    }
    for (unsigned r = 0; r < h->count; ++r) for (unsigned c = 0; c < 6; ++c) {
        text[0] = 0;
        if (c < h->columns) ListView_GetItemText(list, r, c, text, 513);
        h->cells[(size_t)r * 6 + c] = _wcsdup(text);
        if (!h->cells[(size_t)r * 6 + c]) return 0;
    }
    return 1;
}
static void clear_columns(HWND list, unsigned columns, wchar_t* const* names) {
    ListView_DeleteAllItems(list);
    while (ListView_DeleteColumn(list, 0));
    for (unsigned c = 0; c < columns; ++c) {
        LVCOLUMNW col = {0}; col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = names[c]; col.cx = c == 0 ? 200 : 160;
        ListView_InsertColumn(list, c, &col);
    }
}
static void add_row(HWND list, const wchar_t* const* cells, unsigned columns) {
    LVITEMW item = {0}; item.mask = LVIF_TEXT; item.iItem = ListView_GetItemCount(list);
    item.pszText = (wchar_t*)(cells[0] ? cells[0] : L"");
    int r = ListView_InsertItem(list, &item);
    for (unsigned c = 1; c < columns; ++c) ListView_SetItemText(list, r, c, (wchar_t*)(cells[c] ? cells[c] : L""));
}
static void prune_automatic(const wchar_t* directory) {
    wchar_t pattern[MAX_PATH]; swprintf_s(pattern, MAX_PATH, L"%s\\auto_*.nth", directory);
    for (;;) {
        WIN32_FIND_DATAW item; HANDLE search = FindFirstFileW(pattern, &item);
        if (search == INVALID_HANDLE_VALUE) return;
        unsigned count = 0; wchar_t oldest[MAX_PATH] = L"";
        do {
            if (!(item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                ++count;
                if (!*oldest || wcscmp(item.cFileName, oldest) < 0) wcscpy_s(oldest, MAX_PATH, item.cFileName);
            }
        } while (FindNextFileW(search, &item));
        FindClose(search);
        if (count <= 20) return;
        wchar_t path[MAX_PATH]; swprintf_s(path, MAX_PATH, L"%s\\%s", directory, oldest);
        if (!DeleteFileW(path)) return;
    }
}
int history_ui_save(HWND owner, HWND list, unsigned task, int complete, const wchar_t* description, int automatic) {
    wchar_t path[MAX_PATH] = L"", directory[MAX_PATH] = L"";
    if (automatic) {
        if (!history_directory(directory)) return 0;
        SYSTEMTIME now; GetLocalTime(&now);
        swprintf_s(path, MAX_PATH, L"%s\\auto_%04u%02u%02u_%02u%02u%02u_%03u.nth", directory,
            now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
    } else if (!select_path(owner, path, 1)) return 0;
    History h = {0}; FILE* file = NULL;
    int ok = capture(list, task, complete, description, &h);
    wchar_t temporary[MAX_PATH];
    int named = _snwprintf_s(temporary, MAX_PATH, _TRUNCATE, L"%s.tmp", path) >= 0;
    if (ok && named && _wfopen_s(&file, temporary, L"wb") == 0) {
        ok = history_write(file, &h);
        if (fclose(file) != 0) ok = 0;
        if (ok) ok = MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        if (!ok) DeleteFileW(temporary);
    } else ok = 0;
    history_free(&h);
    if (ok && automatic) prune_automatic(directory);
    if (!automatic) MessageBoxW(owner, ok ? L"快照已保存（含任务配置和完成状态）。" : L"保存失败：最多10万行、64MB，请检查目录权限。", L"历史记录", ok ? MB_OK : MB_ICONERROR);
    return ok;
}
static int load(HWND owner, History* h) {
    wchar_t path[MAX_PATH] = L""; FILE* file;
    if (!select_path(owner, path, 0)) return 0;
    if (_wfopen_s(&file, path, L"rb") != 0) return 0;
    int ok = history_read(file, h);
    fclose(file);
    if (!ok) MessageBoxW(owner, L"无法读取快照：格式无效、文件损坏或超过限制。", L"历史记录", MB_ICONERROR);
    return ok;
}
int history_ui_open(HWND owner, HWND list, unsigned* task, int* complete, wchar_t** description) {
    History h = {0};
    if (!load(owner, &h)) return 0;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    clear_columns(list, h.columns, h.headers);
    for (unsigned i = 0; i < h.count; ++i) add_row(list, (const wchar_t* const*)(h.cells + (size_t)i * 6), h.columns);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0); InvalidateRect(list, NULL, TRUE);
    *task = h.task; *complete = h.complete;
    free(*description); *description = h.description; h.description = NULL;
    MessageBoxW(owner, *description, *complete ? L"历史任务配置（完整任务）" : L"历史任务配置（已中止/不完整）", MB_OK);
    history_free(&h);
    return 1;
}
typedef struct { HWND list; unsigned count; int prepared; } DifferenceContext;
static void prepare_differences(DifferenceContext* ctx) {
    if (ctx->prepared) return;
    wchar_t* columns[] = {L"目标", L"键/状态", L"变化", L"历史值", L"当前值", L"说明"};
    clear_columns(ctx->list, 6, columns);
    ctx->prepared = 1;
}
static void summarize(const wchar_t* const* row, wchar_t* out) {
    out[0] = 0;
    if (!row) return;
    for (unsigned c = 1; c < 6; ++c) {
        if (c > 1) wcsncat_s(out, 513, L" / ", _TRUNCATE);
        wcsncat_s(out, 513, row[c] ? row[c] : L"", _TRUNCATE);
    }
}
static void difference(void* arg, const wchar_t* kind, const wchar_t* const* before, const wchar_t* const* after) {
    DifferenceContext* ctx = arg;
    prepare_differences(ctx);
    wchar_t old[513], current[513]; summarize(before, old); summarize(after, current);
    const wchar_t* const* key = after ? after : before;
    const wchar_t* row[] = {key[0], key[1], kind, old, current, L"差异仅代表所选快照，不等于服务已关闭"};
    add_row(ctx->list, row, 6); ++ctx->count;
}
int history_ui_compare(HWND owner, HWND list, unsigned task, int complete, const wchar_t* description) {
    if (task != TASK_PING && task != TASK_SCAN && task != TASK_SINGLE_SCAN && task != TASK_DNS) {
        MessageBoxW(owner, L"历史对比支持批量Ping、端口扫描和DNS结果。", L"历史对比", MB_OK); return 0;
    }
    History before = {0}, current = {0};
    if (!capture(list, task, complete, description, &current)) { history_free(&current); return 0; }
    if (!load(owner, &before)) { history_free(&current); return 0; }
    int ok = 0;
    if (before.task != current.task || before.columns != current.columns) {
        MessageBoxW(owner, L"请选择同一种检测类型和相同列配置的快照。", L"无法对比", MB_ICONWARNING); goto cleanup;
    }
    if (MessageBoxW(owner, L"将历史快照与当前结果对比，并替换结果列表。参数/目标范围不同、已中止任务以及手动删除行均可能造成差异；扫描结果缺失不能直接判定端口关闭。是否继续？", L"确认对比（建议先保存当前快照）", MB_YESNO | MB_DEFBUTTON2) != IDYES) goto cleanup;
    DifferenceContext ctx = {list, 0, 0};
    ok = history_compare(&before, &current, task == TASK_PING ? 1 : task == TASK_DNS ? 4 : 2, difference, &ctx);
    if (ok && !ctx.count) {
        prepare_differences(&ctx);
        const wchar_t* row[] = {L"无差异", L"", L"一致", L"", L"", L"仅比较结果；DNS忽略TTL"}; add_row(list, row, 6);
    }
    if (!ok) MessageBoxW(owner, L"对比失败，可能内存不足。原始结果未更改。", L"历史对比", MB_ICONERROR);
cleanup:
    history_free(&before); history_free(&current);
    return ok;
}
