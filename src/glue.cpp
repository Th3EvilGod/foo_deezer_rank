#include "stdafx.h"
#include "common.h"
#include "version.h"

#include <cstdlib>

namespace dzr {

// ---------------------------------------------------------------- strings

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::wstring wide(const char* s) { return wide(std::string(s ? s : "")); }

std::string utf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// ---------------------------------------------------------------- reading tracks

static std::string meta(const file_info& fi, const char* name) {
    const char* v = fi.meta_get(name, 0);
    return v ? std::string(v) : std::string();
}

static std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

RowList buildRows(metadb_handle_list_cref items) {
    auto rows = std::make_shared<std::vector<Row>>();
    const pfc::string8 idField = idFieldName();
    std::map<std::string, size_t> groupIds;

    for (size_t i = 0; i < items.get_count(); ++i) {
        Row row;
        row.handle = items[i];
        const char* path = row.handle->get_path();
        metadb_info_container::ptr info;
        if (row.handle->get_info_ref(info)) {
            const file_info& fi = info->info();
            row.local.title = meta(fi, "TITLE");
            row.local.artist = meta(fi, "ARTIST");
            row.local.albumArtist = meta(fi, "ALBUM ARTIST");
            if (row.local.albumArtist.empty()) row.local.albumArtist = meta(fi, "ALBUMARTIST");
            row.local.album = meta(fi, "ALBUM");
            row.local.isrc = meta(fi, "ISRC");
            row.local.trackNumber = atoi(meta(fi, "TRACKNUMBER").c_str());
            row.local.lengthSeconds = fi.get_length();
            row.local.savedId = _atoi64(meta(fi, idField).c_str());
        }
        if (row.local.title.empty()) row.local.title = pfc::string_filename(path).c_str();

        // Tracks in the same folder with the same album tag are treated as one album.
        std::string key;
        if (!row.local.album.empty()) {
            std::string dir = path ? path : "";
            const auto slash = dir.find_last_of("\\/");
            if (slash != std::string::npos) dir.resize(slash);
            key = lower(row.local.album) + "|" + lower(dir);
        } else {
            key = std::string("#single|") + (path ? path : "") + "|" + std::to_string(row.handle->get_subsong_index());
        }
        auto it = groupIds.find(key);
        if (it == groupIds.end()) it = groupIds.emplace(key, groupIds.size()).first;
        row.group = it->second;
        rows->push_back(std::move(row));
    }
    return rows;
}

// ---------------------------------------------------------------- network

std::string httpGet(const std::string& url, abort_callback& abort) {
    auto req = http_client::get()->create_request("GET");
    req->add_header("Accept", "application/json");
    if (url.find("musicbrainz.org") != std::string::npos)  // MusicBrainz asks clients to identify themselves
        req->add_header("User-Agent", "foo_deezer_rank/" DZR_VERSION " ( https://github.com/Th3EvilGod/foo_deezer_rank )");
    file::ptr f = req->run_ex(url.c_str(), abort);
    std::string body;
    char buf[8192];
    for (;;) {
        const size_t n = f->read(buf, sizeof buf, abort);
        if (n == 0) break;
        body.append(buf, n);
        if (body.size() > 16 * 1024 * 1024) throw exception_io_data("Deezer response too large");
    }
    return body;
}

Matcher makeMatcher(abort_callback& abort) {
    Matcher m(
        [&abort](const std::string& url) { return httpGet(url, abort); },
        [&abort]() { abort.check(); },
        [&abort](int ms) { abort.sleep(ms / 1000.0); });
    const std::string relay = relayUrl();
    if (!relay.empty()) m.apiBase = relay;
    return m;
}

// ---------------------------------------------------------------- tags

struct TagValues {
    std::string rank, id, albumRank;
};

void writeTags(const std::vector<Row>& rows, HWND parent) {
    const pfc::string8 rankField = rankFieldName(), idField = idFieldName(), albumField = albumFieldName();
    const bool writeId = writeIdTag(), writeAlbum = writeAlbumTag();

    metadb_handle_list list;
    auto values = std::make_shared<std::map<const metadb_handle*, TagValues>>();
    for (const auto& r : rows) {
        if (!r.result.found || !r.handle.is_valid()) continue;
        list.add_item(r.handle);
        TagValues v;
        v.rank = std::to_string(r.result.track.rank);
        v.id = std::to_string(r.result.track.id);
        if (r.result.albumRank > 0) v.albumRank = std::to_string(r.result.albumRank);
        (*values)[r.handle.get_ptr()] = v;
    }
    list.remove_duplicates();
    if (list.get_count() == 0) return;

    auto filter = file_info_filter::create([values, rankField, idField, albumField, writeId, writeAlbum](trackRef location, t_filestats, file_info& info) -> bool {
        auto it = values->find(location.get_ptr());
        if (it == values->end()) return false;
        bool changed = false;
        auto set = [&](const char* field, const std::string& value) {
            const char* cur = info.meta_get(field, 0);
            if (cur == nullptr || value != cur || info.meta_get_count_by_name(field) != 1) {
                info.meta_set(field, value.c_str());
                changed = true;
            }
        };
        set(rankField, it->second.rank);
        if (writeId) set(idField, it->second.id);
        if (writeAlbum && !it->second.albumRank.empty()) set(albumField, it->second.albumRank);
        return changed;
    });
    metadb_io_v2::get()->update_info_async(list, filter, parent, metadb_io_v2::op_flag_delay_ui, nullptr);
}

void removeTags(metadb_handle_list_cref items, HWND parent) {
    if (items.get_count() == 0) return;
    const pfc::string8 rankField = rankFieldName(), idField = idFieldName(), albumField = albumFieldName();
    auto filter = file_info_filter::create([rankField, idField, albumField](trackRef, t_filestats, file_info& info) -> bool {
        bool changed = false;
        for (const char* f : {rankField.c_str(), idField.c_str(), albumField.c_str()}) {
            if (info.meta_find(f) != SIZE_MAX) {
                info.meta_remove_field(f);
                changed = true;
            }
        }
        return changed;
    });
    metadb_io_v2::get()->update_info_async(items, filter, parent, metadb_io_v2::op_flag_delay_ui, nullptr);
}

// ---------------------------------------------------------------- progress helper

bool runWithProgress(HWND parent, const char* title, std::function<void(abort_callback&)> fn) {
    auto ok = std::make_shared<bool>(false);
    auto error = std::make_shared<std::string>();
    auto cb = threaded_process_callback_lambda::create();
    cb->m_run = [fn, ok, error](threaded_process_status&, abort_callback& abort) {
        try {
            fn(abort);
            *ok = true;
        } catch (exception_aborted const&) {
            throw;
        } catch (std::exception const& e) {
            *error = e.what();
        }
    };
    threaded_process::g_run_modal(cb, threaded_process::flag_show_abort, parent, title);
    if (!error->empty()) {
        popup_message::g_show((PFC_string_formatter() << "Deezer request failed:\n" << error->c_str()).c_str(), "Deezer Rank", popup_message::icon_error);
    }
    return *ok;
}

} // namespace dzr
