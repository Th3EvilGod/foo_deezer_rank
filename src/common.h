#pragma once
// Shared types and helpers for the foobar2000 side of the component.

#include "stdafx.h"
#include "core/matcher.h"

namespace dzr {

// One selected track and what we found for it.
struct Row {
    metadb_handle_ptr handle;
    LocalTrack local;
    MatchResult result;
    size_t group = 0;     // tracks with the same album tag in the same folder share a group
    bool checked = false; // false until a lookup ran for this row
    std::string error;    // network or API error text, if any
};
using RowList = std::shared_ptr<std::vector<Row>>;

// Settings (Preferences > Advanced > Tools > Deezer Rank)
pfc::string8 rankFieldName();
pfc::string8 idFieldName();
pfc::string8 albumFieldName();
bool writeAlbumTag();
bool writeIdTag();
bool autoWriteTags();
bool useSavedIds();
bool useMusicBrainz();
std::string relayUrl();

// Builds rows from a selection, reading tags and grouping by album + folder.
RowList buildRows(metadb_handle_list_cref items);

// HTTP GET through foobar2000's own HTTP client (respects its proxy settings).
std::string httpGet(const std::string& url, abort_callback& abort);

// Creates a Matcher bound to the given abort callback.
Matcher makeMatcher(abort_callback& abort);

// Writes rank/id tags for the found rows. Rows without a match are left alone.
void writeTags(const std::vector<Row>& rows, HWND parent);

// Removes the rank/id tags from the given tracks.
void removeTags(metadb_handle_list_cref items, HWND parent);

// UTF-8 <-> UTF-16 helpers
std::wstring wide(const std::string& s);
std::wstring wide(const char* s);
std::string utf8(const std::wstring& s);

// Results window (modeless, single instance). Replaces the content if already open.
void showResults(RowList rows, const std::string& region = std::string());

// Manual match dialogs. Return true when something was matched; rows are updated in place.
bool manualMatchAlbum(HWND parent, std::vector<Row>& rows, const std::vector<size_t>& indices);
bool manualMatchTrack(HWND parent, std::vector<Row>& rows, size_t index);

// Runs fn on a worker thread with a progress dialog that only shows up if it takes a while.
// Returns false if the user cancelled or fn threw (the error is shown).
bool runWithProgress(HWND parent, const char* title, std::function<void(abort_callback&)> fn);

} // namespace dzr
