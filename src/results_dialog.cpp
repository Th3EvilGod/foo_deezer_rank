#include "stdafx.h"
#include "common.h"
#include "resource.h"
#include "ui_util.h"
#include "core/text.h"

#include <algorithm>
#include <numeric>

namespace dzr {

namespace {

enum Col { colArtist, colTitle, colAlbum, colRank, colAlbumRank, colMatch, colMethod, colCount };

class ResultsDialog {
public:
    static ResultsDialog* g_instance;

    ResultsDialog(RowList rows, std::string region) : m_rows(std::move(rows)), m_region(std::move(region)) {}

    bool create() {
        CreateDialogParamW(core_api::get_my_instance(), MAKEINTRESOURCEW(IDD_RESULTS), core_api::get_main_window(), &ResultsDialog::proc, reinterpret_cast<LPARAM>(this));
        if (!m_wnd) return false;
        ShowWindow(m_wnd, SW_SHOW);
        return true;
    }

    void replace(RowList rows, std::string region) {
        m_rows = std::move(rows);
        if (!region.empty()) m_region = std::move(region);
        m_sortCol = -1;
        resetOrder();
        populate();
        if (IsIconic(m_wnd)) ShowWindow(m_wnd, SW_RESTORE);
        SetForegroundWindow(m_wnd);
    }

private:
    static INT_PTR CALLBACK proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
        ResultsDialog* self = nullptr;
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<ResultsDialog*>(lp);
            self->m_wnd = wnd;
            SetWindowLongPtrW(wnd, DWLP_USER, lp);
        } else {
            self = reinterpret_cast<ResultsDialog*>(GetWindowLongPtrW(wnd, DWLP_USER));
        }
        if (!self) return FALSE;
        const INT_PTR ret = self->handle(msg, wp, lp);
        if (msg == WM_NCDESTROY) {
            if (g_instance == self) g_instance = nullptr;
            delete self;
        }
        return ret;
    }

    INT_PTR handle(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_INITDIALOG: onInit(); return TRUE;
        case WM_SIZE: m_layout.apply(); return FALSE;
        case WM_GETMINMAXINFO: m_layout.minSize(lp); return FALSE;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case IDCANCEL: DestroyWindow(m_wnd); return TRUE;
            case IDC_MATCH_ALBUM: onMatchAlbum(); return TRUE;
            case IDC_MATCH_TRACK: onMatchTrack(); return TRUE;
            case IDC_OPEN: onOpen(); return TRUE;
            case IDC_WRITE: writeTags(*m_rows, m_wnd); return TRUE;
            }
            break;
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr->idFrom == IDC_LIST) {
                if (hdr->code == NM_DBLCLK) { onMatchTrack(); return TRUE; }
                if (hdr->code == LVN_COLUMNCLICK) { onSort(reinterpret_cast<NMLISTVIEW*>(lp)->iSubItem); return TRUE; }
                if (hdr->code == LVN_ITEMCHANGED) { updateButtons(); return TRUE; }
            }
            break;
        }
        case WM_DESTROY:
            modeless_dialog_manager::g_remove(m_wnd);
            return FALSE;
        }
        return FALSE;
    }

    void onInit() {
        m_list = GetDlgItem(m_wnd, IDC_LIST);
        ListView_SetExtendedListViewStyle(m_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        listAddColumn(m_list, colArtist, L"Artist", dpiScale(m_wnd, 140));
        listAddColumn(m_list, colTitle, L"Title", dpiScale(m_wnd, 200));
        listAddColumn(m_list, colAlbum, L"Album", dpiScale(m_wnd, 180));
        listAddColumn(m_list, colRank, L"Deezer rank", dpiScale(m_wnd, 90), true);
        listAddColumn(m_list, colAlbumRank, L"Album rank", dpiScale(m_wnd, 85), true);
        listAddColumn(m_list, colMatch, L"Matched on Deezer", dpiScale(m_wnd, 260));
        listAddColumn(m_list, colMethod, L"How", dpiScale(m_wnd, 80));

        m_layout.init(m_wnd);
        m_layout.add(IDC_LIST, AnchorLayout::Left | AnchorLayout::Top | AnchorLayout::Right | AnchorLayout::Bottom);
        m_layout.add(IDC_SUMMARY, AnchorLayout::Left | AnchorLayout::Bottom);
        for (int id : {IDC_MATCH_ALBUM, IDC_MATCH_TRACK, IDC_OPEN, IDC_WRITE, IDCANCEL}) m_layout.add(id, AnchorLayout::Right | AnchorLayout::Bottom);

        m_dark.AddDialogWithControls(m_wnd);
        modeless_dialog_manager::g_add(m_wnd);

        // Center over the main window.
        RECT mainRc, rc;
        GetWindowRect(core_api::get_main_window(), &mainRc);
        GetWindowRect(m_wnd, &rc);
        const int w = rc.right - rc.left, h = rc.bottom - rc.top;
        SetWindowPos(m_wnd, nullptr, mainRc.left + ((mainRc.right - mainRc.left) - w) / 2, mainRc.top + ((mainRc.bottom - mainRc.top) - h) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);

        resetOrder();
        populate();
    }

    void resetOrder() {
        m_order.resize(m_rows->size());
        std::iota(m_order.begin(), m_order.end(), size_t{0});
    }

    static std::wstring rankText(const Row& r) {
        if (!r.error.empty()) return L"Error";
        if (r.result.found) return withThousands(r.result.track.rank);
        return r.checked ? L"N/A" : L"";
    }

    static std::wstring matchText(const Row& r) {
        if (!r.error.empty()) return wide(r.error);
        if (!r.result.found) return {};
        std::string s = r.result.track.artist + " - " + r.result.track.title;
        if (!r.result.track.albumTitle.empty()) s += "  [" + r.result.track.albumTitle + "]";
        return wide(s);
    }

    void populate() {
        SendMessageW(m_list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(m_list);
        for (size_t pos = 0; pos < m_order.size(); ++pos) {
            const Row& r = (*m_rows)[m_order[pos]];
            LVITEMW it = {};
            it.mask = LVIF_TEXT | LVIF_PARAM;
            it.iItem = static_cast<int>(pos);
            const std::wstring artist = wide(r.local.artist.empty() ? r.local.albumArtist : r.local.artist);
            it.pszText = const_cast<wchar_t*>(artist.c_str());
            it.lParam = static_cast<LPARAM>(m_order[pos]);
            const int idx = ListView_InsertItem(m_list, &it);
            listSetText(m_list, idx, colTitle, wide(r.local.title));
            listSetText(m_list, idx, colAlbum, wide(r.local.album));
            listSetText(m_list, idx, colRank, rankText(r));
            listSetText(m_list, idx, colAlbumRank, r.result.found && r.result.albumRank > 0 ? withThousands(r.result.albumRank) : std::wstring());
            listSetText(m_list, idx, colMatch, matchText(r));
            listSetText(m_list, idx, colMethod, wide(r.result.found ? methodName(r.result.method) : ""));
        }
        SendMessageW(m_list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(m_list, nullptr, TRUE);
        updateSummary();
        updateButtons();
    }

    void updateSummary() {
        size_t found = 0, missing = 0, errors = 0;
        for (const auto& r : *m_rows) {
            if (!r.error.empty()) ++errors;
            else if (r.result.found) ++found;
            else if (r.checked) ++missing;
        }
        std::wstring s = std::to_wstring(m_rows->size()) + L" tracks: " + std::to_wstring(found) + L" matched, " + std::to_wstring(missing) + L" N/A";
        if (errors) s += L", " + std::to_wstring(errors) + L" errors";
        SetDlgItemTextW(m_wnd, IDC_SUMMARY, s.c_str());
        const std::wstring title = m_region.empty() ? std::wstring(L"Deezer Rank") : L"Deezer Rank  (Deezer region: " + wide(m_region) + L")";
        SetWindowTextW(m_wnd, title.c_str());
    }

    // Index into m_rows of the focused/selected list item, or SIZE_MAX.
    size_t selectedRow() const {
        const int sel = listSelected(m_list);
        if (sel < 0) return SIZE_MAX;
        LVITEMW it = {};
        it.mask = LVIF_PARAM;
        it.iItem = sel;
        if (!ListView_GetItem(m_list, &it)) return SIZE_MAX;
        return static_cast<size_t>(it.lParam);
    }

    void updateButtons() {
        const size_t row = selectedRow();
        const bool has = row != SIZE_MAX;
        EnableWindow(GetDlgItem(m_wnd, IDC_MATCH_ALBUM), has);
        EnableWindow(GetDlgItem(m_wnd, IDC_MATCH_TRACK), has);
        EnableWindow(GetDlgItem(m_wnd, IDC_OPEN), has && (*m_rows)[row].result.found);
    }

    void afterManual(const std::vector<size_t>& changed) {
        if (autoWriteTags()) {
            std::vector<Row> subset;
            for (size_t i : changed) subset.push_back((*m_rows)[i]);
            writeTags(subset, m_wnd);
        }
        const size_t keep = selectedRow();
        populate();
        // keep the selection on the same track
        for (int i = 0; i < ListView_GetItemCount(m_list); ++i) {
            LVITEMW it = {};
            it.mask = LVIF_PARAM;
            it.iItem = i;
            if (ListView_GetItem(m_list, &it) && static_cast<size_t>(it.lParam) == keep) {
                ListView_SetItemState(m_list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                ListView_EnsureVisible(m_list, i, FALSE);
                break;
            }
        }
    }

    void onMatchAlbum() {
        const size_t row = selectedRow();
        if (row == SIZE_MAX) return;
        std::vector<size_t> indices;
        const size_t group = (*m_rows)[row].group;
        for (size_t i = 0; i < m_rows->size(); ++i)
            if ((*m_rows)[i].group == group) indices.push_back(i);
        if (manualMatchAlbum(m_wnd, *m_rows, indices)) afterManual(indices);
    }

    void onMatchTrack() {
        const size_t row = selectedRow();
        if (row == SIZE_MAX) return;
        if (manualMatchTrack(m_wnd, *m_rows, row)) afterManual({row});
    }

    void onOpen() {
        const size_t row = selectedRow();
        if (row == SIZE_MAX || !(*m_rows)[row].result.found) return;
        ShellExecuteW(m_wnd, L"open", wide((*m_rows)[row].result.track.link()).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void onSort(int col) {
        m_sortAsc = (col == m_sortCol) ? !m_sortAsc : (col != colRank && col != colAlbumRank);  // ranks sort high to low first
        m_sortCol = col;
        const auto& rows = *m_rows;
        auto key = [&](size_t i) -> std::string {
            const Row& r = rows[i];
            switch (col) {
            case colArtist: return clean(r.local.artist.empty() ? r.local.albumArtist : r.local.artist);
            case colTitle: return clean(r.local.title);
            case colAlbum: return clean(r.local.album);
            case colMatch: return r.result.found ? clean(r.result.track.artist + " " + r.result.track.title) : std::string();
            case colMethod: return r.result.found ? methodName(r.result.method) : "";
            }
            return {};
        };
        std::stable_sort(m_order.begin(), m_order.end(), [&](size_t a, size_t b) {
            if (col == colRank || col == colAlbumRank) {
                auto value = [&](const Row& r) -> std::int64_t {
                    if (!r.result.found) return -1;
                    return col == colRank ? r.result.track.rank : r.result.albumRank;
                };
                const std::int64_t ra = value(rows[a]), rb = value(rows[b]);
                return m_sortAsc ? ra < rb : ra > rb;
            }
            const std::string ka = key(a), kb = key(b);
            return m_sortAsc ? ka < kb : ka > kb;
        });
        populate();
    }

    HWND m_wnd = nullptr;
    HWND m_list = nullptr;
    RowList m_rows;
    std::string m_region;
    std::vector<size_t> m_order;
    int m_sortCol = -1;
    bool m_sortAsc = true;
    AnchorLayout m_layout;
    fb2k::CCoreDarkModeHooks m_dark;
};

ResultsDialog* ResultsDialog::g_instance = nullptr;

} // namespace

void showResults(RowList rows, const std::string& region) {
    if (ResultsDialog::g_instance) {
        ResultsDialog::g_instance->replace(std::move(rows), region);
        return;
    }
    auto* dlg = new ResultsDialog(std::move(rows), region);
    ResultsDialog::g_instance = dlg;
    if (!dlg->create()) {
        ResultsDialog::g_instance = nullptr;
        delete dlg;
        popup_message::g_show("Could not open the Deezer Rank results window.", "Deezer Rank", popup_message::icon_error);
    }
}

} // namespace dzr
