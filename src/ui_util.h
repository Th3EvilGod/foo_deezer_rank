#pragma once
// Small Win32 helpers shared by the dialogs.

#include "stdafx.h"

namespace dzr {

// Keeps controls glued to dialog edges while the dialog is resized.
class AnchorLayout {
public:
    enum : unsigned { Left = 1, Top = 2, Right = 4, Bottom = 8 };

    void init(HWND dlg) {
        m_dlg = dlg;
        RECT rc;
        GetClientRect(dlg, &rc);
        m_w0 = rc.right;
        m_h0 = rc.bottom;
        RECT wr;
        GetWindowRect(dlg, &wr);
        m_minW = wr.right - wr.left;
        m_minH = wr.bottom - wr.top;
    }

    void add(int id, unsigned anchors) {
        HWND ctl = GetDlgItem(m_dlg, id);
        if (!ctl) return;
        RECT rc;
        GetWindowRect(ctl, &rc);
        MapWindowPoints(HWND_DESKTOP, m_dlg, reinterpret_cast<POINT*>(&rc), 2);
        m_items.push_back({ctl, anchors, rc});
    }

    void apply() {
        RECT rc;
        GetClientRect(m_dlg, &rc);
        const int dx = rc.right - m_w0, dy = rc.bottom - m_h0;
        HDWP dwp = BeginDeferWindowPos(static_cast<int>(m_items.size()));
        for (const auto& it : m_items) {
            RECT r = it.rc;
            if (it.anchors & Right) {
                r.right += dx;
                if (!(it.anchors & Left)) r.left += dx;
            }
            if (it.anchors & Bottom) {
                r.bottom += dy;
                if (!(it.anchors & Top)) r.top += dy;
            }
            if (dwp) dwp = DeferWindowPos(dwp, it.wnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (dwp) EndDeferWindowPos(dwp);
        InvalidateRect(m_dlg, nullptr, TRUE);
    }

    // Call from WM_GETMINMAXINFO so the dialog can't shrink below its designed size.
    void minSize(LPARAM lp) const {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = m_minW * 2 / 3;
        mmi->ptMinTrackSize.y = m_minH * 2 / 3;
    }

private:
    struct Item {
        HWND wnd;
        unsigned anchors;
        RECT rc;
    };
    HWND m_dlg = nullptr;
    int m_w0 = 0, m_h0 = 0, m_minW = 0, m_minH = 0;
    std::vector<Item> m_items;
};

inline void listAddColumn(HWND list, int index, const wchar_t* title, int width, bool right = false) {
    LVCOLUMNW col = {};
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
    col.fmt = right ? LVCFMT_RIGHT : LVCFMT_LEFT;
    col.cx = width;
    col.pszText = const_cast<wchar_t*>(title);
    ListView_InsertColumn(list, index, &col);
}

inline void listSetText(HWND list, int item, int sub, const std::wstring& text) {
    ListView_SetItemText(list, item, sub, const_cast<wchar_t*>(text.c_str()));
}

inline int listSelected(HWND list) {
    return ListView_GetNextItem(list, -1, LVNI_SELECTED);
}

inline std::wstring withThousands(std::int64_t v) {
    std::wstring s = std::to_wstring(v < 0 ? -v : v);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), 1, L',');
    if (v < 0) s.insert(s.begin(), L'-');
    return s;
}

inline std::wstring mmss(int seconds) {
    wchar_t buf[32];
    swprintf_s(buf, L"%d:%02d", seconds / 60, seconds % 60);
    return buf;
}

// Scales a width given in 96-DPI pixels to the window's DPI.
inline int dpiScale(HWND wnd, int px) {
    HDC dc = GetDC(wnd);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(wnd, dc);
    return MulDiv(px, dpi, 96);
}

} // namespace dzr
