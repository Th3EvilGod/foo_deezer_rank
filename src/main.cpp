#include "stdafx.h"
#include "common.h"
#include "version.h"

#include <algorithm>

DECLARE_COMPONENT_VERSION(
    "Deezer Rank",
    DZR_VERSION,
    "Looks up how popular tracks are on Deezer and writes the Deezer rank (0 to 1,000,000, higher is more popular) into a tag.\n\n"
    "Right-click tracks > Deezer Rank > Get Deezer rank.\n"
    "Matches by saved Deezer track ID, then ISRC, then artist/title/album search,\n"
    "then MusicBrainz ISRCs for tracks Deezer's search hides in your country.\n\n"
    "Data from the public Deezer API (api.deezer.com) and MusicBrainz. Not affiliated with Deezer.\n"
    "Uses nlohmann/json (MIT).");

VALIDATE_COMPONENT_FILENAME("foo_deezer_rank.dll");

namespace dzr {

// ---------------------------------------------------------------- settings

static const GUID guid_adv_branch = { 0x7a45622c, 0x148f, 0x4567, { 0xa9, 0xcd, 0x7a, 0xe2, 0x5c, 0xd6, 0xf2, 0xe9 } };
static const GUID guid_adv_rank = { 0x78e1c477, 0x8e0f, 0x483d, { 0x81, 0x5d, 0x32, 0x65, 0xc8, 0x0d, 0x39, 0x2d } };
static const GUID guid_adv_id = { 0xd10cf0d3, 0xeccc, 0x4471, { 0x94, 0xab, 0xb5, 0x73, 0x92, 0x1b, 0xb5, 0x0f } };
static const GUID guid_adv_writeid = { 0xaceb598e, 0xa555, 0x45f2, { 0x8f, 0x7d, 0x13, 0x10, 0xee, 0xdf, 0x50, 0xb9 } };
static const GUID guid_adv_autowrite = { 0xf89d9874, 0x68bd, 0x49f3, { 0xb1, 0x93, 0xc5, 0xc7, 0xc7, 0xbd, 0x06, 0x67 } };
static const GUID guid_adv_mb = { 0x48859a4a, 0xe432, 0x48b1, { 0x93, 0xdf, 0x2e, 0xea, 0x91, 0xeb, 0x4a, 0x2d } };
static const GUID guid_adv_relay = { 0x92c8ee71, 0x412e, 0x47e8, { 0x82, 0xd8, 0x01, 0xc3, 0xb3, 0x6e, 0xb3, 0x79 } };
static const GUID guid_adv_albumfield = { 0x95e309f4, 0x9cc6, 0x4200, { 0x96, 0xa9, 0xdc, 0xc1, 0x76, 0xb7, 0x02, 0x4d } };
static const GUID guid_adv_writealbum = { 0x2ceba8c8, 0x59b2, 0x4e59, { 0xa1, 0xc3, 0x62, 0x1c, 0xed, 0xf0, 0x86, 0x97 } };
static const GUID guid_adv_saved = { 0x6346f32a, 0x33db, 0x41c5, { 0xa8, 0xbd, 0xf8, 0xdb, 0x2b, 0x5d, 0x18, 0x67 } };

static advconfig_branch_factory g_advBranch("Deezer Rank", guid_adv_branch, advconfig_branch::guid_branch_tools, 0);
static advconfig_string_factory g_advRank("Rank tag name", "foo_deezer_rank.rankField", guid_adv_rank, guid_adv_branch, 0, "DEEZER RANK");
static advconfig_string_factory g_advId("Deezer track ID tag name", "foo_deezer_rank.idField", guid_adv_id, guid_adv_branch, 1, "DEEZER TRACK ID");
static advconfig_string_factory g_advAlbumField("Album rank tag name", "foo_deezer_rank.albumField", guid_adv_albumfield, guid_adv_branch, 1.5, "ALBUM DEEZER RANK");
static advconfig_checkbox_factory g_advWriteAlbum("Also write the album rank tag (average rank of the matched Deezer album)", "foo_deezer_rank.writeAlbum", guid_adv_writealbum, guid_adv_branch, 2.5, true);
static advconfig_checkbox_factory g_advWriteId("Also write the Deezer track ID tag (makes refreshes exact)", "foo_deezer_rank.writeId", guid_adv_writeid, guid_adv_branch, 2, true);
static advconfig_checkbox_factory g_advAutoWrite("Write tags automatically after a lookup", "foo_deezer_rank.autoWrite", guid_adv_autowrite, guid_adv_branch, 3, true);
static advconfig_checkbox_factory g_advMb("Ask MusicBrainz for the ISRC when Deezer search finds nothing", "foo_deezer_rank.useMusicBrainz", guid_adv_mb, guid_adv_branch, 5, true);
static advconfig_string_factory g_advRelay("Deezer relay URL (empty = connect directly; see the README for the US relay)", "foo_deezer_rank.relayUrl", guid_adv_relay, guid_adv_branch, 6, "");
static advconfig_checkbox_factory g_advSaved("Use the saved Deezer track ID instead of searching again", "foo_deezer_rank.useSavedId", guid_adv_saved, guid_adv_branch, 4, true);

static pfc::string8 fieldOr(advconfig_string_factory& f, const char* fallback) {
    pfc::string8 raw;
    f.get(raw);
    pfc::string8 v = pfc::string_trim_spacing(raw);
    if (v.is_empty()) v = fallback;
    return v;
}

pfc::string8 rankFieldName() { return fieldOr(g_advRank, "DEEZER RANK"); }
pfc::string8 idFieldName() { return fieldOr(g_advId, "DEEZER TRACK ID"); }
pfc::string8 albumFieldName() { return fieldOr(g_advAlbumField, "ALBUM DEEZER RANK"); }
bool writeAlbumTag() { return g_advWriteAlbum.get(); }
bool writeIdTag() { return g_advWriteId.get(); }
bool autoWriteTags() { return g_advAutoWrite.get(); }
bool useSavedIds() { return g_advSaved.get(); }
bool useMusicBrainz() { return g_advMb.get(); }
std::string relayUrl() {
    pfc::string8 raw;
    g_advRelay.get(raw);
    return pfc::string_trim_spacing(raw).c_str();
}

// ---------------------------------------------------------------- lookup

static void runLookup(metadb_handle_list_cref items) {
    if (items.get_count() == 0) return;
    RowList rows = buildRows(items);
    const bool savedIds = useSavedIds();
    const bool musicBrainz = useMusicBrainz();
    const bool albumRanks = writeAlbumTag();

    // group index -> row indices
    auto groups = std::make_shared<std::vector<std::vector<size_t>>>();
    for (size_t i = 0; i < rows->size(); ++i) {
        const size_t g = (*rows)[i].group;
        if (g >= groups->size()) groups->resize(g + 1);
        (*groups)[g].push_back(i);
    }

    auto cb = threaded_process_callback_lambda::create();
    auto region = std::make_shared<std::string>();
    cb->m_run = [rows, groups, savedIds, musicBrainz, albumRanks, region](threaded_process_status& status, abort_callback& abort) {
        Matcher matcher = makeMatcher(abort);
        matcher.useSavedIds = savedIds;
        matcher.useMusicBrainz = musicBrainz;
        status.set_item("Connecting to Deezer...");
        try {
            *region = matcher.region();
        } catch (exception_aborted const&) {
            throw;
        } catch (std::exception const& e) {
            FB2K_console_formatter() << "Deezer Rank: could not reach Deezer: " << e.what();
        }
        size_t done = 0;
        const size_t total = rows->size();
        for (const auto& g : *groups) {
            abort.check();
            if (g.empty()) continue;
            const Row& first = (*rows)[g.front()];
            pfc::string8 item;
            if (!first.local.album.empty()) item << first.local.album.c_str();
            else item << first.local.artist.c_str() << " - " << first.local.title.c_str();
            status.set_item(item);
            status.set_progress(done, total);

            // Show which track is being looked up and move the bar per track, not per album.
            const pfc::string8 groupName = item;
            const size_t groupStart = done, groupSize = g.size();
            matcher.onProgress = [&status, groupName, groupStart, groupSize, total](size_t index, const std::string& title) {
                pfc::string8 line;
                if (groupSize > 1) line << groupName << "  >  " << title.c_str();
                else line << groupName;
                status.set_item(line);
                status.set_progress(groupStart + std::min(index, groupSize), total);
            };

            std::vector<LocalTrack> locals;
            for (size_t i : g) locals.push_back((*rows)[i].local);
            try {
                auto results = matcher.matchGroup(locals);
                if (albumRanks) matcher.fillAlbumRanks(results);
                for (size_t k = 0; k < g.size(); ++k) {
                    (*rows)[g[k]].result = results[k];
                    (*rows)[g[k]].checked = true;
                }
            } catch (exception_aborted const&) {
                throw;
            } catch (std::exception const& e) {
                for (size_t i : g) {
                    (*rows)[i].checked = true;
                    (*rows)[i].error = e.what();
                }
                FB2K_console_formatter() << "Deezer Rank: lookup failed for \"" << item << "\": " << e.what();
            }
            done += g.size();
            status.set_progress(done, total);
        }
    };
    cb->m_on_done = [rows, region](threaded_process_callback::ctx_t, bool aborted) {
        size_t found = 0, missing = 0, errors = 0;
        for (const auto& r : *rows) {
            if (!r.checked) continue;
            if (!r.error.empty()) ++errors;
            else if (r.result.found) ++found;
            else ++missing;
        }
        FB2K_console_formatter() << "Deezer Rank: " << found << " matched, " << missing << " not found"
                                 << (errors ? (PFC_string_formatter() << ", " << errors << " errors").c_str() : "")
                                 << (aborted ? " (cancelled)" : "")
                                 << ". Deezer region: " << (region->empty() ? "unknown" : region->c_str());
        if (autoWriteTags()) writeTags(*rows, core_api::get_main_window());
        showResults(rows, *region);
    };

    threaded_process::g_run_modeless(cb,
        threaded_process::flag_show_progress | threaded_process::flag_show_abort | threaded_process::flag_show_item | threaded_process::flag_show_delayed,
        core_api::get_main_window(), "Deezer Rank: looking up tracks");
}

static void runManualAlbum(metadb_handle_list_cref items) {
    if (items.get_count() == 0) return;
    RowList rows = buildRows(items);
    std::vector<size_t> all;
    for (size_t i = 0; i < rows->size(); ++i) all.push_back(i);
    if (manualMatchAlbum(core_api::get_main_window(), *rows, all)) {
        if (autoWriteTags()) writeTags(*rows, core_api::get_main_window());
        showResults(rows);
    }
}

static void runManualTrack(metadb_handle_list_cref items) {
    if (items.get_count() != 1) return;
    RowList rows = buildRows(items);
    if (manualMatchTrack(core_api::get_main_window(), *rows, 0)) {
        if (autoWriteTags()) writeTags(*rows, core_api::get_main_window());
        showResults(rows);
    }
}

// ---------------------------------------------------------------- context menu

static const GUID guid_menu_group = { 0xa9adf3cf, 0x4a14, 0x46ae, { 0x93, 0x35, 0x20, 0xd9, 0xf9, 0x62, 0x29, 0xcb } };
static const GUID guid_cmd_get = { 0xc2fe62ea, 0x67d3, 0x4bb2, { 0xae, 0xbc, 0xc6, 0x8d, 0xf2, 0x14, 0x04, 0x33 } };
static const GUID guid_cmd_album = { 0xf1c0c63c, 0x3b1b, 0x4324, { 0xb5, 0xd2, 0xa5, 0xe4, 0xaf, 0x45, 0x9d, 0x05 } };
static const GUID guid_cmd_track = { 0x221f042e, 0x843a, 0x465a, { 0x8a, 0x2f, 0x17, 0xd0, 0x4c, 0x22, 0x8c, 0xf3 } };
static const GUID guid_cmd_remove = { 0xd9c59914, 0x7b1f, 0x4396, { 0xa8, 0x05, 0xeb, 0x79, 0x42, 0x81, 0x55, 0x7f } };

static contextmenu_group_popup_factory g_menuGroup(guid_menu_group, contextmenu_groups::root, "Deezer Rank", 0);

class DeezerMenu : public contextmenu_item_simple {
public:
    enum { cmdGet, cmdAlbum, cmdTrack, cmdRemove, cmdCount };

    GUID get_parent() override { return guid_menu_group; }
    unsigned get_num_items() override { return cmdCount; }

    void get_item_name(unsigned i, pfc::string_base& out) override {
        switch (i) {
        case cmdGet: out = "Get Deezer rank"; break;
        case cmdAlbum: out = "Match album manually..."; break;
        case cmdTrack: out = "Match track manually..."; break;
        case cmdRemove: out = "Remove Deezer rank tags"; break;
        }
    }

    bool context_get_display(unsigned i, metadb_handle_list_cref data, pfc::string_base& out, unsigned& flags, const GUID& caller) override {
        if (i == cmdTrack && data.get_count() != 1) return false;
        return contextmenu_item_simple::context_get_display(i, data, out, flags, caller);
    }

    void context_command(unsigned i, metadb_handle_list_cref data, const GUID&) override {
        switch (i) {
        case cmdGet: runLookup(data); break;
        case cmdAlbum: runManualAlbum(data); break;
        case cmdTrack: runManualTrack(data); break;
        case cmdRemove: removeTags(data, core_api::get_main_window()); break;
        }
    }

    GUID get_item_guid(unsigned i) override {
        switch (i) {
        case cmdGet: return guid_cmd_get;
        case cmdAlbum: return guid_cmd_album;
        case cmdTrack: return guid_cmd_track;
        default: return guid_cmd_remove;
        }
    }

    bool get_item_description(unsigned i, pfc::string_base& out) override {
        switch (i) {
        case cmdGet: out = "Looks up the Deezer rank of the selected tracks and writes it to a tag."; return true;
        case cmdAlbum: out = "Pick the Deezer album for the selected tracks yourself."; return true;
        case cmdTrack: out = "Pick the Deezer track for the selected track yourself."; return true;
        case cmdRemove: out = "Removes the Deezer rank, album rank and Deezer track ID tags."; return true;
        }
        return false;
    }
};

static contextmenu_item_factory_t<DeezerMenu> g_menu;

} // namespace dzr
