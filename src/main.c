#include "network_tools.h"
#include "target_parser.h"
#include "history_ui.h"
#include "monitor_stats.h"
#include "app_settings_win.h"
#include <ws2tcpip.h>
#include <process.h>
#include <commdlg.h>
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <shlobj.h>
#include <stdlib.h> 
#include <wchar.h>
#include <stdint.h>

#pragma comment(lib, "comctl32.lib")

#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

// --- 控件 ID 定义 ---
#define ID_BTN_LOCAL_ADAPTERS 138
#define ID_BTN_LOCAL_TCP 139
#define ID_BTN_RESET_SETTINGS 140
#define ID_BTN_MONITOR 128
#define ID_BTN_CERT 129
#define ID_COMBO_DNS_TYPE 130
#define ID_EDIT_DNS_SERVER 131
#define ID_EDIT_INTERVAL 132
#define ID_COMBO_ALERT 133
#define ID_BTN_HISTORY_SAVE 134
#define ID_BTN_HISTORY_OPEN 135
#define ID_BTN_HISTORY_COMPARE 136
#define ID_GRAPH 137
#define ID_EDIT_CONCURRENCY 123
#define ID_BTN_DNS 124
#define ID_BTN_TRACE 125
#define ID_BTN_HTTP 126
#define ID_EDIT_DIAG 127

#define ID_BTN_BROWSE       101
#define ID_RADIO_FILE       102
#define ID_RADIO_TEXT       103
#define ID_EDIT_FILE        104
#define ID_EDIT_TEXT        105
#define ID_EDIT_TIMEOUT     106
#define ID_EDIT_COUNT       107
#define ID_EDIT_PORTS       108

#define ID_EDIT_SINGLE_IP   120
#define ID_EDIT_SINGLE_PORT 121
#define ID_BTN_SINGLE_SCAN  122

#define ID_BTN_PING         109
#define ID_BTN_SCAN         110
#define ID_BTN_EXTRACT      111
#define ID_BTN_PROXY        112
#define ID_BTN_STOP         116 

#define ID_LIST_RESULT      113
#define ID_STATUS_BAR       114
#define ID_BTN_EXPORT       115

// IP归属地复选框
#define ID_CHECK_LOCATION   118

// 右键菜单 ID
#define IDM_COPY            201
#define IDM_SELECT_ALL      202
#define IDM_DEL_OFFLINE     203
#define IDM_DEL_SELECTED    204 
#define IDM_REMOVE_DUPLICATE 205 // [新增] 去重菜单ID

HINSTANCE hInst;
HWND hMainWnd, hList, hStatus;
HWND hEditFile, hEditText, hEditTimeout, hEditCount, hEditPorts;
HWND hEditSingleIp, hEditSinglePort;
HWND hBtnProxy;
int isProxySet = 0;
HANDLE g_taskThread = NULL;
BOOL g_closePending = FALSE;
wchar_t* g_taskDescription = NULL;
int g_taskComplete = 0;
MonitorWindow g_graph = {0};
HFONT hSystemFont = NULL; 
TaskType g_currentTask = 0; 

int g_sortColumn = -1;      
BOOL g_sortAscending = TRUE; 

LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

void EnableDPIAwareness() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef BOOL (WINAPI * SetProcessDPIAwareFunc)();
        SetProcessDPIAwareFunc setDPI = (SetProcessDPIAwareFunc)GetProcAddress(hUser32, "SetProcessDPIAware");
        if (setDPI) setDPI();
    }
}

HFONT GetFixedSystemFont() {
    HDC hdc = GetDC(NULL);
    int logPixelsY = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(NULL, hdc);
    int height = -MulDiv(9, logPixelsY, 72); 
    return CreateFontW(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, 
                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, 
                      DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
}

BOOL CALLBACK EnumChildProcSetFont(HWND hWndChild, LPARAM lParam) {
    SendMessageW(hWndChild, WM_SETFONT, (WPARAM)lParam, TRUE);
    return TRUE;
}

wchar_t* get_alloc_text(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    if (len == 0) return _wcsdup(L"");
    wchar_t* buf = (wchar_t*)malloc((len + 2) * sizeof(wchar_t));
    if (!buf) return NULL;
    GetWindowTextW(hwnd, buf, len + 1);
    return buf;
}

void add_list_row(const wchar_t* pipedData) {
    wchar_t* copy = _wcsdup(pipedData);
    if (!copy) return;
    wchar_t* cell = copy;
    int row = ListView_GetItemCount(hList);
    for (int col = 0; col < 6; ++col) {
        wchar_t* next = wcschr(cell, L'|');
        if (next) *next++ = 0;
        if (col == 0) {
            LVITEMW item = {0};
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.pszText = cell;
            ListView_InsertItem(hList, &item);
        } else ListView_SetItemText(hList, row, col, wcscmp(cell, L"-") ? cell : L"");
        if (!next) break;
        cell = next;
    }
    free(copy);
}

// 列表排序比较回调函数
int CALLBACK CompareListViewItems(LPARAM lParam1, LPARAM lParam2, LPARAM lParamSort) {
    int col = (int)lParamSort; 
    
    wchar_t buf1[64] = {0}, buf2[64] = {0};
    ListView_GetItemText(hList, (int)lParam1, col, buf1, 63);
    ListView_GetItemText(hList, (int)lParam2, col, buf2, 63);

    int result = 0;
    int isNumeric = 0;

    // 判断是否为数值列
    if (g_currentTask == TASK_PING && (col == 2 || col == 3 || col == 4)) {
        isNumeric = 1;
    }
    else if ((g_currentTask == TASK_SCAN || g_currentTask == TASK_SINGLE_SCAN) && col == 1) {
        isNumeric = 1;
    }

    // IP归属地列（文本）将自动进入 else 分支使用 wcscmp 进行字典序排序，因此无需额外修改即可支持排序
    if (isNumeric) {
        if (g_currentTask == TASK_PING) {
             int isInvalid1 = (wcsstr(buf1, L"N/A") || wcsstr(buf1, L"超时") || wcslen(buf1)==0);
             int isInvalid2 = (wcsstr(buf2, L"N/A") || wcsstr(buf2, L"超时") || wcslen(buf2)==0);
             
             if (isInvalid1 && !isInvalid2) result = 1;
             else if (!isInvalid1 && isInvalid2) result = -1;
             else if (isInvalid1 && isInvalid2) result = 0;
             else {
                 double v1 = _wtof(buf1);
                 double v2 = _wtof(buf2);
                 if (v1 > v2) result = 1;
                 else if (v1 < v2) result = -1;
             }
        } else {
            int p1 = _wtoi(buf1);
            int p2 = _wtoi(buf2);
            if (p1 > p2) result = 1;
            else if (p1 < p2) result = -1;
        }
    } else {
        result = wcscmp(buf1, buf2);
    }
    return g_sortAscending ? result : -result;
}

void CopyListViewSelection() {
    int count = ListView_GetSelectedCount(hList);
    if (count == 0) return;
    HWND header = ListView_GetHeader(hList);
    int cols = Header_GetItemCount(header);
    size_t capacity = (size_t)count * ((size_t)cols * 1025 + 2) + 1;
    wchar_t* buffer = (wchar_t*)calloc(capacity, sizeof(wchar_t));
    if (!buffer) return;
    size_t used = 0;
    int item = -1;
    while ((item = ListView_GetNextItem(hList, item, LVNI_SELECTED)) != -1) {
        wchar_t cell[1024];
        for (int i = 0; i < cols; ++i) {
            ListView_GetItemText(hList, item, i, cell, 1024);
            size_t length = wcslen(cell);
            memcpy(buffer + used, cell, length * sizeof(wchar_t));
            used += length;
            if (i < cols - 1) buffer[used++] = L'\t';
        }
        buffer[used++] = L'\r';
        buffer[used++] = L'\n';
    }
    if (OpenClipboard(hMainWnd)) {
        EmptyClipboard();
        size_t size = (wcslen(buffer) + 1) * sizeof(wchar_t);
        HGLOBAL hGlob = GlobalAlloc(GMEM_MOVEABLE, size);
        void* destination = hGlob ? GlobalLock(hGlob) : NULL;
        if (destination) {
            memcpy(destination, buffer, size);
            GlobalUnlock(hGlob);
            if (!SetClipboardData(CF_UNICODETEXT, hGlob)) GlobalFree(hGlob);
        } else if (hGlob) GlobalFree(hGlob);
        CloseClipboard();
    }
    free(buffer);
}

void DeleteOfflineItems() {
    int count = ListView_GetItemCount(hList);
    SendMessage(hList, WM_SETREDRAW, FALSE, 0); 
    for (int i = count - 1; i >= 0; i--) {
        wchar_t status[64];
        ListView_GetItemText(hList, i, 1, status, 64); 
        if (wcsstr(status, L"超时") || wcsstr(status, L"无效")) {
            ListView_DeleteItem(hList, i);
        }
    }
    SendMessage(hList, WM_SETREDRAW, TRUE, 0);
}

void DeleteSelectedItems() {
    int count = ListView_GetItemCount(hList);
    if (count <= 0) return;
    SendMessage(hList, WM_SETREDRAW, FALSE, 0); 
    for (int i = count - 1; i >= 0; i--) {
        if (ListView_GetItemState(hList, i, LVIS_SELECTED) == LVIS_SELECTED) {
            ListView_DeleteItem(hList, i);
        }
    }
    SendMessage(hList, WM_SETREDRAW, TRUE, 0);
}

// [新增] 去除重复项函数
void RemoveDuplicateItems() {
    int count = ListView_GetItemCount(hList);
    if (count <= 1) return;
    if (g_currentTask == TASK_MONITOR) {
        MessageBoxW(hMainWnd, L"持续Ping中的重复样本有统计意义，不能按目标去重。", L"提示", MB_OK); return;
    }
    unsigned columns = (g_currentTask == TASK_SCAN || g_currentTask == TASK_SINGLE_SCAN) ? 2 :
        (g_currentTask == TASK_PING || g_currentTask == TASK_EXTRACT) ? 1 : (unsigned)Header_GetItemCount(ListView_GetHeader(hList));
    if (!columns || columns > 6) return;
    typedef struct { uint64_t hash; int rowPlusOne; } Slot;
    size_t capacity = 1;
    while (capacity < (size_t)count * 2) capacity *= 2;
    Slot* table = calloc(capacity, sizeof(*table));
    unsigned char* duplicate = calloc(count, 1);
    if (!table || !duplicate) { free(table); free(duplicate); return; }
    wchar_t cells[6][513], other[513];
    for (int row = 0; row < count; ++row) {
        uint64_t hash = UINT64_C(14695981039346656037);
        for (unsigned c = 0; c < columns; ++c) {
            ListView_GetItemText(hList, row, c, cells[c], 513);
            for (const wchar_t* text = cells[c]; *text; ++text) { hash ^= (uint16_t)*text; hash *= UINT64_C(1099511628211); }
            hash ^= 0xffff; hash *= UINT64_C(1099511628211);
        }
        size_t at = (size_t)hash & (capacity - 1);
        while (table[at].rowPlusOne) {
            if (table[at].hash == hash) {
                int equal = 1;
                for (unsigned c = 0; equal && c < columns; ++c) {
                    ListView_GetItemText(hList, table[at].rowPlusOne - 1, c, other, 513);
                    equal = !wcscmp(cells[c], other);
                }
                if (equal) { duplicate[row] = 1; break; }
            }
            at = (at + 1) & (capacity - 1);
        }
        if (!duplicate[row]) { table[at].hash = hash; table[at].rowPlusOne = row + 1; }
    }
    SendMessageW(hList, WM_SETREDRAW, FALSE, 0);
    for (int row = count - 1; row >= 0; --row) if (duplicate[row]) ListView_DeleteItem(hList, row);
    SendMessageW(hList, WM_SETREDRAW, TRUE, 0); InvalidateRect(hList, NULL, TRUE);
    free(table); free(duplicate);
    wchar_t message[80]; swprintf_s(message, 80, L"去重完成，剩余 %d 项；DNS和证书按整行匹配。", ListView_GetItemCount(hList));
    MessageBoxW(hMainWnd, message, L"完成", MB_OK);
}

static void write_csv_cell(FILE* fp, const wchar_t* text) {
    fputwc(L'"', fp);
    /* Avoid spreadsheet formula evaluation for untrusted target names. */
    if (wcschr(L"=+-@\t\r", *text) && *text) fputwc(L'\'', fp);
    for (; *text; ++text) {
        if (*text == L'"') fputwc(L'"', fp);
        fputwc(*text, fp);
    }
    fputwc(L'"', fp);
}

void export_csv() {
    wchar_t path[MAX_PATH] = {0};
    OPENFILENAMEW ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hMainWnd;
    ofn.lpstrFilter = L"CSV Files (*.csv)\0*.csv\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT;
    
    if (GetSaveFileNameW(&ofn)) {
        FILE* fp;
        if (_wfopen_s(&fp, path, L"w, ccs=UTF-8") == 0) { 
            int rowCount = ListView_GetItemCount(hList);
            HWND hHeader = ListView_GetHeader(hList);
            int colCount = Header_GetItemCount(hHeader);
            wchar_t buf[1024];
            for (int j = 0; j < colCount; j++) {
                HDITEMW hdi = { HDI_TEXT, 0, buf, NULL, 255, 0 };
                Header_GetItem(hHeader, j, &hdi);
                if (j) fputwc(L',', fp);
                write_csv_cell(fp, buf);
            }
            fwprintf(fp, L"\n");
            for (int i = 0; i < rowCount; i++) {
                for (int j = 0; j < colCount; j++) {
                    ListView_GetItemText(hList, i, j, buf, sizeof(buf)/sizeof(wchar_t));
                    if (j) fputwc(L',', fp);
                    write_csv_cell(fp, buf);
                }
                fwprintf(fp, L"\n");
            }
            fclose(fp);
            MessageBoxW(hMainWnd, L"文件导出成功！", L"成功", MB_OK);
        }
    }
}

static void apply_preferences(const AppSettings* s) {
    SetDlgItemInt(hMainWnd, ID_EDIT_TIMEOUT, s->timeoutMs, FALSE);
    SetDlgItemInt(hMainWnd, ID_EDIT_COUNT, s->retryCount, FALSE);
    SetDlgItemInt(hMainWnd, ID_EDIT_CONCURRENCY, s->concurrency, FALSE);
    SetDlgItemInt(hMainWnd, ID_EDIT_INTERVAL, s->intervalMs, FALSE);
    SetDlgItemTextW(hMainWnd, ID_EDIT_PORTS, s->ports);
    SetDlgItemTextW(hMainWnd, ID_EDIT_SINGLE_PORT, s->singlePorts);
    SetDlgItemTextW(hMainWnd, ID_EDIT_DNS_SERVER, s->dnsServer);
    SendDlgItemMessageW(hMainWnd, ID_COMBO_DNS_TYPE, CB_SETCURSEL, s->dnsSelection, 0);
    SendDlgItemMessageW(hMainWnd, ID_COMBO_ALERT, CB_SETCURSEL, s->alertSelection, 0);
    CheckDlgButton(hMainWnd, ID_CHECK_LOCATION, s->showLocation ? BST_CHECKED : BST_UNCHECKED);
}
static int save_preferences(void) {
    AppSettings s; app_settings_defaults(&s);
    s.timeoutMs = GetDlgItemInt(hMainWnd, ID_EDIT_TIMEOUT, NULL, FALSE);
    s.retryCount = GetDlgItemInt(hMainWnd, ID_EDIT_COUNT, NULL, FALSE);
    s.concurrency = GetDlgItemInt(hMainWnd, ID_EDIT_CONCURRENCY, NULL, FALSE);
    s.intervalMs = GetDlgItemInt(hMainWnd, ID_EDIT_INTERVAL, NULL, FALSE);
    s.dnsSelection = (unsigned)SendDlgItemMessageW(hMainWnd, ID_COMBO_DNS_TYPE, CB_GETCURSEL, 0, 0);
    s.alertSelection = (unsigned)SendDlgItemMessageW(hMainWnd, ID_COMBO_ALERT, CB_GETCURSEL, 0, 0);
    s.showLocation = IsDlgButtonChecked(hMainWnd, ID_CHECK_LOCATION) == BST_CHECKED;
    GetDlgItemTextW(hMainWnd, ID_EDIT_PORTS, s.ports, 512);
    GetDlgItemTextW(hMainWnd, ID_EDIT_SINGLE_PORT, s.singlePorts, 512);
    GetDlgItemTextW(hMainWnd, ID_EDIT_DNS_SERVER, s.dnsServer, 64);
    return app_settings_save(HKEY_CURRENT_USER, APP_PREFERENCES_KEY, &s);
}

void start_task(TaskType type) {
    if (g_taskThread) {
        MessageBoxW(hMainWnd, L"请先中止或等待当前任务完成。", L"任务运行中", MB_OK);
        return;
    }
    reset_stop_task();
    g_sortColumn = -1;
    g_sortAscending = TRUE;

    ThreadParams* p = (ThreadParams*)malloc(sizeof(ThreadParams));
    if (!p) return;
    memset(p, 0, sizeof(ThreadParams));

    int localTask = type == TASK_LOCAL_ADAPTERS || type == TASK_LOCAL_TCP;
    p->task = type;
    p->hwndNotify = hMainWnd;
    p->concurrency = GetDlgItemInt(hMainWnd, ID_EDIT_CONCURRENCY, NULL, FALSE);
    p->retryCount = GetDlgItemInt(hMainWnd, ID_EDIT_COUNT, NULL, FALSE);
    p->timeoutMs = GetDlgItemInt(hMainWnd, ID_EDIT_TIMEOUT, NULL, FALSE);
    
    p->intervalMs = GetDlgItemInt(hMainWnd, ID_EDIT_INTERVAL, NULL, FALSE);
    GetDlgItemTextW(hMainWnd, ID_EDIT_DNS_SERVER, p->dnsServer, 64);
    static const unsigned short dnsTypes[] = {0, 1, 28, 5, 15, 16, 2, 6};
    LRESULT selected = SendDlgItemMessageW(hMainWnd, ID_COMBO_DNS_TYPE, CB_GETCURSEL, 0, 0);
    p->dnsType = selected >= 0 && selected < 8 ? dnsTypes[selected] : 0;
    selected = SendDlgItemMessageW(hMainWnd, ID_COMBO_ALERT, CB_GETCURSEL, 0, 0);
    p->alertDays = selected == 0 ? 7 : selected == 1 ? 15 : 30;
    if (type == TASK_DNS && *p->dnsServer) {
        struct in_addr server;
        if (InetPtonW(AF_INET, p->dnsServer, &server) != 1) {
            MessageBoxW(hMainWnd, L"自定义DNS服务器请输入IPv4地址；留空只查询系统DNS。", L"参数无效", MB_ICONWARNING);
            free_thread_params(p); return;
        }
    }
    if (type == TASK_MONITOR && (p->intervalMs < 200 || p->intervalMs > 60000)) {
        MessageBoxW(hMainWnd, L"持续Ping的间隔范围为200-60000毫秒。", L"参数无效", MB_ICONWARNING);
        free_thread_params(p); return;
    }

    // 获取归属地复选框状态
    p->showLocation = (IsDlgButtonChecked(hMainWnd, ID_CHECK_LOCATION) == BST_CHECKED);

    if (localTask) {
        p->targetInput = _wcsdup(L"本机（只读快照）");
    } else if (type == TASK_DNS || type == TASK_TRACE || type == TASK_HTTP || type == TASK_CERT || type == TASK_MONITOR) {
        p->targetInput = get_alloc_text(GetDlgItem(hMainWnd, ID_EDIT_DIAG));
    } else if (type == TASK_SINGLE_SCAN) {
        p->targetInput = get_alloc_text(hEditSingleIp); 
        p->portsInput = get_alloc_text(hEditSinglePort);
    } else {
        p->portsInput = get_alloc_text(hEditPorts);
        if (IsDlgButtonChecked(hMainWnd, ID_RADIO_FILE)) {
            wchar_t* path = get_alloc_text(hEditFile);
            FILE* f;
            if (_wfopen_s(&f, path, L"rb") == 0) {
                if (fseek(f, 0, SEEK_END) != 0) { fclose(f); free(path); free_thread_params(p); return; }
                long sz = ftell(f);
                if (sz < 0 || sz > 4 * 1024 * 1024) {
                    fclose(f); free(path); free_thread_params(p);
                    MessageBoxW(hMainWnd, L"文件读取失败或超过4MB。", L"错误", MB_ICONERROR); return;
                }
                rewind(f);
                char* buffer = (char*)malloc((size_t)sz + 1);
                if (!buffer) { fclose(f); free(path); free_thread_params(p); return; }
                size_t read = fread(buffer, 1, (size_t)sz, f);
                fclose(f);
                buffer[read] = 0;
                UINT codePage = CP_UTF8;
                int wlen = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, buffer, -1, NULL, 0);
                if (!wlen) { codePage = CP_ACP; wlen = MultiByteToWideChar(codePage, 0, buffer, -1, NULL, 0); }
                p->targetInput = wlen ? (wchar_t*)calloc(wlen, sizeof(wchar_t)) : NULL;
                if (p->targetInput) MultiByteToWideChar(codePage, 0, buffer, -1, p->targetInput, wlen);
                free(buffer);
            } else {
                p->targetInput = _wcsdup(L"");
                MessageBoxW(hMainWnd, L"无法读取文件，请检查路径。", L"错误", MB_ICONERROR);
            }
            free(path);
        } else {
            p->targetInput = get_alloc_text(hEditText);
        }
    }

    if (!p->targetInput || !*p->targetInput || (!localTask && (p->timeoutMs < 100 || p->timeoutMs > 30000 ||
        p->retryCount < 1 || p->retryCount > 100 || p->concurrency < 1 || p->concurrency > 32))) {
        MessageBoxW(hMainWnd, L"请输入目标；超时100-30000ms，Ping次数1-100，并发数1-32。", L"参数无效", MB_ICONWARNING);
        free_thread_params(p); return;
    }
    if (!localTask && type != TASK_EXTRACT && type != TASK_HTTP && type != TASK_CERT) {
        int count = 0, portsCount = 1;
        wchar_t** targets = split_hosts(p->targetInput, &count);
        if (type == TASK_MONITOR && count == 1) {
            wchar_t* target = _wcsdup(targets[0]);
            if (!target) { free_string_list(targets, count); free_thread_params(p); return; }
            free(p->targetInput); p->targetInput = target;
        }
        free_string_list(targets, count > 0 ? count : 0);
        if (type == TASK_SCAN || type == TASK_SINGLE_SCAN) {
            int* ports = parse_ports(p->portsInput, &portsCount);
            free(ports);
        }
        if ((type == TASK_MONITOR && count != 1) || count <= 0 || portsCount <= 0 || (long long)count * portsCount > 1000000) {
            MessageBoxW(hMainWnd, L"目标输入无效或超过4096项；端口须为1-65535；每次最多100万个检测项。", L"参数无效", MB_ICONWARNING);
            free_thread_params(p); return;
        }
        if (count > 256 || (long long)count * portsCount > 4096) {
            if (MessageBoxW(hMainWnd, L"本次检测范围较大。请确认仅检测您拥有或获授权的目标，是否继续？", L"确认批量检测", MB_YESNO | MB_DEFBUTTON2) != IDYES) {
                free_thread_params(p); return;
            }
        }
    }
    size_t descriptionSize = wcslen(p->targetInput) + (p->portsInput ? wcslen(p->portsInput) : 0) + 1024;
    wchar_t* description = calloc(descriptionSize, sizeof(wchar_t));
    if (!description) { free_thread_params(p); return; }
    SYSTEMTIME now; GetLocalTime(&now);
    swprintf_s(description, descriptionSize,
        L"任务开始：%04u-%02u-%02u %02u:%02u:%02u\r\n类型：%d；超时：%dms；次数：%d；并发：%d；归属地：%d\r\nDNS类型：%u；DNS服务器：%s；间隔：%dms；证书提醒：%d天\r\n端口：%s\r\n目标：\r\n%s",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, type, p->timeoutMs,
        p->retryCount, p->concurrency, p->showLocation, p->dnsType, p->dnsServer, p->intervalMs, p->alertDays,
        p->portsInput ? p->portsInput : L"", p->targetInput);
    free(g_taskDescription); g_taskDescription = description;
    g_taskComplete = 0;
    memset(&g_graph, 0, sizeof(g_graph)); InvalidateRect(GetDlgItem(hMainWnd, ID_GRAPH), NULL, TRUE);
    g_currentTask = type;
    unsigned int (__stdcall *entry)(void*) = NULL;
    ListView_DeleteAllItems(hList);
    while(ListView_DeleteColumn(hList, 0));

    if (type == TASK_PING) {
        int colIdx = 0;
        wchar_t* cols[] = {L"目标地址", L"状态", L"平均延迟(ms)", L"丢包率(%)", L"TTL"};
        for(int i=0; i<5; i++) {
            LVCOLUMNW lvc = {0}; lvc.mask = LVCF_TEXT | LVCF_WIDTH; lvc.pszText = cols[i]; lvc.cx = (i==0?180:100);
            ListView_InsertColumn(hList, colIdx++, &lvc);
        }
        if (p->showLocation) {
            LVCOLUMNW lvc = {0}; lvc.mask = LVCF_TEXT | LVCF_WIDTH; lvc.pszText = L"归属地"; lvc.cx = 200;
            ListView_InsertColumn(hList, colIdx++, &lvc);
        }
        entry = thread_ping;
    } 
    else if (type == TASK_SCAN) {
        int colIdx = 0;
        wchar_t* cols[] = {L"目标地址", L"端口", L"状态"};
        for(int i=0; i<3; i++) {
            LVCOLUMNW lvc = {0}; lvc.mask = LVCF_TEXT | LVCF_WIDTH; lvc.pszText = cols[i]; lvc.cx = (i==0?200:100);
            ListView_InsertColumn(hList, colIdx++, &lvc);
        }
        if (p->showLocation) {
            LVCOLUMNW lvc = {0}; lvc.mask = LVCF_TEXT | LVCF_WIDTH; lvc.pszText = L"归属地"; lvc.cx = 200;
            ListView_InsertColumn(hList, colIdx++, &lvc);
        }
        entry = thread_port_scan;
    } 
    else if (type == TASK_EXTRACT) {
        LVCOLUMNW lvc = {0}; lvc.mask = LVCF_TEXT|LVCF_WIDTH; lvc.pszText = L"提取到的IP地址"; lvc.cx = 300;
        ListView_InsertColumn(hList, 0, &lvc);
        if (p->showLocation) {
            LVCOLUMNW lvc2 = {0}; lvc2.mask = LVCF_TEXT | LVCF_WIDTH; lvc2.pszText = L"归属地"; lvc2.cx = 200;
            ListView_InsertColumn(hList, 1, &lvc2);
        }
        entry = thread_extract_ip;
    }
    else if (type == TASK_SINGLE_SCAN) {
        int colIdx = 0;
        wchar_t* cols[] = {L"目标地址", L"开放端口", L"服务/备注"};
        for(int i=0; i<3; i++) {
            LVCOLUMNW lvc = {0}; lvc.mask = LVCF_TEXT|LVCF_WIDTH; lvc.pszText = cols[i]; lvc.cx = (i==0?150:100);
            ListView_InsertColumn(hList, colIdx++, &lvc);
        }
        if (p->showLocation) {
            LVCOLUMNW lvc = {0}; lvc.mask = LVCF_TEXT | LVCF_WIDTH; lvc.pszText = L"归属地"; lvc.cx = 200;
            ListView_InsertColumn(hList, colIdx++, &lvc);
        }
        entry = thread_single_scan;
    } else {
        wchar_t* dns[] = {L"目标", L"记录类型", L"记录值", L"DNS来源", L"TTL(秒)", L"记录名称/备注"};
        wchar_t* trace[] = {L"目标", L"跳数", L"路由地址", L"延迟", L"状态"};
        wchar_t* http[] = {L"目标", L"HTTP状态码", L"耗时", L"协议", L"备注"};
        wchar_t* monitor[] = {L"目标", L"时间", L"RTT(ms)", L"窗口最小/平均/最大(ms)", L"窗口丢包率", L"窗口抖动(ms)"};
        wchar_t* cert[] = {L"目标", L"证书字段", L"值", L"校验/提醒", L"备注", L""};
        wchar_t* adapters[] = {L"适配器", L"属性", L"值", L"连接状态", L"接口索引", L"说明"};
        wchar_t* tcp[] = {L"本地端点", L"远端端点", L"状态", L"PID", L"进程", L"协议"};
        wchar_t** cols = type == TASK_LOCAL_ADAPTERS ? adapters : type == TASK_LOCAL_TCP ? tcp : type == TASK_DNS ? dns : type == TASK_TRACE ? trace : type == TASK_MONITOR ? monitor : type == TASK_CERT ? cert : http;
        int columns = localTask || type == TASK_DNS || type == TASK_MONITOR ? 6 : 5;
        for (int i = 0; i < columns; ++i) {
            LVCOLUMNW col = {0}; col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.pszText = cols[i]; col.cx = i == 0 ? 220 : 150;
            ListView_InsertColumn(hList, i, &col);
        }
        entry = localTask ? thread_local_info : type == TASK_MONITOR ? thread_monitor : thread_diagnostics;
    }
    g_taskThread = (HANDLE)_beginthreadex(NULL, 0, entry, p, 0, NULL);
    if (!g_taskThread) {
        free_thread_params(p);
        MessageBoxW(hMainWnd, L"无法启动任务线程。", L"错误", MB_ICONERROR);
    }

}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow) {
    hInst = hInstance;
    EnableDPIAwareness();

    WSADATA wsa;
    WSAStartup(MAKEWORD(2,2), &wsa);
    
    INITCOMMONCONTROLSEX ic = {sizeof(INITCOMMONCONTROLSEX), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&ic); 

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); // 灰色背景
    wc.lpszClassName = L"NetToolProClass";
    wc.hIcon = LoadIcon(hInstance, L"IDI_MAIN_ICON"); 
    wc.hIconSm = wc.hIcon;
    
    RegisterClassExW(&wc);

    hMainWnd = CreateWindowExW(WS_EX_ACCEPTFILES, 
        L"NetToolProClass", L"多功能网络工具", 
        WS_OVERLAPPEDWINDOW, 
        CW_USEDEFAULT, CW_USEDEFAULT, 920, 940, NULL, NULL, hInstance, NULL);

    ShowWindow(hMainWnd, nCmdShow);
    UpdateWindow(hMainWnd);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    free(g_taskDescription);
    if (hSystemFont) DeleteObject(hSystemFont);
    WSACleanup();
    return (int)msg.wParam;
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        {
            hMainWnd = hWnd;
            hSystemFont = GetFixedSystemFont();

            int grp1Y = 10;
            CreateWindowW(L"BUTTON", L"批量任务设置", WS_CHILD|WS_VISIBLE|BS_GROUPBOX, 10, grp1Y, 880, 230, hWnd, NULL, hInst, NULL);
            
            CreateWindowW(L"BUTTON", L"从文件:", WS_CHILD|WS_VISIBLE|BS_AUTORADIOBUTTON, 30, grp1Y+25, 80, 20, hWnd, (HMENU)ID_RADIO_FILE, hInst, NULL);
            hEditFile = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL, 110, grp1Y+23, 300, 23, hWnd, (HMENU)ID_EDIT_FILE, hInst, NULL);
            CreateWindowW(L"BUTTON", L"浏览...", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 420, grp1Y+23, 60, 23, hWnd, (HMENU)ID_BTN_BROWSE, hInst, NULL);
            CheckDlgButton(hWnd, ID_RADIO_FILE, BST_CHECKED);
            CreateWindowW(L"BUTTON", L"本机网络", WS_CHILD|WS_VISIBLE, 500, grp1Y+23, 100, 23, hWnd, (HMENU)ID_BTN_LOCAL_ADAPTERS, hInst, NULL);
            CreateWindowW(L"BUTTON", L"TCP连接", WS_CHILD|WS_VISIBLE, 610, grp1Y+23, 100, 23, hWnd, (HMENU)ID_BTN_LOCAL_TCP, hInst, NULL);
            CreateWindowW(L"BUTTON", L"恢复默认参数", WS_CHILD|WS_VISIBLE, 730, grp1Y+23, 120, 23, hWnd, (HMENU)ID_BTN_RESET_SETTINGS, hInst, NULL);

            CreateWindowW(L"BUTTON", L"粘贴文本:", WS_CHILD|WS_VISIBLE|BS_AUTORADIOBUTTON, 30, grp1Y+55, 80, 20, hWnd, (HMENU)ID_RADIO_TEXT, hInst, NULL);
            hEditText = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD|WS_VISIBLE|WS_VSCROLL|ES_MULTILINE|ES_WANTRETURN, 110, grp1Y+55, 370, 90, hWnd, (HMENU)ID_EDIT_TEXT, hInst, NULL);

            CreateWindowW(L"STATIC", L"超时(ms):", WS_CHILD|WS_VISIBLE, 500, grp1Y+55, 90, 20, hWnd, NULL, hInst, NULL);
            hEditTimeout = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1000", WS_CHILD|WS_VISIBLE|ES_NUMBER, 600, grp1Y+53, 60, 23, hWnd, (HMENU)ID_EDIT_TIMEOUT, hInst, NULL);
            
            CreateWindowW(L"STATIC", L"Ping次数:", WS_CHILD|WS_VISIBLE, 500, grp1Y+85, 90, 20, hWnd, NULL, hInst, NULL);
            hEditCount = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"5", WS_CHILD|WS_VISIBLE|ES_NUMBER, 600, grp1Y+83, 60, 23, hWnd, (HMENU)ID_EDIT_COUNT, hInst, NULL);

            CreateWindowW(L"STATIC", L"并发(1-32):", WS_CHILD|WS_VISIBLE, 700, grp1Y+55, 85, 20, hWnd, NULL, hInst, NULL);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"8", WS_CHILD|WS_VISIBLE|ES_NUMBER, 790, grp1Y+53, 60, 23, hWnd, (HMENU)ID_EDIT_CONCURRENCY, hInst, NULL);

            // IP 归属地复选框 - 默认不勾选 (BST_UNCHECKED)
            CreateWindowW(L"BUTTON", L"显示 IP 归属地 (需 qqwry.dat)", WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX, 500, grp1Y+120, 200, 20, hWnd, (HMENU)ID_CHECK_LOCATION, hInst, NULL);
            CheckDlgButton(hWnd, ID_CHECK_LOCATION, BST_UNCHECKED); 

            CreateWindowW(L"STATIC", L"批量扫描端口:", WS_CHILD|WS_VISIBLE, 30, grp1Y+160, 90, 20, hWnd, NULL, hInst, NULL);
            hEditPorts = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"80,443,8080,1433,3306,3389", WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL, 120, grp1Y+158, 750, 23, hWnd, (HMENU)ID_EDIT_PORTS, hInst, NULL);

            int btnY = grp1Y + 195;
            CreateWindowW(L"BUTTON", L"开始批量 Ping", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 30, btnY, 120, 30, hWnd, (HMENU)ID_BTN_PING, hInst, NULL);
            CreateWindowW(L"BUTTON", L"批量端口扫描", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 160, btnY, 120, 30, hWnd, (HMENU)ID_BTN_SCAN, hInst, NULL);
            CreateWindowW(L"BUTTON", L"从文本提取IP/域名", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 290, btnY, 120, 30, hWnd, (HMENU)ID_BTN_EXTRACT, hInst, NULL);
            CreateWindowW(L"BUTTON", L"中止任务", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 420, btnY, 100, 30, hWnd, (HMENU)ID_BTN_STOP, hInst, NULL);
            
            hBtnProxy = CreateWindowW(L"BUTTON", L"设置系统代理", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 530, btnY, 100, 30, hWnd, (HMENU)ID_BTN_PROXY, hInst, NULL);

            int grp2Y = 250;
            CreateWindowW(L"BUTTON", L"单个扫描 / 网络诊断", WS_CHILD|WS_VISIBLE|BS_GROUPBOX, 10, grp2Y, 880, 180, hWnd, NULL, hInst, NULL);
            
            CreateWindowW(L"STATIC", L"目标IP:", WS_CHILD|WS_VISIBLE, 30, grp2Y+25, 50, 20, hWnd, NULL, hInst, NULL);
            hEditSingleIp = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"127.0.0.1", WS_CHILD|WS_VISIBLE, 85, grp2Y+23, 120, 23, hWnd, (HMENU)ID_EDIT_SINGLE_IP, hInst, NULL);
            
            CreateWindowW(L"STATIC", L"端口范围:", WS_CHILD|WS_VISIBLE, 220, grp2Y+25, 60, 20, hWnd, NULL, hInst, NULL);
            hEditSinglePort = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1-1024, 3306, 8080", WS_CHILD|WS_VISIBLE, 285, grp2Y+23, 300, 23, hWnd, (HMENU)ID_EDIT_SINGLE_PORT, hInst, NULL);
            
            CreateWindowW(L"BUTTON", L"扫描指定目标", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 600, grp2Y+20, 120, 30, hWnd, (HMENU)ID_BTN_SINGLE_SCAN, hInst, NULL);

            CreateWindowW(L"STATIC", L"域名/URL:", WS_CHILD|WS_VISIBLE, 30, grp2Y+68, 70, 20, hWnd, NULL, hInst, NULL);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"example.com", WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL, 105, grp2Y+65, 360, 23, hWnd, (HMENU)ID_EDIT_DIAG, hInst, NULL);
            CreateWindowW(L"BUTTON", L"DNS查询", WS_CHILD|WS_VISIBLE, 480, grp2Y+62, 100, 28, hWnd, (HMENU)ID_BTN_DNS, hInst, NULL);
            CreateWindowW(L"BUTTON", L"路由追踪", WS_CHILD|WS_VISIBLE, 590, grp2Y+62, 100, 28, hWnd, (HMENU)ID_BTN_TRACE, hInst, NULL);
            CreateWindowW(L"BUTTON", L"HTTP/HTTPS", WS_CHILD|WS_VISIBLE, 700, grp2Y+62, 120, 28, hWnd, (HMENU)ID_BTN_HTTP, hInst, NULL);

            CreateWindowW(L"STATIC", L"DNS类型:", WS_CHILD|WS_VISIBLE, 30, grp2Y+103, 65, 20, hWnd, NULL, hInst, NULL);
            HWND dnsCombo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL, 100, grp2Y+99, 100, 220, hWnd, (HMENU)ID_COMBO_DNS_TYPE, hInst, NULL);
            const wchar_t* dnsOptions[] = {L"常用全部", L"A", L"AAAA", L"CNAME", L"MX", L"TXT", L"NS", L"SOA"};
            for (int i = 0; i < 8; ++i) SendMessageW(dnsCombo, CB_ADDSTRING, 0, (LPARAM)dnsOptions[i]);
            SendMessageW(dnsCombo, CB_SETCURSEL, 0, 0);
            CreateWindowW(L"STATIC", L"对比DNS(IPv4):", WS_CHILD|WS_VISIBLE, 215, grp2Y+103, 105, 20, hWnd, NULL, hInst, NULL);
            HWND dnsServer = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL, 325, grp2Y+99, 140, 23, hWnd, (HMENU)ID_EDIT_DNS_SERVER, hInst, NULL);
            SendMessageW(dnsServer, EM_SETLIMITTEXT, 63, 0);
            CreateWindowW(L"STATIC", L"证书提醒:", WS_CHILD|WS_VISIBLE, 480, grp2Y+103, 70, 20, hWnd, NULL, hInst, NULL);
            HWND alertCombo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST, 550, grp2Y+99, 90, 130, hWnd, (HMENU)ID_COMBO_ALERT, hInst, NULL);
            SendMessageW(alertCombo, CB_ADDSTRING, 0, (LPARAM)L"7天");
            SendMessageW(alertCombo, CB_ADDSTRING, 0, (LPARAM)L"15天");
            SendMessageW(alertCombo, CB_ADDSTRING, 0, (LPARAM)L"30天");
            SendMessageW(alertCombo, CB_SETCURSEL, 2, 0);
            CreateWindowW(L"BUTTON", L"HTTPS证书", WS_CHILD|WS_VISIBLE, 700, grp2Y+97, 120, 28, hWnd, (HMENU)ID_BTN_CERT, hInst, NULL);
            CreateWindowW(L"STATIC", L"Ping间隔(ms):", WS_CHILD|WS_VISIBLE, 30, grp2Y+140, 95, 20, hWnd, NULL, hInst, NULL);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1000", WS_CHILD|WS_VISIBLE|ES_NUMBER, 125, grp2Y+136, 75, 23, hWnd, (HMENU)ID_EDIT_INTERVAL, hInst, NULL);
            CreateWindowW(L"BUTTON", L"持续Ping", WS_CHILD|WS_VISIBLE, 215, grp2Y+134, 100, 28, hWnd, (HMENU)ID_BTN_MONITOR, hInst, NULL);
            CreateWindowW(L"BUTTON", L"保存快照", WS_CHILD|WS_VISIBLE, 370, grp2Y+134, 120, 28, hWnd, (HMENU)ID_BTN_HISTORY_SAVE, hInst, NULL);
            CreateWindowW(L"BUTTON", L"打开历史", WS_CHILD|WS_VISIBLE, 510, grp2Y+134, 120, 28, hWnd, (HMENU)ID_BTN_HISTORY_OPEN, hInst, NULL);
            CreateWindowW(L"BUTTON", L"对比历史", WS_CHILD|WS_VISIBLE, 650, grp2Y+134, 120, 28, hWnd, (HMENU)ID_BTN_HISTORY_COMPARE, hInst, NULL);
            CreateWindowW(L"STATIC", L"", WS_CHILD|WS_VISIBLE|SS_OWNERDRAW, 10, 435, 880, 75, hWnd, (HMENU)ID_GRAPH, hInst, NULL);

            CreateWindowW(L"STATIC", L"运行结果 (右键可复制/全选):", WS_CHILD|WS_VISIBLE, 10, 515, 350, 20, hWnd, NULL, hInst, NULL);
            
            // 列表
            hList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", 
                WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_SHOWSELALWAYS, 
                10, 535, 880, 320, hWnd, (HMENU)ID_LIST_RESULT, hInst, NULL);
            ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

            CreateWindowW(L"BUTTON", L"导出结果为 CSV", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON, 10, 670, 120, 25, hWnd, (HMENU)ID_BTN_EXPORT, hInst, NULL);
            
            hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"就绪 - 支持拖拽文件输入", WS_CHILD|WS_VISIBLE|SBARS_SIZEGRIP, 0, 0, 0, 0, hWnd, (HMENU)ID_STATUS_BAR, hInst, NULL);

            SendMessageW(hEditPorts, EM_SETLIMITTEXT, 511, 0);
            SendMessageW(hEditSinglePort, EM_SETLIMITTEXT, 511, 0);
            AppSettings preferences;
            int loaded = app_settings_load(HKEY_CURRENT_USER, APP_PREFERENCES_KEY, &preferences);
            apply_preferences(&preferences);
            if (!loaded) SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)L"参数记录无效或无法读取，已使用默认参数。");
            EnumChildWindows(hWnd, EnumChildProcSetFont, (LPARAM)hSystemFont);
        }
        break;

    case WM_NOTIFY:
        {
            LPNMHDR pnmh = (LPNMHDR)lParam;
            if (pnmh->idFrom == ID_LIST_RESULT && pnmh->code == NM_CUSTOMDRAW && g_currentTask == TASK_CERT) {
                LPNMLVCUSTOMDRAW draw = (LPNMLVCUSTOMDRAW)lParam;
                if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    wchar_t state[64]; ListView_GetItemText(hList, (int)draw->nmcd.dwItemSpec, 3, state, 64);
                    if (wcsstr(state, L"即将到期")) draw->clrText = RGB(180, 90, 0);
                    if (wcsstr(state, L"已过期")) draw->clrText = RGB(200, 30, 30);
                    return CDRF_NEWFONT;
                }
            }
            if (pnmh->idFrom == ID_LIST_RESULT && pnmh->code == LVN_COLUMNCLICK && !g_taskThread) {
                LPNMLISTVIEW pnmv = (LPNMLISTVIEW)lParam;
                int column = pnmv->iSubItem;
                if (column != g_sortColumn) {
                    g_sortColumn = column;
                    g_sortAscending = TRUE;
                } else {
                    g_sortAscending = !g_sortAscending;
                }
                ListView_SortItemsEx(hList, CompareListViewItems, (LPARAM)column);
            }
            else if (pnmh->idFrom == ID_LIST_RESULT && pnmh->code == NM_RCLICK) {
                POINT pt;
                GetCursorPos(&pt);
                HMENU hMenu = CreatePopupMenu();
                AppendMenuW(hMenu, MF_STRING, IDM_COPY, L"复制选中内容");
                AppendMenuW(hMenu, MF_STRING, IDM_SELECT_ALL, L"全选");
                AppendMenuW(hMenu, MF_STRING, IDM_REMOVE_DUPLICATE, L"去除重复项"); // [新增]
                AppendMenuW(hMenu, MF_STRING, IDM_DEL_SELECTED, L"删除选中项");
                if (g_currentTask == TASK_PING) {
                    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
                    AppendMenuW(hMenu, MF_STRING, IDM_DEL_OFFLINE, L"删除不在线/超时结果");
                }
                TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hWnd, NULL);
                DestroyMenu(hMenu);
            }
        }
        break;

    case WM_DROPFILES:
        {
            HDROP hDrop = (HDROP)wParam;
            wchar_t filePath[MAX_PATH];
            if (DragQueryFileW(hDrop, 0, filePath, MAX_PATH)) {
                SetWindowTextW(hEditFile, filePath);
                CheckDlgButton(hWnd, ID_RADIO_FILE, BST_CHECKED);
                CheckDlgButton(hWnd, ID_RADIO_TEXT, BST_UNCHECKED);
                SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)L"文件已加载，请选择功能开始。");
            }
            DragFinish(hDrop);
        }
        break;

    case WM_COMMAND:
        switch(LOWORD(wParam)) {
        case IDM_COPY: CopyListViewSelection(); break;
        case IDM_SELECT_ALL: ListView_SetItemState(hList, -1, LVIS_SELECTED, LVIS_SELECTED); break;
        case IDM_DEL_OFFLINE: if (!g_taskThread) DeleteOfflineItems(); break;
        case IDM_DEL_SELECTED: if (!g_taskThread) DeleteSelectedItems(); break;
        case IDM_REMOVE_DUPLICATE: if (!g_taskThread) RemoveDuplicateItems(); break; // [新增] 处理去重

        case ID_BTN_STOP: 
            signal_stop_task(); 
            SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)L"正在尝试中止任务...");
            break;

        case ID_BTN_BROWSE:
            {
                wchar_t path[MAX_PATH] = {0};
                OPENFILENAMEW ofn = {0};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hWnd;
                ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files\0*.*\0";
                ofn.lpstrFile = path;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    SetWindowTextW(hEditFile, path);
                    CheckDlgButton(hWnd, ID_RADIO_FILE, BST_CHECKED);
                    CheckDlgButton(hWnd, ID_RADIO_TEXT, BST_UNCHECKED);
                }
            }
            break;
        case ID_RADIO_FILE:
        case ID_RADIO_TEXT:
            CheckDlgButton(hWnd, ID_RADIO_FILE, LOWORD(wParam)==ID_RADIO_FILE ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(hWnd, ID_RADIO_TEXT, LOWORD(wParam)==ID_RADIO_TEXT ? BST_CHECKED : BST_UNCHECKED);
            break;
        case ID_BTN_LOCAL_ADAPTERS: start_task(TASK_LOCAL_ADAPTERS); break;
        case ID_BTN_LOCAL_TCP: start_task(TASK_LOCAL_TCP); break;
        case ID_BTN_RESET_SETTINGS:
            if (g_taskThread) { MessageBoxW(hWnd, L"请先结束当前任务。", L"任务运行中", MB_OK); break; }
            if (MessageBoxW(hWnd, L"恢复超时、次数、并发、端口、DNS、间隔和提醒阈值等默认参数？不会删除历史记录或改变系统网络/代理。", L"恢复默认参数", MB_YESNO | MB_DEFBUTTON2) == IDYES) {
                AppSettings defaults; app_settings_defaults(&defaults); apply_preferences(&defaults);
                SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)(save_preferences() ? L"默认参数已恢复并保存。" : L"默认参数已恢复，但保存失败，请检查当前用户的注册表权限。"));
            }
            break;
        case ID_BTN_HISTORY_SAVE:
        case ID_BTN_HISTORY_OPEN:
        case ID_BTN_HISTORY_COMPARE:
            if (g_taskThread) { MessageBoxW(hWnd, L"请先停止或等待当前任务完成，再操作历史记录。", L"任务运行中", MB_OK); break; }
            if (LOWORD(wParam) == ID_BTN_HISTORY_SAVE) history_ui_save(hWnd, hList, g_currentTask, g_taskComplete, g_taskDescription, 0);
            else if (LOWORD(wParam) == ID_BTN_HISTORY_OPEN) {
                unsigned task;
                if (history_ui_open(hWnd, hList, &task, &g_taskComplete, &g_taskDescription)) {
                    g_currentTask = (TaskType)task;
                    memset(&g_graph, 0, sizeof(g_graph)); InvalidateRect(GetDlgItem(hWnd, ID_GRAPH), NULL, TRUE);
                }
            } else if (history_ui_compare(hWnd, hList, g_currentTask, g_taskComplete, g_taskDescription)) {
                g_currentTask = 0; g_taskComplete = 0;
                SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)L"已显示历史差异；请重新检测或打开快照后继续对比。");
            }
            break;
        case ID_BTN_MONITOR: start_task(TASK_MONITOR); break;
        case ID_BTN_CERT: start_task(TASK_CERT); break;
        case ID_BTN_DNS: start_task(TASK_DNS); break;
        case ID_BTN_TRACE: start_task(TASK_TRACE); break;
        case ID_BTN_HTTP: start_task(TASK_HTTP); break;
        case ID_BTN_PING: start_task(TASK_PING); break;
        case ID_BTN_SCAN: start_task(TASK_SCAN); break;
        case ID_BTN_EXTRACT: start_task(TASK_EXTRACT); break;
        case ID_BTN_SINGLE_SCAN: start_task(TASK_SINGLE_SCAN); break;
        case ID_BTN_EXPORT: export_csv(); break;
        case ID_BTN_PROXY:
            if (isProxySet) {
                if (proxy_unset_system()) {
                    isProxySet = 0;
                    SetWindowTextW(hBtnProxy, L"设置系统代理");
                    MessageBoxW(hWnd, L"系统代理已取消。", L"提示", MB_OK);
                }
            } else {
                if (g_currentTask != TASK_SCAN && g_currentTask != TASK_SINGLE_SCAN) {
                    MessageBoxW(hWnd, L"请从端口扫描结果中选择代理。", L"提示", MB_OK); break;
                }
                int idx = ListView_GetSelectionMark(hList);
                if (idx == -1) {
                    MessageBoxW(hWnd, L"请先在列表中选中包含 IP 和 端口 的一行。", L"提示", MB_OK);
                    break;
                }
                wchar_t ip[64] = {0}, portStr[16] = {0};
                ListView_GetItemText(hList, idx, 0, ip, sizeof(ip)/sizeof(wchar_t)); 
                ListView_GetItemText(hList, idx, 1, portStr, sizeof(portStr)/sizeof(wchar_t));
                
                int port = _wtoi(portStr);
                if (port > 0 && port < 65536) {
                    if (proxy_set_system(ip, port)) {
                        isProxySet = 1;
                        SetWindowTextW(hBtnProxy, L"取消系统代理");
                        wchar_t msg[128];
                        swprintf_s(msg, 128, L"代理已设置为 %s:%d", ip, port);
                        MessageBoxW(hWnd, msg, L"成功", MB_OK);
                    } else {
                        MessageBoxW(hWnd, L"设置代理失败，请检查注册表权限。", L"错误", MB_ICONERROR);
                    }
                } else {
                    MessageBoxW(hWnd, L"无效的端口格式，请确保选中行的第二列是端口号。", L"错误", MB_ICONERROR);
                }
            }
            break;
        }
        break;

    case WM_USER_LOG:
        {
            wchar_t* text = (wchar_t*)lParam;
            SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)text);
            free(text);
        }
        break;
    case WM_USER_RESULT:
        {
            wchar_t* row = (wchar_t*)lParam;
            add_list_row(row);
            if (g_currentTask == TASK_MONITOR) {
                wchar_t* time = wcschr(row, L'|');
                wchar_t* delay = time ? wcschr(time + 1, L'|') : NULL;
                if (delay) {
                    ++delay;
                    monitor_add(&g_graph, *delay >= L'0' && *delay <= L'9' ? wcstol(delay, NULL, 10) : -1);
                    InvalidateRect(GetDlgItem(hWnd, ID_GRAPH), NULL, FALSE);
                }
                while (ListView_GetItemCount(hList) > 300) ListView_DeleteItem(hList, 0);
            }
            free(row);
        }
        break;
    case WM_USER_FINISH:
        {
            wchar_t* msg = (wchar_t*)lParam;
            SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)msg);
            free(msg);
            g_taskComplete = !is_task_stopped();
            if (!history_ui_save(hWnd, hList, g_currentTask, g_taskComplete, g_taskDescription, 1))
                SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)L"任务结束；历史自动保存失败（最多10万行/64MB或目录不可写），可导出CSV。");
            if (g_taskThread) {
                WaitForSingleObject(g_taskThread, INFINITE);
                CloseHandle(g_taskThread);
                g_taskThread = NULL;
            }
            if (g_closePending) DestroyWindow(hWnd);
        }
        break;

    case WM_DRAWITEM:
        if (wParam == ID_GRAPH) {
            DRAWITEMSTRUCT* draw = (DRAWITEMSTRUCT*)lParam;
            RECT area = draw->rcItem;
            FillRect(draw->hDC, &area, (HBRUSH)(COLOR_WINDOW + 1));
            SetBkMode(draw->hDC, TRANSPARENT);
            SetTextColor(draw->hDC, RGB(80, 80, 80));
            const wchar_t* caption = L"持续Ping延迟趋势：最近120次；红线=超时/失败；单位ms";
            TextOutW(draw->hDC, 6, 2, caption, (int)wcslen(caption));
            long maximum = 1;
            for (unsigned i = 0; i < g_graph.count; ++i) if (g_graph.samples[i] > maximum) maximum = g_graph.samples[i];
            wchar_t scale[48]; swprintf_s(scale, 48, L"纵轴 0–%ld", maximum);
            TextOutW(draw->hDC, area.right - 150, 2, scale, (int)wcslen(scale));
            HPEN success = CreatePen(PS_SOLID, 2, RGB(35, 115, 210));
            HPEN lost = CreatePen(PS_SOLID, 2, RGB(210, 55, 55));
            HGDIOBJ old = SelectObject(draw->hDC, success);
            unsigned start = g_graph.count == MONITOR_WINDOW ? g_graph.next : 0;
            int previous = 0;
            for (unsigned i = 0; i < g_graph.count; ++i) {
                long rtt = g_graph.samples[(start + i) % MONITOR_WINDOW];
                int x = 8 + (int)i * (area.right - 20) / (MONITOR_WINDOW - 1);
                if (rtt < 0) {
                    SelectObject(draw->hDC, lost); MoveToEx(draw->hDC, x, area.bottom - 14, NULL); LineTo(draw->hDC, x, area.bottom - 4);
                    SelectObject(draw->hDC, success); previous = 0;
                } else {
                    int y = area.bottom - 5 - (int)((double)rtt / maximum * (area.bottom - 28));
                    if (!previous) MoveToEx(draw->hDC, x, y, NULL);
                    else LineTo(draw->hDC, x, y);
                    SetPixel(draw->hDC, x, y, RGB(35, 115, 210)); previous = 1;
                }
            }
            SelectObject(draw->hDC, old); DeleteObject(success); DeleteObject(lost);
            return TRUE;
        }
        break;

    case WM_GETMINMAXINFO:
        ((MINMAXINFO*)lParam)->ptMinTrackSize.x = 920;
        ((MINMAXINFO*)lParam)->ptMinTrackSize.y = 820;
        return 0;

    case WM_CLOSE:
        if (g_taskThread) {
            g_closePending = TRUE;
            signal_stop_task();
            SendMessageW(hStatus, SB_SETTEXTW, 0, (LPARAM)L"正在等待网络调用结束后退出…");
        } else DestroyWindow(hWnd);
        return 0;

    case WM_SIZE:
        SendMessage(hStatus, WM_SIZE, 0, 0);
        RECT rc;
        GetClientRect(hWnd, &rc);
        
        RECT rcStatus;
        GetWindowRect(hStatus, &rcStatus);
        int statusHeight = rcStatus.bottom - rcStatus.top;
        if (statusHeight == 0) statusHeight = 25; 

        HWND hBtnExport = GetDlgItem(hWnd, ID_BTN_EXPORT);
        if (hBtnExport) {
            int btnW = 120;
            int btnH = 25;
            int margin = 10;
            int x = rc.right - btnW - margin;
            int y = rc.bottom - statusHeight - btnH - 5; 
            SetWindowPos(hBtnExport, NULL, x, y, btnW, btnH, SWP_NOZORDER);
        }

        if (hList) {
            int listBottomMargin = statusHeight + 35; 
            int listH = rc.bottom - 535 - listBottomMargin;
            if (listH < 100) listH = 100; 
            SetWindowPos(hList, NULL, 0, 0, rc.right - 20, listH, SWP_NOMOVE | SWP_NOZORDER);
        }
        break;

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        {
            HDC hdc = (HDC)wParam;
            SetBkColor(hdc, GetSysColor(COLOR_BTNFACE));
            SetBkMode(hdc, TRANSPARENT);
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }

    case WM_DESTROY:
        if (!save_preferences()) MessageBoxW(NULL, L"常用参数保存失败；本次检测结果和历史文件不受影响。", L"参数记忆", MB_ICONWARNING);
        if (isProxySet) proxy_unset_system();
        PostQuitMessage(0);
        break;

    default:
        return DefWindowProcW(hWnd, message, wParam, lParam);
    }
    return 0;
}
