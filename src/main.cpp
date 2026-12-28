#include "ftp.h"
#include "settings.h"
#include "qrcodegen.h"
#include "theme.h"
#include "resource.h"
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <iphlpapi.h>
#include <vector>
#include <algorithm>
#include <array>
#include <windowsx.h>

namespace {
constexpr UINT TrayMessage = WM_APP + 1, NetworkMessage = WM_APP + 2;
enum { ChooseFolders = 100, FolderHeading, EmptyFolders, FolderScroll, Interface, Port,
    Anonymous, PasswordMode, Username, Password, Start, Address, Status, Copy, TrayOpen, TrayExit,
    RowPath = 200, RowWrite = 210, RowRemove = 220 };
struct Adapter { std::wstring name, id, ip; unsigned prefix; };
HWND window;
HFONT font;
UINT dpi = 96;
NOTIFYICONDATAW tray{};
HANDLE notify = nullptr;
FtpServer server;
Settings saved;
std::vector<Adapter> adapters;
uint8_t qr[qrcodegen_BUFFER_LEN_MAX]{};
bool qrReady = false;
bool trayAdded = false;
const int clientW = 320, clientH = 545;
constexpr int visibleRows = 4, rowTop = 65, rowHeight = 25;
struct FolderRow { HWND path, write, remove; };
std::array<FolderRow, visibleRows> rows{};
int folderOffset = 0;
int displayedRows() { return std::clamp((int)saved.folders.size(), 1, visibleRows); }
int contentShift() { return (visibleRows - displayedRows()) * rowHeight; }

HWND control(int id) { return GetDlgItem(window, id); }
int scale(int x) { return MulDiv(x, dpi, 96); }
void status(const std::wstring& text) { SetWindowTextW(control(Status), text.c_str()); }
std::wstring get(int id) {
    HWND h = control(id); int n = GetWindowTextLengthW(h);
    std::wstring value(n + 1, L'\0'); GetWindowTextW(h, value.data(), n + 1); value.resize(n); return value;
}
void set(int id, const std::wstring& value) { SetWindowTextW(control(id), value.c_str()); }
bool checked(int id) { return SendMessageW(control(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
void check(int id, bool state) { SendMessageW(control(id), BM_SETCHECK, state ? BST_CHECKED : BST_UNCHECKED, 0); }
struct Widget { int id; const wchar_t* cls; const wchar_t* title; DWORD style; int x, y, w, h; };
const Widget widgets[] = {
    {ChooseFolders,L"BUTTON",L"Choose folders to share",WS_TABSTOP|BS_PUSHBUTTON,10,10,300,30},
    {FolderHeading,L"STATIC",L"Sharing folders",0,10,46,205,18},
    {0,L"STATIC",L"Write",SS_CENTER,229,46,40,18},
    {EmptyFolders,L"STATIC",L"No folders selected",0,10,68,216,20},
    {FolderScroll,L"SCROLLBAR",L"",SBS_VERT,296,rowTop,14,rowHeight*visibleRows},
    {0,L"STATIC",L"Network interface (IPv4)",0,10,172,300,18},
    {Interface,L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,10,191,300,160},
    {0,L"STATIC",L"Port",0,10,227,34,20},
    {Port,L"EDIT",L"2121",WS_TABSTOP|WS_BORDER|ES_NUMBER,45,224,64,24},
    {Anonymous,L"BUTTON",L"Anonymous",WS_TABSTOP|WS_GROUP|BS_AUTORADIOBUTTON,119,224,102,24},
    {PasswordMode,L"BUTTON",L"Password",WS_TABSTOP|BS_AUTORADIOBUTTON,222,224,88,24},
    {0,L"STATIC",L"Username",WS_GROUP,10,260,77,18},
    {Username,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,92,256,218,24},
    {0,L"STATIC",L"Password",0,10,290,77,18},
    {Password,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_PASSWORD|ES_AUTOHSCROLL,92,286,218,24},
    {Start,L"BUTTON",L"Start",WS_TABSTOP|BS_DEFPUSHBUTTON,10,318,300,31},
    {Address,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_READONLY|ES_AUTOHSCROLL,10,358,242,24},
    {Copy,L"BUTTON",L"Copy",WS_TABSTOP|BS_PUSHBUTTON,258,358,52,24},
    {Status,L"STATIC",L"Stopped",SS_LEFT,10,510,300,32}
};
std::vector<HWND> handles;
void createFolderRows() {
    auto make = [](const wchar_t* cls, const wchar_t* title, DWORD style, int id) {
        HWND h = CreateWindowExW(0, cls, title, WS_CHILD | WS_TABSTOP | style, 0,0,0,0,
            window, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
        theme::control(h);
        return h;
    };
    for (int i = 0; i < visibleRows; ++i) {
        rows[i] = {
            make(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL, RowPath + i),
            make(L"BUTTON", L"Write", BS_AUTOCHECKBOX, RowWrite + i),
            make(L"BUTTON", L"\u00d7", BS_PUSHBUTTON, RowRemove + i)
        };
        theme::folderPath(rows[i].path);
    }
}
void renderFolderRows() {
    int count = (int)saved.folders.size();
    folderOffset = std::clamp(folderOffset, 0, std::max(0, count - visibleRows));
    for (int i = 0; i < visibleRows; ++i) {
        auto& row = rows[i];
        bool visible = folderOffset + i < count;
        if (visible) {
            const auto& folder = saved.folders[folderOffset + i];
            SetWindowTextW(row.path, folder.path.c_str());
            SendMessageW(row.path, EM_SETSEL, 0, 0);
            InvalidateRect(row.path,nullptr,FALSE);
            SendMessageW(row.write, BM_SETCHECK, folder.write ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(row.write, !server.running());
            EnableWindow(row.remove, !server.running());
        }
        for (HWND h : {row.path, row.write, row.remove}) ShowWindow(h, visible ? SW_SHOW : SW_HIDE);
    }
    SCROLLINFO scroll{sizeof(scroll), SIF_RANGE | SIF_PAGE | SIF_POS};
    scroll.nMin = 0; scroll.nMax = std::max(0, count - 1); scroll.nPage = visibleRows; scroll.nPos = folderOffset;
    SetScrollInfo(control(FolderScroll), SB_CTL, &scroll, TRUE);
    ShowWindow(control(FolderScroll), count > visibleRows ? SW_SHOW : SW_HIDE);
    ShowWindow(control(EmptyFolders), count == 0 ? SW_SHOW : SW_HIDE);
}
void scrollFolders(int position) {
    int next = std::clamp(position, 0, std::max(0, (int)saved.folders.size() - visibleRows));
    if (next != folderOffset) { folderOffset = next; renderFolderRows(); }
}
void layout() {
    int shift = contentShift();
    HFONT previous = font;
    font = CreateFontW(-MulDiv(9, dpi, 72),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    for (size_t i=0;i<handles.size();++i) {
        const auto& w = widgets[i];
        SendMessageW(handles[i],WM_SETFONT,(WPARAM)font,TRUE);
        if (w.id == Interface) {
            SendMessageW(handles[i], CB_SETITEMHEIGHT, (WPARAM)-1, scale(24));
            SendMessageW(handles[i], CB_SETITEMHEIGHT, 0, scale(23));
        }
        MoveWindow(handles[i],scale(w.x),scale(w.y >= 172 ? w.y - shift : w.y),scale(w.w),scale(w.h),TRUE);
    }
    for (int i = 0; i < visibleRows; ++i) {
        int y = rowTop + i * rowHeight;
        const auto& row = rows[i];
        for (HWND h : {row.path,row.write,row.remove}) SendMessageW(h,WM_SETFONT,(WPARAM)font,TRUE);
        MoveWindow(row.path,scale(10),scale(y),scale(218),scale(23),TRUE);
        MoveWindow(row.write,scale(241),scale(y),scale(20),scale(23),TRUE);
        MoveWindow(row.remove,scale(269),scale(y),scale(25),scale(23),TRUE);
    }
    renderFolderRows();
    if (previous) DeleteObject(previous);
    RECT desired{0,0,scale(clientW),scale(clientH-shift)};
    AdjustWindowRectExForDpi(&desired,GetWindowLongW(window,GWL_STYLE),FALSE,GetWindowLongW(window,GWL_EXSTYLE),dpi);
    RECT current{}; GetWindowRect(window,&current);
    int width=desired.right-desired.left, height=desired.bottom-desired.top;
    if (current.right-current.left!=width || current.bottom-current.top!=height) {
        MONITORINFO monitor{sizeof(monitor)};
        LONG y=current.top;
        if (GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor) && current.bottom<=monitor.rcWork.bottom)
            y=std::max(monitor.rcWork.top,std::min(y,monitor.rcWork.bottom-height));
        SetWindowPos(window,nullptr,current.left,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
    }
    InvalidateRect(window,nullptr,TRUE);
}
std::vector<Adapter> enumerate() {
    ULONG size = 15000;
    std::vector<unsigned char> buffer(size);
    ULONG result = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER,nullptr,reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()),&size);
    }
    std::vector<Adapter> output;
    if (result != NO_ERROR) return output;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET || u->OnLinkPrefixLength == 0 || u->OnLinkPrefixLength > 32 ||
                u->DadState != IpDadStatePreferred) continue;
            auto* addr = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
            wchar_t ip[INET_ADDRSTRLEN]{};
            if (!InetNtopW(AF_INET,&addr->sin_addr,ip,INET_ADDRSTRLEN)) continue;
            output.push_back({a->FriendlyName,wide(a->AdapterName),ip,u->OnLinkPrefixLength});
        }
    }
    std::sort(output.begin(),output.end(),[](const Adapter& a,const Adapter& b) { return a.name == b.name ? a.ip < b.ip : a.name < b.name; });
    return output;
}
int selection() { return (int)SendMessageW(control(Interface), CB_GETCURSEL, 0, 0); }
void mode() {
    bool enable = !server.running() && checked(PasswordMode);
    EnableWindow(control(Username),enable); EnableWindow(control(Password),enable);
}
void updateRunning() {
    bool run = server.running();
    for (int id : {ChooseFolders,Interface,Port,Anonymous,PasswordMode}) EnableWindow(control(id), !run);
    renderFolderRows();
    mode(); EnableWindow(control(Copy),run);
    set(Start,run ? L"Stop" : L"Start");
    if (!run) { qrReady = false; set(Address,L""); status(L"Stopped"); }
    InvalidateRect(window,nullptr,TRUE);
}
void stop() { server.stop(); updateRunning(); }
void refresh(bool initial = false) {
    int old = selection();
    std::wstring selectedId = saved.adapter, selectedIp = saved.ip;
    unsigned prefix = 0;
    if (old >= 0 && old < (int)adapters.size()) { selectedId=adapters[old].id; selectedIp=adapters[old].ip; prefix=adapters[old].prefix; }
    auto next = enumerate();
    int match = -1;
    for (size_t i=0;i<next.size();++i) if (next[i].id==selectedId && next[i].ip==selectedIp) { match=(int)i; break; }
    bool lost = !selectedId.empty() && match < 0;
    bool subnetChanged = server.running() && match >= 0 && prefix != next[match].prefix;
    if (server.running() && (lost || subnetChanged)) stop();
    bool same = next.size() == adapters.size();
    if (same) for (size_t i=0;i<next.size();++i) if (next[i].id!=adapters[i].id || next[i].ip!=adapters[i].ip || next[i].name!=adapters[i].name || next[i].prefix!=adapters[i].prefix) { same=false; break; }
    if (!same || initial) {
        adapters=std::move(next); SendMessageW(control(Interface),CB_RESETCONTENT,0,0);
        for (const auto& a : adapters) {
            std::wstring label=a.name+L" - "+a.ip;
            SendMessageW(control(Interface),CB_ADDSTRING,0,(LPARAM)label.c_str());
        }
        if (selectedId.empty() && !adapters.empty()) match=0;
        if (match>=0) SendMessageW(control(Interface),CB_SETCURSEL,match,0);
        SendMessageW(control(Interface),CB_SETDROPPEDWIDTH,scale(360),0);
    }
    if (lost || subnetChanged) status(L"Interface unavailable or changed. Select again.");
}
void CALLBACK addressChanged(PVOID, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE) { PostMessageW(window,NetworkMessage,0,0); }
bool gather() {
    saved.username=get(Username); saved.password=get(Password);
    saved.anonymous=checked(Anonymous);
    int i=selection();
    if (i>=0 && i<(int)adapters.size()) { saved.adapter=adapters[i].id; saved.ip=adapters[i].ip; }
    std::wstring p=get(Port); wchar_t* end=nullptr; unsigned long n=wcstoul(p.c_str(),&end,10);
    if (p.empty() || *end || !n || n>65535) return false;
    saved.port=(unsigned short)n; return true;
}
void start() {
    if (server.running()) { stop(); return; }
    refresh();
    if (!gather()) { status(L"Enter a valid port (1-65535)."); return; }
    int i=selection();
    if (i<0 || i>=(int)adapters.size()) { status(L"Choose an available network interface."); return; }
    if (saved.folders.empty()) { status(L"Choose at least one folder to share."); return; }
    if (!saved.anonymous && (saved.username.empty() || saved.password.empty())) { status(L"Enter a username and password."); return; }
    bool anyWrite = std::any_of(saved.folders.begin(), saved.folders.end(), [](const SharedFolder& folder) { return folder.write; });
    if (saved.anonymous && anyWrite && !theme::warnAnonymousWrite(window)) return;
    std::wstring error;
    if (!server.start(saved,adapters[i].prefix,error)) { status(error); return; }
    std::wstring url=L"ftp://"+saved.ip+L":"+std::to_wstring(saved.port);
    set(Address,url);
    uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
    qrReady=qrcodegen_encodeText(utf8(url).c_str(),temp,qr,qrcodegen_Ecc_LOW,qrcodegen_VERSION_MIN,qrcodegen_VERSION_MAX,qrcodegen_Mask_AUTO,true);
    updateRunning();
    if (!saveSettings(saved)) status(L"Running. Could not save settings.");
    else status(L"Running on selected subnet.");
}
void browse() {
    IFileOpenDialog* dialog=nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))) {
        dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_ALLOWMULTISELECT);
        dialog->SetTitle(L"Choose folders to share");
        if (SUCCEEDED(dialog->Show(window))) {
            IShellItemArray* items=nullptr;
            if (SUCCEEDED(dialog->GetResults(&items))) {
                DWORD count=0; items->GetCount(&count);
                bool added = false;
                std::wstring error;
                std::vector<SharedFolder> valid;
                for (const auto& folder : saved.folders) {
                    std::wstring why;
                    if (FtpServer::validateFolders({folder},why)) valid.push_back(folder);
                }
                for (DWORD i=0; i<count; ++i) {
                    IShellItem* item=nullptr;
                    if (FAILED(items->GetItemAt(i,&item))) continue;
                    PWSTR path=nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) {
                        valid.push_back({path,false});
                        std::wstring why;
                        if (FtpServer::validateFolders(valid,why)) { saved.folders.push_back(valid.back()); added=true; }
                        else { valid.pop_back(); error=why; }
                        CoTaskMemFree(path);
                    }
                    item->Release();
                }
                items->Release();
                if (added) folderOffset=std::max(0,(int)saved.folders.size()-visibleRows);
                layout();
                status(error.empty() ? L"Stopped" : error);
            }
        }
        dialog->Release();
    }
}
void copyAddress() {
    auto value=get(Address); if (value.empty() || !OpenClipboard(window)) return;
    size_t bytes=(value.size()+1)*sizeof(wchar_t);
    HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if (data) {
        void* memory=GlobalLock(data);
        if (memory) { memcpy(memory,value.c_str(),bytes); GlobalUnlock(data); EmptyClipboard(); if (!SetClipboardData(CF_UNICODETEXT,data)) GlobalFree(data); }
        else GlobalFree(data);
    }
    CloseClipboard();
}
void addTray() {
    tray={}; tray.cbSize=sizeof(tray); tray.hWnd=window; tray.uID=1; tray.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
    tray.uCallbackMessage=TrayMessage;
    tray.hIcon=(HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDI_LANLATCH),IMAGE_ICON,
        GetSystemMetricsForDpi(SM_CXSMICON,dpi),GetSystemMetricsForDpi(SM_CYSMICON,dpi),LR_SHARED);
    wcscpy_s(tray.szTip,L"LanLatch");
    trayAdded=Shell_NotifyIconW(NIM_ADD,&tray)!=FALSE;
}
void restore() { ShowWindow(window,SW_RESTORE); SetForegroundWindow(window); }
void paint() {
    PAINTSTRUCT ps; HDC dc=BeginPaint(window,&ps);
    if (qrReady) {
        int size=qrcodegen_getSize(qr), unit=scale(115)/(size+8);
        unit=std::max(1,unit);
        int area=(size+8)*unit, left=(scale(clientW)-area)/2, top=scale(386-contentShift())+(scale(120)-area)/2;
        RECT rect{left,top,left+area,top+area}; FillRect(dc,&rect,(HBRUSH)GetStockObject(WHITE_BRUSH));
        for (int y=0;y<size;++y) for (int x=0;x<size;++x) if (qrcodegen_getModule(qr,x,y)) {
            RECT cell{left+(x+4)*unit,top+(y+4)*unit,left+(x+5)*unit,top+(y+5)*unit};
            FillRect(dc,&cell,(HBRUSH)GetStockObject(BLACK_BRUSH));
        }
    }
    EndPaint(window,&ps);
}
LRESULT CALLBACK procedure(HWND h,UINT message,WPARAM w,LPARAM l) {
    static const UINT taskbar=RegisterWindowMessageW(L"TaskbarCreated");
    if (message==taskbar) { addTray(); return 0; }
    switch(message) {
    case WM_CREATE:
        window=h; dpi=GetDpiForWindow(h);
        theme::window(h);
        for (const auto& item:widgets) {
            HWND c=CreateWindowExW(0,item.cls,item.title,WS_CHILD|WS_VISIBLE|item.style,0,0,0,0,h,(HMENU)(INT_PTR)item.id,GetModuleHandleW(nullptr),nullptr);
            handles.push_back(c);
            theme::control(c);
            if (item.id == FolderHeading) createFolderRows();
        }
        saved=loadSettings(); layout();
        set(Port,std::to_wstring(saved.port)); set(Username,saved.username); set(Password,saved.password);
        for (int id : {Username,Password}) SendMessageW(control(id),EM_SETLIMITTEXT,256,0);
        check(Anonymous,saved.anonymous); check(PasswordMode,!saved.anonymous);
        updateRunning(); refresh(true);
        if (!saved.folders.empty()) {
            std::wstring error;
            if (!FtpServer::validateFolders(saved.folders,error)) status(error);
        }
        if (NotifyUnicastIpAddressChange(AF_INET,addressChanged,nullptr,FALSE,&notify)!=NO_ERROR) notify=nullptr;
        SetTimer(h,1,2000,nullptr); addTray(); return 0;
    case WM_TIMER: refresh(); return 0;
    case NetworkMessage: refresh(); return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return theme::colors(message,w,l);
    case WM_MEASUREITEM: {
        auto* item = reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if (item->CtlType == ODT_COMBOBOX) { theme::measureCombo(*item,dpi); return TRUE; }
        break;
    }
    case WM_DRAWITEM: {
        auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if (item->CtlType == ODT_COMBOBOX) { theme::drawComboItem(*item); return TRUE; }
        break;
    }
    case WM_COMMAND:
        if (HIWORD(w)==BN_CLICKED && !server.running()) {
            int id=LOWORD(w);
            if (id>=RowWrite && id<RowWrite+visibleRows) {
                int index=folderOffset+id-RowWrite;
                if (index<(int)saved.folders.size()) saved.folders[index].write=checked(id);
                return 0;
            }
            if (id>=RowRemove && id<RowRemove+visibleRows) {
                int index=folderOffset+id-RowRemove;
                if (index<(int)saved.folders.size()) {
                    saved.folders.erase(saved.folders.begin()+index);
                    layout(); status(L"Stopped");
                    if (index>=(int)saved.folders.size()) SetFocus(control(ChooseFolders));
                }
                return 0;
            }
        }
        switch(LOWORD(w)) {
        case ChooseFolders: if (!server.running()) browse(); break;
        case Anonymous: case PasswordMode: mode(); break;
        case Start: start(); break;
        case Copy: copyAddress(); break;
        case TrayOpen: restore(); break;
        case TrayExit: DestroyWindow(h); break;
        case Interface: if (HIWORD(w)==CBN_SELCHANGE) { gather(); status(L"Stopped"); } break;
        }
        return 0;
    case WM_VSCROLL:
        if ((HWND)l==control(FolderScroll)) {
            SCROLLINFO info{sizeof(info),SIF_TRACKPOS};
            GetScrollInfo(control(FolderScroll),SB_CTL,&info);
            switch (LOWORD(w)) {
            case SB_LINEUP: scrollFolders(folderOffset-1); break;
            case SB_LINEDOWN: scrollFolders(folderOffset+1); break;
            case SB_PAGEUP: scrollFolders(folderOffset-visibleRows); break;
            case SB_PAGEDOWN: scrollFolders(folderOffset+visibleRows); break;
            case SB_TOP: scrollFolders(0); break;
            case SB_BOTTOM: scrollFolders((int)saved.folders.size()); break;
            case SB_THUMBPOSITION: case SB_THUMBTRACK: scrollFolders(info.nTrackPos); break;
            }
            return 0;
        }
        break;
    case WM_MOUSEWHEEL: {
        POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)}; ScreenToClient(h,&point);
        if (point.y>=scale(rowTop) && point.y<scale(rowTop+rowHeight*displayedRows())) {
            static int delta=0;
            delta+=GET_WHEEL_DELTA_WPARAM(w);
            scrollFolders(folderOffset-delta/WHEEL_DELTA); delta%=WHEEL_DELTA;
            return 0;
        }
        break;
    }
    case WM_SIZE: if (w==SIZE_MINIMIZED && trayAdded) ShowWindow(h,SW_HIDE); return 0;
    case TrayMessage:
        if (l==WM_LBUTTONDBLCLK || l==WM_LBUTTONUP) restore();
        else if (l==WM_RBUTTONUP) {
            POINT point{}; GetCursorPos(&point); HMENU menu=CreatePopupMenu();
            AppendMenuW(menu,MF_STRING,TrayOpen,L"Open LanLatch"); AppendMenuW(menu,MF_STRING,TrayExit,L"Exit");
            SetForegroundWindow(h); TrackPopupMenu(menu,TPM_RIGHTBUTTON,point.x,point.y,0,h,nullptr); DestroyMenu(menu); PostMessageW(h,WM_NULL,0,0);
        }
        return 0;
    case WM_DPICHANGED: {
        dpi=HIWORD(w); auto* rect=(RECT*)l;
        SetWindowPos(h,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);
        layout(); return 0;
    }
    case WM_PAINT: paint(); return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY:
        KillTimer(h,1); if (notify) CancelMibChangeNotify2(notify);
        gather(); saveSettings(saved); server.stop();
        if (trayAdded) Shell_NotifyIconW(NIM_DELETE,&tray);
        if (font) DeleteObject(font);
        PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h,message,w,l);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    WSADATA ws{}; if (WSAStartup(MAKEWORD(2,2),&ws)!=0) return 1;
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_STANDARD_CLASSES}; InitCommonControlsEx(&cc);
    theme::initialize();
    WNDCLASSEXW cls{}; cls.cbSize=sizeof(cls); cls.lpfnWndProc=procedure; cls.hInstance=instance; cls.lpszClassName=L"LanLatchWindow";
    cls.hbrBackground=theme::background(); cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(IDI_LANLATCH));
    cls.hIconSm=(HICON)LoadImageW(instance,MAKEINTRESOURCEW(IDI_LANLATCH),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED);
    RegisterClassExW(&cls);
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
    UINT initialDpi=GetDpiForSystem();
    RECT rect{0,0,MulDiv(clientW,initialDpi,96),MulDiv(clientH,initialDpi,96)};
    AdjustWindowRectExForDpi(&rect,style,FALSE,0,initialDpi);
    HWND h=CreateWindowExW(0,cls.lpszClassName,L"LanLatch",style,CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,nullptr);
    if (!h) return 1;
    ShowWindow(h,show); UpdateWindow(h);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) { if (!IsDialogMessageW(h,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); } }
    theme::shutdown(); CoUninitialize(); WSACleanup(); return (int)msg.wParam;
}
