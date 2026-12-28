#include "ftp.h"
#include "theme.h"
#include "resource.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

namespace {
constexpr COLORREF canvas = RGB(16, 21, 30);
constexpr COLORREF field = RGB(26, 35, 48);
constexpr COLORREF border = RGB(54, 69, 88);
constexpr COLORREF text = RGB(234, 241, 250);
constexpr COLORREF muted = RGB(151, 166, 185);
constexpr COLORREF disabled = RGB(109, 125, 145);
constexpr COLORREF accent = RGB(45, 185, 227);
constexpr COLORREF activeBlue = RGB(6, 112, 164);
constexpr COLORREF activeGreen = RGB(117, 218, 161);
constexpr COLORREF activeRed = RGB(245, 133, 140);
constexpr COLORREF hover = RGB(38, 53, 71);
constexpr COLORREF selection = RGB(26, 66, 88);
HBRUSH canvasBrush, fieldBrush;

int px(HWND hwnd, int n) { return MulDiv(n, GetDpiForWindow(hwnd), 96); }
void fill(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
}
void frame(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FrameRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
}
void shape(HDC dc, RECT r, COLORREF interior, COLORREF outline, int radius, bool ellipse = false) {
    SetDCBrushColor(dc, interior); SetDCPenColor(dc, outline);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    if (ellipse) Ellipse(dc, r.left, r.top, r.right, r.bottom);
    else RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, oldPen); SelectObject(dc, oldBrush);
}
void label(HWND hwnd, HDC dc, RECT r, const wchar_t* value, COLORREF color, UINT format) {
    HFONT font = (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0);
    HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, color);
    DrawTextW(dc, value, -1, &r, format | DT_SINGLELINE | DT_VCENTER);
    if (old) SelectObject(dc, old);
}
std::wstring value(HWND hwnd) {
    int count = GetWindowTextLengthW(hwnd);
    std::wstring s(count + 1, L'\0');
    GetWindowTextW(hwnd, s.data(), count + 1);
    s.resize(count);
    return s;
}
std::wstring comboText(HWND hwnd, int index) {
    if (index < 0) return {};
    LRESULT len = SendMessageW(hwnd, CB_GETLBTEXTLEN, index, 0);
    if (len == CB_ERR) return {};
    std::wstring s((size_t)len + 1, L'\0');
    SendMessageW(hwnd, CB_GETLBTEXT, index, (LPARAM)s.data());
    s.resize((size_t)len);
    return s;
}
bool hovered(HWND hwnd, RECT r) {
    POINT p{}; GetCursorPos(&p); ScreenToClient(hwnd, &p);
    return PtInRect(&r, p) && GetForegroundWindow() == GetAncestor(hwnd, GA_ROOT);
}
void drawButton(HWND hwnd, HDC dc) {
    RECT r{}; GetClientRect(hwnd, &r);
    fill(dc, r, canvas);
    bool enabled = IsWindowEnabled(hwnd) != FALSE;
    bool focused = GetFocus() == hwnd;
    bool hot = enabled && hovered(hwnd, r);
    bool pressed = (SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    LONG type = GetWindowLongW(hwnd, GWL_STYLE) & BS_TYPEMASK;
    std::wstring title = value(hwnd);
    bool radio = type == BS_AUTORADIOBUTTON || type == BS_RADIOBUTTON;
    bool checkbox = type == BS_AUTOCHECKBOX || type == BS_CHECKBOX;
    if (radio || checkbox) {
        int size = px(hwnd, 15);
        RECT mark{r.left + px(hwnd, 1), (r.bottom - size) / 2, r.left + px(hwnd, 1) + size, (r.bottom + size) / 2};
        bool selected = SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED;
        COLORREF edge = !enabled ? border : (selected || focused || hot) ? accent : muted;
        shape(dc, mark, selected && enabled && !radio ? accent : field, edge, px(hwnd, 4), radio);
        if (selected && radio) {
            InflateRect(&mark, -px(hwnd, 4), -px(hwnd, 4));
            shape(dc, mark, enabled ? accent : muted, enabled ? accent : muted, 0, true);
        } else if (selected) {
            HPEN pen = CreatePen(PS_SOLID, px(hwnd, 2), enabled ? canvas : muted);
            HGDIOBJ old = SelectObject(dc, pen);
            MoveToEx(dc, mark.left + px(hwnd, 3), mark.top + px(hwnd, 7), nullptr);
            LineTo(dc, mark.left + px(hwnd, 6), mark.top + px(hwnd, 10));
            LineTo(dc, mark.left + px(hwnd, 12), mark.top + px(hwnd, 4));
            SelectObject(dc, old); DeleteObject(pen);
        }
        RECT caption = r; caption.left += px(hwnd, 23);
        if (caption.left < caption.right)
            label(hwnd, dc, caption, title.c_str(), enabled ? text : disabled, DT_LEFT | DT_END_ELLIPSIS);
        if (focused) { InflateRect(&r, -1, -1); DrawFocusRect(dc, &r); }
        return;
    }
    bool start = title == L"Start", stop = title == L"Stop";
    bool primary = start || stop || type == BS_DEFPUSHBUTTON;
    COLORREF base = start ? activeGreen : stop ? activeRed : primary ? activeBlue : field;
    if (!enabled) base = field;
    else if (start && pressed) base = RGB(86, 187, 135);
    else if (stop && pressed) base = RGB(209, 104, 113);
    else if (start && hot) base = RGB(139, 229, 179);
    else if (stop && hot) base = RGB(250, 156, 162);
    else if (hot && !primary) base = hover;
    else if (pressed) base = selection;
    shape(dc, r, base, enabled && (focused || hot) ? accent : border, px(hwnd, 6));
    label(hwnd, dc, r, title.c_str(), enabled ? (start || stop ? canvas : text) : disabled, DT_CENTER | DT_END_ELLIPSIS);
    if (focused) { InflateRect(&r, -px(hwnd, 3), -px(hwnd, 3)); DrawFocusRect(dc, &r); }
}
void drawCombo(HWND hwnd, HDC dc) {
    RECT r{}; GetClientRect(hwnd, &r);
    if (r.bottom <= 0) return;
    bool enabled = IsWindowEnabled(hwnd) != FALSE;
    bool focused = GetFocus() == hwnd;
    fill(dc, r, field);
    frame(dc, r, focused && enabled ? accent : border);
    int arrowWidth = px(hwnd, 25);
    RECT arrow{r.right - arrowWidth, r.top + 1, r.right - 1, r.bottom - 1};
    fill(dc, arrow, enabled && hovered(hwnd, r) ? hover : field);
    int x = (arrow.left + arrow.right) / 2, y = (arrow.top + arrow.bottom) / 2;
    HPEN pen = CreatePen(PS_SOLID, px(hwnd, 1), enabled ? muted : disabled);
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x - px(hwnd, 4), y - px(hwnd, 2), nullptr);
    LineTo(dc, x, y + px(hwnd, 2)); LineTo(dc, x + px(hwnd, 4), y - px(hwnd, 2));
    SelectObject(dc, old); DeleteObject(pen);
    r.left += px(hwnd, 7); r.right -= arrowWidth;
    auto s = comboText(hwnd, (int)SendMessageW(hwnd, CB_GETCURSEL, 0, 0));
    label(hwnd, dc, r, s.c_str(), enabled ? text : disabled, DT_LEFT | DT_END_ELLIPSIS);
}
LRESULT CALLBACK paintedControl(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR combo) {
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        PAINTSTRUCT ps{};
        HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : (HDC)w;
        if (combo) drawCombo(hwnd, dc); else drawButton(hwnd, dc);
        if (msg == WM_PAINT) EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
    }
    LRESULT result = DefSubclassProc(hwnd, msg, w, l);
    switch (msg) {
    case WM_MOUSEMOVE: case WM_MOUSELEAVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP:
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_ENABLE: case WM_SETTEXT:
    case WM_KEYDOWN: case WM_KEYUP: case BM_SETSTATE: case BM_SETCHECK:
    case CB_SETCURSEL: case CB_RESETCONTENT: case CB_ADDSTRING: case CB_SHOWDROPDOWN:
        InvalidateRect(hwnd, nullptr, FALSE); break;
    case WM_NCDESTROY: RemoveWindowSubclass(hwnd, paintedControl, 1); break;
    }
    return result;
}
LRESULT CALLBACK editControl(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR folderPath) {
    if (folderPath && GetFocus() != hwnd && (msg == WM_PAINT || msg == WM_PRINTCLIENT)) {
        PAINTSTRUCT ps{};
        HDC dc = msg == WM_PAINT ? BeginPaint(hwnd,&ps) : (HDC)w;
        RECT r{}; GetClientRect(hwnd,&r); fill(dc,r,field);
        r.left += px(hwnd,4); r.right -= px(hwnd,4);
        auto path = value(hwnd);
        label(hwnd,dc,r,path.c_str(),text,DT_LEFT|DT_PATH_ELLIPSIS|DT_NOPREFIX);
        if (msg == WM_PAINT) EndPaint(hwnd,&ps);
        return 0;
    }
    if (msg == WM_NCPAINT) {
        HDC dc = GetWindowDC(hwnd);
        RECT r{}; GetWindowRect(hwnd, &r); OffsetRect(&r, -r.left, -r.top);
        if (dc) {
            frame(dc, r, GetFocus() == hwnd && IsWindowEnabled(hwnd) ? accent : border);
            ReleaseDC(hwnd, dc);
        }
        return 0;
    }
    LRESULT result = DefSubclassProc(hwnd, msg, w, l);
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_ENABLE)
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, editControl, 1);
    return result;
}
void drawScrollbar(HWND hwnd, HDC dc) {
    RECT r{}; GetClientRect(hwnd, &r);
    fill(dc, r, canvas);
    SCROLLBARINFO info{sizeof(info)};
    if (!GetScrollBarInfo(hwnd, OBJID_CLIENT, &info)) return;
    int inset = px(hwnd, 2);
    RECT track{r.left + inset, r.top + info.dxyLineButton, r.right - inset, r.bottom - info.dxyLineButton};
    shape(dc, track, field, field, px(hwnd, 4));
    RECT thumb{track.left, info.xyThumbTop, track.right, info.xyThumbBottom};
    if (thumb.bottom > thumb.top) shape(dc, thumb, muted, border, px(hwnd, 4));
    int x = (r.left + r.right) / 2, top = r.top + info.dxyLineButton / 2, bottom = r.bottom - info.dxyLineButton / 2;
    HPEN pen = CreatePen(PS_SOLID, 1, muted);
    HGDIOBJ old = SelectObject(dc, pen);
    int arrow = px(hwnd, 3);
    MoveToEx(dc,x-arrow,top+1,nullptr); LineTo(dc,x,top-arrow); LineTo(dc,x+arrow,top+1);
    MoveToEx(dc,x-arrow,bottom-1,nullptr); LineTo(dc,x,bottom+arrow); LineTo(dc,x+arrow,bottom-1);
    SelectObject(dc,old); DeleteObject(pen);
}
LRESULT CALLBACK scrollControl(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        PAINTSTRUCT ps{};
        HDC dc = msg == WM_PAINT ? BeginPaint(hwnd,&ps) : (HDC)w;
        drawScrollbar(hwnd,dc);
        if (msg == WM_PAINT) EndPaint(hwnd,&ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    LRESULT result = DefSubclassProc(hwnd,msg,w,l);
    switch(msg) {
    case SBM_SETSCROLLINFO: case SBM_SETPOS: case SBM_SETRANGE: case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_SIZE:
        InvalidateRect(hwnd,nullptr,FALSE); break;
    case WM_NCDESTROY: RemoveWindowSubclass(hwnd,scrollControl,1); break;
    }
    return result;
}
INT_PTR CALLBACK warningProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    switch (message) {
    case WM_INITDIALOG:
        theme::window(hwnd);
        theme::control(GetDlgItem(hwnd, IDYES));
        theme::control(GetDlgItem(hwnd, IDNO));
        return TRUE;
    case WM_CTLCOLORDLG: case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
        return theme::colors(message, w, l);
    case WM_COMMAND:
        if (LOWORD(w) == IDYES || LOWORD(w) == IDNO || LOWORD(w) == IDCANCEL) {
            EndDialog(hwnd, LOWORD(w)); return TRUE;
        }
        break;
    case WM_CLOSE: EndDialog(hwnd, IDNO); return TRUE;
    }
    return FALSE;
}
}

namespace theme {
void initialize() {
    canvasBrush = CreateSolidBrush(canvas);
    fieldBrush = CreateSolidBrush(field);
    // Modern Windows also honors the application's preference for shell-owned UI.
    using RtlGetVersionFn = LONG (WINAPI*)(OSVERSIONINFOW*);
    auto version = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    OSVERSIONINFOW os{}; os.dwOSVersionInfoSize = sizeof(os);
    if (version && version(&os) == 0 && os.dwBuildNumber >= 18362) {
        using PreferredModeFn = int (WINAPI*)(int);
        auto mode = reinterpret_cast<PreferredModeFn>(GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), MAKEINTRESOURCEA(135)));
        if (mode) mode(2); // ForceDark.
    }
}
void shutdown() { DeleteObject(canvasBrush); DeleteObject(fieldBrush); }
HBRUSH background() { return canvasBrush; }
void window(HWND hwnd) {
    BOOL yes = TRUE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &yes, sizeof(yes))))
        DwmSetWindowAttribute(hwnd, 19, &yes, sizeof(yes));
    DwmSetWindowAttribute(hwnd, 35, &canvas, sizeof(canvas));
    DwmSetWindowAttribute(hwnd, 36, &text, sizeof(text));
}
void control(HWND hwnd) {
    wchar_t cls[32]{}; GetClassNameW(hwnd, cls, 32);
    if (_wcsicmp(cls, L"BUTTON") == 0) {
        SetWindowSubclass(hwnd, paintedControl, 1, 0);
    } else if (_wcsicmp(cls, L"COMBOBOX") == 0) {
        SetWindowTheme(hwnd, L"DarkMode_CFD", nullptr);
        COMBOBOXINFO info{sizeof(info)};
        if (GetComboBoxInfo(hwnd, &info)) SetWindowTheme(info.hwndList, L"DarkMode_Explorer", nullptr);
        SetWindowSubclass(hwnd, paintedControl, 1, 1);
    } else if (_wcsicmp(cls, L"EDIT") == 0) {
        SetWindowTheme(hwnd, L"DarkMode_CFD", nullptr);
        SetWindowSubclass(hwnd, editControl, 1, 0);
    } else if (_wcsicmp(cls, L"SCROLLBAR") == 0) {
        SetWindowTheme(hwnd,L"DarkMode_Explorer",nullptr);
        SetWindowSubclass(hwnd,scrollControl,1,0);
    }
}
void folderPath(HWND hwnd) { SetWindowSubclass(hwnd,editControl,1,1); }
LRESULT colors(UINT message, WPARAM w, LPARAM l) {
    HDC dc = (HDC)w;
    HWND hwnd = (HWND)l;
    wchar_t cls[32]{}; GetClassNameW(hwnd, cls, 32);
    bool isField = message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX || _wcsicmp(cls, L"EDIT") == 0;
    SetTextColor(dc, IsWindowEnabled(hwnd) ? text : disabled);
    SetBkColor(dc, isField ? field : canvas);
    SetBkMode(dc, OPAQUE);
    return (LRESULT)(isField ? fieldBrush : canvasBrush);
}
void measureCombo(MEASUREITEMSTRUCT& item, UINT dpi) { item.itemHeight = MulDiv(23, dpi, 96); }
void drawComboItem(const DRAWITEMSTRUCT& item) {
    bool selected = (item.itemState & ODS_SELECTED) != 0;
    fill(item.hDC, item.rcItem, selected ? selection : field);
    if (item.itemID == (UINT)-1) return;
    RECT r = item.rcItem; r.left += px(item.hwndItem, 7);
    auto s = comboText(item.hwndItem, (int)item.itemID);
    label(item.hwndItem, item.hDC, r, s.c_str(), text, DT_LEFT | DT_END_ELLIPSIS);
}
bool warnAnonymousWrite(HWND owner) {
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_WRITE_WARNING), owner, warningProc, 0) == IDYES;
}
}
