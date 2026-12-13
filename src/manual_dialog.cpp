#include "stdafx.h"
#include "common.h"
#include "resource.h"
#include "ui_util.h"

namespace dzr {

namespace {

class ManualDialog {
public:
    ManualDialog(bool albumMode, std::vector<Row>& rows, std::vector<size_t> indices)
        : m_albumMode(albumMode), m_rows(rows), m_indices(std::move(indices)) {}

    bool run(HWND parent) {
        DialogBoxParamW(core_api::get_my_instance(), MAKEINTRESOURCEW(IDD_MANUAL), parent, &ManualDialog::proc, reinterpret_cast<LPARAM>(this));
        return m_applied;
    }

private:
    static INT_PTR CALLBACK proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
        ManualDialog* self = nullptr;
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<ManualDialog*>(lp);
            self->m_wnd = wnd;
            SetWindowLongPtrW(wnd, DWLP_USER, lp);
        } else {
            self = reinterpret_cast<ManualDialog*>(GetWindowLongPtrW(wnd, DWLP_USER));
        }
        return self ? self->handle(msg, wp, lp) : FALSE;
    }

    INT_PTR handle(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_INITDIALOG:
            onInit();
            return FALSE;  // focus set manually
        case WM_SIZE: m_layout.apply(); return FALSE;
        case WM_GETMINMAXINFO: m_layout.minSize(lp); return FALSE;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case IDC_SEARCH: onSearch(); return TRUE;
            case IDOK: onOk(); return TRUE;
            case IDCANCEL: EndDialog(m_wnd, IDCANCEL); return TRUE;
            }
            break;
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr->idFrom == IDC_CANDS) {
                if (hdr->code == NM_DBLCLK) { onOk(); return TRUE; }
                if (hdr->code == LVN_ITEMCHANGED) { EnableWindow(GetDlgItem(m_wnd, IDOK), listSelected(m_list) >= 0); return TRUE; }
            }
            break;
        }
        }
        return FALSE;
    }

    const Row& first() const { return m_rows[m_indices.front()]; }

    void onInit() {
        m_list = GetDlgItem(m_wnd, IDC_CANDS);
        ListView_SetExtendedListViewStyle(m_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        const LocalTrack& t = first().local;
        const std::string artist = t.albumArtist.empty() ? t.artist : t.albumArtist;
        std::string label, query;
        if (m_albumMode) {
            SetWindowTextW(m_wnd, L"Deezer Rank: match album");
            label = "Album: " + (artist.empty() ? std::string() : artist + " - ") + (t.album.empty() ? std::string("(no album tag)") : t.album) +
                    "   (" + std::to_string(m_indices.size()) + (m_indices.size() == 1 ? " track)" : " tracks)");
            query = (artist.empty() ? std::string() : artist + " ") + t.album;
            listAddColumn(m_list, 0, L"Album", dpiScale(m_wnd, 300));
            listAddColumn(m_list, 1, L"Artist", dpiScale(m_wnd, 190));
            listAddColumn(m_list, 2, L"Tracks", dpiScale(m_wnd, 60), true);
            listAddColumn(m_list, 3, L"Type", dpiScale(m_wnd, 80));
        } else {
            SetWindowTextW(m_wnd, L"Deezer Rank: match track");
            const std::string trackArtist = t.artist.empty() ? t.albumArtist : t.artist;
            label = "Track: " + (trackArtist.empty() ? std::string() : trackArtist + " - ") + t.title + (t.album.empty() ? std::string() : "   [" + t.album + "]");
            query = (trackArtist.empty() ? std::string() : trackArtist + " ") + t.title;
            listAddColumn(m_list, 0, L"Title", dpiScale(m_wnd, 220));
            listAddColumn(m_list, 1, L"Artist", dpiScale(m_wnd, 150));
            listAddColumn(m_list, 2, L"Album", dpiScale(m_wnd, 200));
            listAddColumn(m_list, 3, L"Rank", dpiScale(m_wnd, 80), true);
            listAddColumn(m_list, 4, L"Length", dpiScale(m_wnd, 55), true);
        }
        SetDlgItemTextW(m_wnd, IDC_LABEL, wide(label).c_str());
        SetDlgItemTextW(m_wnd, IDC_QUERY, wide(query).c_str());
        EnableWindow(GetDlgItem(m_wnd, IDOK), FALSE);

        m_layout.init(m_wnd);
        m_layout.add(IDC_LABEL, AnchorLayout::Left | AnchorLayout::Top | AnchorLayout::Right);
        m_layout.add(IDC_QUERY, AnchorLayout::Left | AnchorLayout::Top | AnchorLayout::Right);
        m_layout.add(IDC_SEARCH, AnchorLayout::Right | AnchorLayout::Top);
        m_layout.add(IDC_HINT, AnchorLayout::Left | AnchorLayout::Top | AnchorLayout::Right);
        m_layout.add(IDC_CANDS, AnchorLayout::Left | AnchorLayout::Top | AnchorLayout::Right | AnchorLayout::Bottom);
        m_layout.add(IDOK, AnchorLayout::Right | AnchorLayout::Bottom);
        m_layout.add(IDCANCEL, AnchorLayout::Right | AnchorLayout::Bottom);

        m_dark.AddDialogWithControls(m_wnd);
        SetFocus(GetDlgItem(m_wnd, IDC_QUERY));
        // Search right away with the prefilled query.
        PostMessageW(m_wnd, WM_COMMAND, MAKEWPARAM(IDC_SEARCH, BN_CLICKED), 0);
    }

    std::string queryText() const {
        const int len = GetWindowTextLengthW(GetDlgItem(m_wnd, IDC_QUERY));
        std::wstring w(static_cast<size_t>(len) + 1, L'\0');
        GetDlgItemTextW(m_wnd, IDC_QUERY, w.data(), len + 1);
        w.resize(static_cast<size_t>(len));
        return utf8(w);
    }

    void onSearch() {
        const std::string q = queryText();
        if (q.empty()) return;
        std::vector<DeezerAlbum> albums;
        std::vector<DeezerTrack> tracks;
        const bool albumMode = m_albumMode;
        const bool ok = runWithProgress(m_wnd, "Deezer Rank: searching", [&](abort_callback& abort) {
            Matcher m = makeMatcher(abort);
            std::string kind;
            const std::int64_t id = Matcher::parseLink(q, kind);
            if (id > 0) {
                if (kind == "track") {
                    if (auto t = m.getTrack(id)) {
                        if (albumMode) {
                            if (auto a = m.getAlbum(t->albumId)) albums.push_back(*a);
                        } else {
                            tracks.push_back(*t);
                        }
                    }
                } else if (albumMode) {
                    if (auto a = m.getAlbum(id)) albums.push_back(*a);
                } else if (kind == "album") {
                    tracks = m.getAlbumTracks(id);  // list the album so a track can be picked from it
                } else if (auto t = m.getTrack(id)) {
                    tracks.push_back(*t);
                }
                return;
            }
            if (albumMode) albums = m.searchAlbums(q, 50);
            else tracks = m.searchTracks(q, 50);
        });
        if (!ok) return;
        m_albums = std::move(albums);
        m_tracks = std::move(tracks);
        fill();
    }

    void fill() {
        SendMessageW(m_list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(m_list);
        const size_t n = m_albumMode ? m_albums.size() : m_tracks.size();
        for (size_t i = 0; i < n; ++i) {
            LVITEMW it = {};
            it.mask = LVIF_TEXT;
            it.iItem = static_cast<int>(i);
            std::wstring firstCol = wide(m_albumMode ? m_albums[i].title : m_tracks[i].title);
            it.pszText = firstCol.data();
            const int idx = ListView_InsertItem(m_list, &it);
            if (m_albumMode) {
                const DeezerAlbum& a = m_albums[i];
                listSetText(m_list, idx, 1, wide(a.artist));
                listSetText(m_list, idx, 2, a.trackCount ? std::to_wstring(a.trackCount) : L"");
                listSetText(m_list, idx, 3, wide(a.recordType));
            } else {
                const DeezerTrack& t = m_tracks[i];
                listSetText(m_list, idx, 1, wide(t.artist));
                listSetText(m_list, idx, 2, wide(t.albumTitle));
                listSetText(m_list, idx, 3, withThousands(t.rank));
                listSetText(m_list, idx, 4, t.duration ? mmss(t.duration) : L"");
            }
        }
        SendMessageW(m_list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(m_list, nullptr, TRUE);
        if (n > 0) ListView_SetItemState(m_list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        EnableWindow(GetDlgItem(m_wnd, IDOK), n > 0);
        const std::wstring hint = n == 0 ? L"Nothing found. Try a shorter search, or paste a Deezer link."
                                         : L"Type a search or paste a Deezer link, then pick a result.";
        SetDlgItemTextW(m_wnd, IDC_HINT, hint.c_str());
    }

    void onOk() {
        const int sel = listSelected(m_list);
        if (sel < 0) return;
        if (m_albumMode) {
            if (static_cast<size_t>(sel) >= m_albums.size()) return;
            const std::int64_t albumId = m_albums[static_cast<size_t>(sel)].id;
            std::vector<LocalTrack> locals;
            for (size_t i : m_indices) locals.push_back(m_rows[i].local);
            std::vector<MatchResult> results;
            const bool ok = runWithProgress(m_wnd, "Deezer Rank: reading album", [&](abort_callback& abort) {
                Matcher m = makeMatcher(abort);
                results = m.mapToAlbum(locals, albumId);
            });
            if (!ok) return;
            size_t matched = 0;
            for (size_t k = 0; k < m_indices.size(); ++k) {
                Row& r = m_rows[m_indices[k]];
                r.result = results[k];
                r.checked = true;
                r.error.clear();
                if (r.result.found) ++matched;
            }
            if (matched < m_indices.size()) {
                popup_message::g_show((PFC_string_formatter() << matched << " of " << m_indices.size()
                                       << " tracks lined up with that album. The rest show N/A; you can match them one by one.").c_str(),
                                      "Deezer Rank");
            }
        } else {
            if (static_cast<size_t>(sel) >= m_tracks.size()) return;
            MatchResult picked{true, m_tracks[static_cast<size_t>(sel)], 1.0, MatchMethod::Manual};
            if (writeAlbumTag() && picked.track.albumId > 0) {
                runWithProgress(m_wnd, "Deezer Rank: reading album", [&](abort_callback& abort) {
                    Matcher m = makeMatcher(abort);
                    picked.albumRank = m.albumRank(picked.track.albumId);
                });
            }
            Row& r = m_rows[m_indices.front()];
            r.result = picked;
            r.checked = true;
            r.error.clear();
        }
        m_applied = true;
        EndDialog(m_wnd, IDOK);
    }

    const bool m_albumMode;
    std::vector<Row>& m_rows;
    const std::vector<size_t> m_indices;
    HWND m_wnd = nullptr;
    HWND m_list = nullptr;
    std::vector<DeezerAlbum> m_albums;
    std::vector<DeezerTrack> m_tracks;
    bool m_applied = false;
    AnchorLayout m_layout;
    fb2k::CCoreDarkModeHooks m_dark;
};

} // namespace

bool manualMatchAlbum(HWND parent, std::vector<Row>& rows, const std::vector<size_t>& indices) {
    if (indices.empty()) return false;
    ManualDialog dlg(true, rows, indices);
    return dlg.run(parent);
}

bool manualMatchTrack(HWND parent, std::vector<Row>& rows, size_t index) {
    if (index >= rows.size()) return false;
    ManualDialog dlg(false, rows, {index});
    return dlg.run(parent);
}

} // namespace dzr
