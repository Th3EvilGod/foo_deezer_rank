#include "matcher.h"
#include "text.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <stdexcept>

using json = nlohmann::json;

namespace dzr {

const char* methodName(MatchMethod m) {
    switch (m) {
    case MatchMethod::SavedId: return "Saved ID";
    case MatchMethod::Isrc: return "ISRC";
    case MatchMethod::Search: return "Search";
    case MatchMethod::Album: return "Album";
    case MatchMethod::Manual: return "Manual";
    case MatchMethod::MusicBrainz: return "MusicBrainz ISRC";
    default: return "";
    }
}

namespace {


// Deezer allows 50 requests per 5 seconds; stay under that across all threads.
std::mutex g_throttleMutex;
std::deque<std::chrono::steady_clock::time_point> g_requests;
const size_t kMaxRequests = 40;
const auto kWindow = std::chrono::seconds(5);

// MusicBrainz allows one request per second.
std::mutex g_mbMutex;
std::chrono::steady_clock::time_point g_mbLast{};

std::string str(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return {};
    return it->get<std::string>();
}

std::int64_t num(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end()) return 0;
    if (it->is_number_integer()) return it->get<std::int64_t>();
    if (it->is_number()) return static_cast<std::int64_t>(it->get<double>());
    if (it->is_string()) {
        try { return std::stoll(it->get<std::string>()); } catch (...) { return 0; }
    }
    return 0;
}

DeezerTrack parseTrack(const json& j) {
    DeezerTrack t;
    t.id = num(j, "id");
    t.title = str(j, "title");
    t.titleShort = str(j, "title_short");
    t.rank = num(j, "rank");
    t.duration = static_cast<int>(num(j, "duration"));
    t.position = static_cast<int>(num(j, "track_position"));
    t.isrc = str(j, "isrc");
    auto a = j.find("artist");
    if (a != j.end() && a->is_object()) t.artist = str(*a, "name");
    auto al = j.find("album");
    if (al != j.end() && al->is_object()) {
        t.albumId = num(*al, "id");
        t.albumTitle = str(*al, "title");
    }
    return t;
}

DeezerAlbum parseAlbum(const json& j) {
    DeezerAlbum a;
    a.id = num(j, "id");
    a.title = str(j, "title");
    a.trackCount = static_cast<int>(num(j, "nb_tracks"));
    a.recordType = str(j, "record_type");
    a.releaseDate = str(j, "release_date");
    auto ar = j.find("artist");
    if (ar != j.end() && ar->is_object()) a.artist = str(*ar, "name");
    return a;
}

// "Rudimental feat. Foxes" -> "Rudimental", "Misho & Ofelya" -> "Misho"
std::string primaryArtist(const std::string& artist) {
    static const std::regex sep(R"(\s+(feat\.?|ft\.?|featuring|with|vs\.?|x)\s+|\s*[&,;]\s*)", std::regex::icase);
    std::smatch m;
    if (std::regex_search(artist, m, sep) && m.position(0) > 0) return artist.substr(0, static_cast<size_t>(m.position(0)));
    return artist;
}

std::string noQuotes(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), '"'), s.end());
    return s;
}

struct Scored {
    double total = 0;
    bool ok = false;
};

// Words that mark a different recording of the same song.
const char* const kVersionWords[] = {"instrumental", "karaoke", "acapella", "cappella", "live", "session", "sessions", "remix", "rmx",
                                     "acoustic", "cover", "demo", "sped", "slowed", "nightcore", "reverb", "orchestral", "unplugged",
                                     "rehearsal", "radio", "extended", "dub", "bootleg", "mashup", "8d"};

std::set<std::string> versionWords(const std::string& title) {
    std::set<std::string> out;
    const std::string c = " " + clean(title) + " ";
    for (const char* w : kVersionWords)
        if (c.find(std::string(" ") + w + " ") != std::string::npos) out.insert(w);
    return out;
}

// Penalty when the candidate is a different version (live, remix, instrumental...) than the local track.
double versionPenalty(const std::string& local, const std::string& candidate) {
    const auto a = versionWords(local), b = versionWords(candidate);
    double p = 0;
    for (const auto& w : b)
        if (!a.count(w)) p += 0.08;
    for (const auto& w : a)
        if (!b.count(w)) p += 0.05;
    return std::min(p, 0.2);
}

Scored scoreCandidate(const LocalTrack& t, const DeezerTrack& c, const std::string& albumTitle) {
    const double ts = std::max(titleSim(t.title, c.title), c.titleShort.empty() ? 0.0 : titleSim(t.title, c.titleShort));
    const double ars = artistSim({t.artist, t.albumArtist}, c.artist);
    const double als = t.album.empty() ? 0.5 : albumSim(t.album, albumTitle);
    double ds = 0.5;
    if (t.lengthSeconds > 0 && c.duration > 0) {
        const double d = std::abs(t.lengthSeconds - c.duration);
        ds = d <= 3 ? 1.0 : std::max(0.0, 1.0 - (d - 3) / 30.0);
    }
    Scored s;
    s.total = 0.5 * ts + 0.25 * ars + 0.15 * als + 0.10 * ds - versionPenalty(t.title, c.title);
    s.ok = ts >= 0.85 && (ars >= 0.6 || als >= 0.8) && ds > 0.2 && s.total >= 0.72;
    return s;
}

} // namespace

Matcher::Matcher(HttpGet get, AbortCheck abort, SleepFn sleep)
    : m_get(std::move(get)), m_abort(std::move(abort)), m_sleep(std::move(sleep)) {}

std::string Matcher::request(const std::string& pathAndQuery) {
    std::string base = apiBase.empty() ? std::string("https://api.deezer.com") : apiBase;
    while (!base.empty() && base.back() == '/') base.pop_back();
    const std::string url = base + pathAndQuery;
    for (int attempt = 0; attempt < 5; ++attempt) {
        m_abort();
        for (;;) {
            std::chrono::milliseconds wait{0};
            {
                std::lock_guard<std::mutex> lock(g_throttleMutex);
                const auto now = std::chrono::steady_clock::now();
                while (!g_requests.empty() && now - g_requests.front() >= kWindow) g_requests.pop_front();
                if (g_requests.size() < kMaxRequests) {
                    g_requests.push_back(now);
                    break;
                }
                wait = std::chrono::duration_cast<std::chrono::milliseconds>(kWindow - (now - g_requests.front())) + std::chrono::milliseconds(20);
            }
            m_sleep(static_cast<int>(wait.count()));
            m_abort();
        }
        std::string body = m_get(url);
        // Retry when Deezer is throttling (error code 4), busy (700) or returns something that isn't JSON.
        json j = json::parse(body, nullptr, false);
        bool retry = j.is_discarded();
        if (!retry && j.is_object() && j.contains("error") && j["error"].is_object()) {
            const auto code = num(j["error"], "code");
            retry = code == 4 || code == 700;
        }
        if (retry) {
            m_sleep(1500 * (attempt + 1));
            continue;
        }
        return body;
    }
    throw std::runtime_error("Deezer kept refusing requests (rate limit or service busy). Try again in a minute.");
}

std::string Matcher::region() {
    json j = json::parse(request("/infos"), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return {};
    return str(j, "country_iso");
}

std::vector<DeezerAlbum> Matcher::searchAlbums(const std::string& query, int limit) {
    std::vector<DeezerAlbum> out;
    json j = json::parse(request("/search/album?q=" + urlEncode(query) + "&limit=" + std::to_string(limit)), nullptr, false);
    if (j.is_discarded() || !j.contains("data") || !j["data"].is_array()) return out;
    for (const auto& a : j["data"]) out.push_back(parseAlbum(a));
    return out;
}

std::vector<DeezerTrack> Matcher::searchTracks(const std::string& query, int limit) {
    std::vector<DeezerTrack> out;
    json j = json::parse(request("/search?q=" + urlEncode(query) + "&limit=" + std::to_string(limit)), nullptr, false);
    if (j.is_discarded() || !j.contains("data") || !j["data"].is_array()) return out;
    for (const auto& t : j["data"]) out.push_back(parseTrack(t));
    return out;
}

std::optional<DeezerTrack> Matcher::getTrack(std::int64_t id) {
    json j = json::parse(request("/track/" + std::to_string(id)), nullptr, false);
    if (j.is_discarded() || j.contains("error") || num(j, "id") == 0) return std::nullopt;
    return parseTrack(j);
}

std::optional<DeezerAlbum> Matcher::getAlbum(std::int64_t id) {
    json j = json::parse(request("/album/" + std::to_string(id)), nullptr, false);
    if (j.is_discarded() || j.contains("error") || num(j, "id") == 0) return std::nullopt;
    return parseAlbum(j);
}

std::optional<DeezerTrack> Matcher::getTrackByIsrc(const std::string& isrc) {
    std::string code;
    for (char c : isrc)
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) code.push_back(static_cast<char>(toupper(static_cast<unsigned char>(c))));
    if (code.size() != 12) return std::nullopt;
    json j = json::parse(request("/track/isrc:" + code), nullptr, false);
    if (j.is_discarded() || j.contains("error") || num(j, "id") == 0) return std::nullopt;
    return parseTrack(j);
}

std::vector<DeezerTrack> Matcher::fetchTrackList(std::int64_t albumId) {
    auto cached = m_trackLists.find(albumId);
    if (cached != m_trackLists.end()) return cached->second;
    std::vector<DeezerTrack> out;
    std::string next = "/album/" + std::to_string(albumId) + "/tracks?limit=100";
    int pages = 0;
    while (!next.empty() && pages++ < 20) {
        json j = json::parse(request(next), nullptr, false);
        next.clear();
        if (j.is_discarded() || !j.contains("data") || !j["data"].is_array()) break;
        for (const auto& t : j["data"]) {
            DeezerTrack dt = parseTrack(t);
            dt.albumId = albumId;
            out.push_back(dt);
        }
        const std::string nextUrl = str(j, "next");
        const auto pos = nextUrl.find("api.deezer.com");
        if (pos != std::string::npos) next = nextUrl.substr(pos + std::string("api.deezer.com").size());
    }
    // Number tracks by order if Deezer did not return positions.
    for (size_t i = 0; i < out.size(); ++i)
        if (out[i].position == 0) out[i].position = static_cast<int>(i + 1);
    m_trackLists[albumId] = out;
    return out;
}

std::vector<DeezerTrack> Matcher::getAlbumTracks(std::int64_t albumId, std::string* albumTitleOut) {
    json album = json::parse(request("/album/" + std::to_string(albumId)), nullptr, false);
    if (album.is_discarded() || album.contains("error")) return {};
    const std::string title = str(album, "title");
    if (albumTitleOut) *albumTitleOut = title;
    std::string artist;
    if (album.contains("artist") && album["artist"].is_object()) artist = str(album["artist"], "name");

    // The album object embeds only some tracks; the tracks endpoint has all of them with ranks.
    std::vector<DeezerTrack> out = fetchTrackList(albumId);
    for (auto& dt : out) {
        dt.albumTitle = title;
        if (dt.artist.empty()) dt.artist = artist;
    }
    return out;
}

std::int64_t Matcher::albumRank(std::int64_t albumId) {
    if (albumId <= 0) return 0;
    auto cached = m_albumRanks.find(albumId);
    if (cached != m_albumRanks.end()) return cached->second;
    const auto tracks = fetchTrackList(albumId);
    std::int64_t sum = 0;
    for (const auto& t : tracks) sum += t.rank;
    const std::int64_t avg = tracks.empty() ? 0 : (sum + static_cast<std::int64_t>(tracks.size()) / 2) / static_cast<std::int64_t>(tracks.size());
    m_albumRanks[albumId] = avg;
    return avg;
}

void Matcher::fillAlbumRanks(std::vector<MatchResult>& results) {
    for (auto& r : results) {
        m_abort();
        if (r.found && r.track.albumId > 0) r.albumRank = albumRank(r.track.albumId);
    }
}

std::string Matcher::mbRequest(const std::string& url) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        m_abort();
        for (;;) {
            std::chrono::milliseconds wait{0};
            {
                std::lock_guard<std::mutex> lock(g_mbMutex);
                const auto now = std::chrono::steady_clock::now();
                const auto next = g_mbLast + std::chrono::milliseconds(1100);
                if (now >= next) {
                    g_mbLast = now;
                    break;
                }
                wait = std::chrono::duration_cast<std::chrono::milliseconds>(next - now);
            }
            m_sleep(static_cast<int>(wait.count()) + 10);
        }
        std::string body = m_get(url);
        json j = json::parse(body, nullptr, false);
        if (j.is_discarded() || (j.is_object() && j.contains("error"))) {
            m_sleep(1500 * (attempt + 1));  // "server is busy" or over the rate limit
            continue;
        }
        return body;
    }
    return {};
}

std::optional<MatchResult> Matcher::viaMusicBrainz(const LocalTrack& t) {
    const std::string artist = noQuotes(primaryArtist(t.artist.empty() ? t.albumArtist : t.artist));
    const std::string title = noQuotes(t.title);
    if (artist.empty() || title.empty()) return std::nullopt;
    const std::string q = "recording:\"" + title + "\" AND artist:\"" + artist + "\"";
    const std::string body = mbRequest("https://musicbrainz.org/ws/2/recording?fmt=json&limit=15&query=" + urlEncode(q));
    json j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.contains("recordings") || !j["recordings"].is_array()) return std::nullopt;

    struct Cand { double lengthDiff; std::string isrc; };
    std::vector<Cand> cands;
    for (const auto& r : j["recordings"]) {
        if (!r.contains("isrcs") || !r["isrcs"].is_array() || r["isrcs"].empty()) continue;
        const std::string rt = str(r, "title");
        if (titleSim(t.title, rt) < 0.85 || versionPenalty(t.title, rt) > 0) continue;
        std::string ra;
        if (r.contains("artist-credit") && r["artist-credit"].is_array() && !r["artist-credit"].empty()) ra = str(r["artist-credit"][0], "name");
        if (artistSim({t.artist, t.albumArtist}, ra) < 0.6) continue;
        double diff = 5.0;  // unknown length: middle of the pack
        const auto ms = num(r, "length");
        if (ms > 0 && t.lengthSeconds > 0) {
            diff = std::abs(t.lengthSeconds - ms / 1000.0);
            if (diff > 15) continue;
        }
        for (const auto& i : r["isrcs"])
            if (i.is_string()) cands.push_back({diff, i.get<std::string>()});
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.lengthDiff < b.lengthDiff; });

    std::set<std::string> tried;
    for (const auto& c : cands) {
        if (tried.size() >= 4) break;
        if (!tried.insert(c.isrc).second) continue;
        if (auto dt = getTrackByIsrc(c.isrc)) {
            if (titleSim(t.title, dt->title) >= 0.85 || (!dt->titleShort.empty() && titleSim(t.title, dt->titleShort) >= 0.85))
                return MatchResult{true, *dt, 0.9, MatchMethod::MusicBrainz};
        }
    }
    return std::nullopt;
}

std::optional<MatchResult> Matcher::searchOne(const LocalTrack& t) {
    const std::string fullArtist = noQuotes(t.artist.empty() ? t.albumArtist : t.artist);
    const std::string mainArtist = noQuotes(primaryArtist(fullArtist));
    const std::string title = noQuotes(t.title);
    const std::string titleCore = core(t.title);
    if (title.empty()) return std::nullopt;

    // Most specific first; the loop stops as soon as a strong match turns up.
    std::vector<std::string> queries;
    std::vector<std::string> artists;
    if (!fullArtist.empty()) artists.push_back(fullArtist);
    if (!mainArtist.empty() && mainArtist != fullArtist) artists.push_back(mainArtist);
    for (const auto& a : artists) {
        queries.push_back("artist:\"" + a + "\" track:\"" + title + "\"");
        if (!titleCore.empty() && titleCore != clean(t.title)) queries.push_back("artist:\"" + a + "\" track:\"" + titleCore + "\"");
    }
    if (!t.album.empty()) queries.push_back("track:\"" + titleCore + "\" album:\"" + core(t.album) + "\"");
    for (const auto& a : artists) queries.push_back(a + " " + (titleCore.empty() ? title : titleCore));
    if (artists.empty()) queries.push_back(titleCore.empty() ? title : titleCore);

    std::optional<MatchResult> best;
    for (const auto& q : queries) {
        for (const auto& c : searchTracks(q, 15)) {
            const Scored s = scoreCandidate(t, c, c.albumTitle);
            if (!s.ok) continue;
            const bool better = !best || s.total > best->score + 0.02 ||
                                (std::abs(s.total - best->score) <= 0.02 && c.rank > best->track.rank);
            if (better) {
                MatchResult r;
                r.found = true;
                r.track = c;
                r.score = s.total;
                r.method = MatchMethod::Search;
                best = r;
            }
        }
        if (best && best->score >= 0.9) break;
    }
    return best;
}

std::optional<std::int64_t> Matcher::findAlbum(const std::vector<LocalTrack>& tracks) {
    const LocalTrack& t0 = tracks.front();
    const std::string mainArtist = t0.albumArtist.empty() ? t0.artist : t0.albumArtist;
    std::map<std::int64_t, DeezerAlbum> cands;
    std::vector<std::string> queries;
    if (!mainArtist.empty()) queries.push_back(mainArtist + " " + core(t0.album));
    queries.push_back(core(t0.album));
    queries.push_back(t0.album);
    for (const auto& q : queries)
        for (const auto& a : searchAlbums(q, 25)) cands[a.id] = a;

    double bestScore = 0;
    std::int64_t bestId = 0;
    for (const auto& kv : cands) {
        const DeezerAlbum& a = kv.second;
        const double als = albumSim(t0.album, a.title);
        if (als < 0.75) continue;
        const double ars = artistSim({mainArtist, t0.artist}, a.artist);
        const int n = a.trackCount, m = static_cast<int>(tracks.size());
        const double cnt = 1.0 - std::min(1.0, std::abs(n - m) / static_cast<double>(std::max({n, m, 1})));
        const double s = 0.6 * als + 0.2 * ars + 0.2 * cnt;
        if (s > bestScore) {
            bestScore = s;
            bestId = a.id;
        }
    }
    if (bestId == 0) return std::nullopt;
    return bestId;
}

std::vector<std::int64_t> Matcher::searchArtists(const std::string& name) {
    const std::string key = clean(name);
    auto cached = m_artistSearch.find(key);
    if (cached != m_artistSearch.end()) return cached->second;
    std::vector<std::int64_t> ids;
    json j = json::parse(request("/search/artist?q=" + urlEncode(name) + "&limit=10"), nullptr, false);
    if (!j.is_discarded() && j.contains("data") && j["data"].is_array()) {
        for (const auto& a : j["data"]) {
            if (ids.size() >= 3) break;
            if (artistSim({name}, str(a, "name")) >= 0.9) ids.push_back(num(a, "id"));
        }
    }
    m_artistSearch[key] = ids;
    return ids;
}

std::vector<DeezerAlbum> Matcher::artistAlbums(std::int64_t artistId) {
    auto cached = m_artistAlbums.find(artistId);
    if (cached != m_artistAlbums.end()) return cached->second;
    std::vector<DeezerAlbum> out;
    std::string next = "/artist/" + std::to_string(artistId) + "/albums?limit=100";
    int pages = 0;
    while (!next.empty() && pages++ < 5) {
        json j = json::parse(request(next), nullptr, false);
        next.clear();
        if (j.is_discarded() || !j.contains("data") || !j["data"].is_array()) break;
        for (const auto& a : j["data"]) out.push_back(parseAlbum(a));
        const std::string nextUrl = str(j, "next");
        const auto pos = nextUrl.find("api.deezer.com");
        if (pos != std::string::npos) next = nextUrl.substr(pos + std::string("api.deezer.com").size());
    }
    m_artistAlbums[artistId] = out;
    return out;
}

std::optional<std::int64_t> Matcher::findAlbumViaArtist(const std::vector<LocalTrack>& tracks, const std::string& albumTitle) {
    if (albumTitle.empty() || tracks.empty()) return std::nullopt;

    // Artist names to try: album artist, the most common track artist, and its main name.
    std::vector<std::string> names;
    auto addName = [&](const std::string& n) {
        if (n.empty()) return;
        const std::string c = clean(n);
        if (c == "various artists" || c == "various" || c == "va") return;
        for (const auto& e : names)
            if (clean(e) == c) return;
        names.push_back(n);
    };
    addName(tracks.front().albumArtist);
    std::map<std::string, int> artistCount;
    for (const auto& t : tracks)
        if (!t.artist.empty()) artistCount[t.artist]++;
    std::string common;
    int top = 0;
    for (const auto& kv : artistCount)
        if (kv.second > top) { top = kv.second; common = kv.first; }
    addName(common);
    addName(primaryArtist(common));
    addName(primaryArtist(tracks.front().albumArtist));

    std::vector<std::int64_t> artists;
    for (const auto& n : names) {
        for (auto id : searchArtists(n))
            if (std::find(artists.begin(), artists.end(), id) == artists.end() && artists.size() < 4) artists.push_back(id);
    }

    double best = 0;
    std::int64_t bestId = 0;
    for (auto artistId : artists) {
        for (const auto& a : artistAlbums(artistId)) {
            double s = albumSim(albumTitle, a.title);
            if (s < 0.8) continue;
            if (clean(albumTitle) == clean(a.title)) s += 0.05;
            if (tracks.size() >= 3 && a.recordType == "album") s += 0.03;
            s -= versionPenalty(albumTitle, a.title);
            if (s > best) { best = s; bestId = a.id; }
        }
    }
    if (bestId == 0) return std::nullopt;
    return bestId;
}

size_t Matcher::mapOnto(const std::vector<LocalTrack>& tracks, std::vector<MatchResult>& res, std::int64_t albumId, MatchMethod method) {
    std::string albumTitle;
    const auto albumTracks = getAlbumTracks(albumId, &albumTitle);
    size_t mapped = 0;
    for (size_t i = 0; i < tracks.size(); ++i) {
        m_abort();
        if (res[i].method == MatchMethod::SavedId || res[i].method == MatchMethod::Isrc) continue;
        if (res[i].found && res[i].track.albumId == albumId) continue;
        std::optional<MatchResult> best;
        for (const auto& c : albumTracks) {
            Scored s = scoreCandidate(tracks[i], c, albumTitle);
            if (!s.ok) continue;
            if (tracks[i].trackNumber && tracks[i].trackNumber == c.position) s.total += 0.05;
            if (!best || s.total > best->score) best = MatchResult{true, c, s.total, method};
        }
        if (best) {
            res[i] = *best;
            ++mapped;
        }
    }
    return mapped;
}

void Matcher::consolidate(const std::vector<LocalTrack>& tracks, std::vector<MatchResult>& res, bool allowAlbumSearch) {
    if (tracks.size() < 2 || tracks.front().album.empty()) return;
    const std::string& localAlbum = tracks.front().album;
    std::map<std::int64_t, int> counts;
    std::map<std::int64_t, std::string> titles;
    for (const auto& r : res) {
        if (!r.found || !r.track.albumId) continue;
        counts[r.track.albumId]++;
        titles[r.track.albumId] = r.track.albumTitle;
    }
    // Prefer an album whose title matches the local album tag, even if only one track found it.
    std::int64_t albumId = 0;
    double bestSim = 0;
    int bestCount = 0;
    for (const auto& kv : counts) {
        const double s = albumSim(localAlbum, titles[kv.first]) - versionPenalty(localAlbum, titles[kv.first]);
        if (s < 0.8) continue;
        if (s > bestSim + 0.01 || (std::abs(s - bestSim) <= 0.01 && kv.second > bestCount)) {
            bestSim = s;
            bestCount = kv.second;
            albumId = kv.first;
        }
    }
    if (!albumId) {
        int top = 0;
        for (const auto& kv : counts)
            if (kv.second > top) { top = kv.second; albumId = kv.first; }
        const double need = std::max(2.0, 0.4 * static_cast<double>(tracks.size()));
        if (top < need) {
            albumId = 0;
            if (allowAlbumSearch && tracks.size() >= 3)
                if (auto a = findAlbum(tracks)) albumId = *a;
        }
    }
    if (albumId) mapOnto(tracks, res, albumId, MatchMethod::Album);
}

std::vector<MatchResult> Matcher::matchGroup(const std::vector<LocalTrack>& tracks) {
    std::vector<MatchResult> res(tracks.size());
    auto progress = [&](size_t i) {
        if (onProgress) onProgress(i, tracks[i].title);
    };
    auto unresolved = [&]() {
        size_t n = 0;
        for (const auto& r : res) n += r.found ? 0 : 1;
        return n;
    };

    // 1. Exact: saved Deezer ID, then ISRC.
    for (size_t i = 0; i < tracks.size(); ++i) {
        m_abort();
        const LocalTrack& t = tracks[i];
        if (useSavedIds && t.savedId > 0) {
            progress(i);
            if (auto dt = getTrack(t.savedId)) {
                res[i] = MatchResult{true, *dt, 1.0, MatchMethod::SavedId};
                continue;
            }
        }
        if (!t.isrc.empty()) {
            progress(i);
            if (auto dt = getTrackByIsrc(t.isrc)) {
                if (t.title.empty() || titleSim(t.title, dt->title) >= 0.5) res[i] = MatchResult{true, *dt, 1.0, MatchMethod::Isrc};
            }
        }
    }

    // 2. Albums: find the album in the artist's catalog and match the tracks against it.
    //    This also sees albums Deezer's search hides in your country, and it gives the main release.
    const bool albumGroup = tracks.size() >= 2 && !tracks.front().album.empty();
    if (albumGroup && unresolved() > 0) {
        progress(0);
        if (auto a = findAlbumViaArtist(tracks, tracks.front().album)) mapOnto(tracks, res, *a, MatchMethod::Album);
    }

    // 3. Search each remaining track.
    for (size_t i = 0; i < tracks.size(); ++i) {
        if (res[i].found) continue;
        m_abort();
        progress(i);
        if (auto r = searchOne(tracks[i])) res[i] = *r;
    }

    // 4. A loose track that search missed: look through the artist's albums and singles.
    if (tracks.size() == 1 && !res[0].found) {
        const LocalTrack& t = tracks[0];
        for (const std::string& title : {t.album, t.title}) {
            if (title.empty() || res[0].found) continue;
            if (auto a = findAlbumViaArtist(tracks, title)) mapOnto(tracks, res, *a, MatchMethod::Album);
        }
    }

    // 5. Line every track of an album up with the album most of them matched to.
    consolidate(tracks, res, true);

    // 6. Last resort for tracks Deezer's search hides: MusicBrainz -> ISRC -> Deezer.
    if (useMusicBrainz && unresolved() > 0) {
        bool added = false;
        for (size_t i = 0; i < tracks.size(); ++i) {
            if (res[i].found) continue;
            m_abort();
            progress(i);
            if (auto r = viaMusicBrainz(tracks[i])) {
                res[i] = *r;
                added = true;
                // Found the album itself: match the rest of the tracks against it right away.
                if (albumGroup && albumSim(tracks.front().album, r->track.albumTitle) >= 0.8) mapOnto(tracks, res, r->track.albumId, MatchMethod::Album);
            }
        }
        if (added) consolidate(tracks, res, false);
    }
    return res;
}

std::vector<MatchResult> Matcher::mapToAlbum(const std::vector<LocalTrack>& tracks, std::int64_t albumId) {
    std::vector<MatchResult> res(tracks.size());
    std::string albumTitle;
    const auto albumTracks = getAlbumTracks(albumId, &albumTitle);

    struct Pair { double score; size_t local; size_t remote; };
    std::vector<Pair> pairs;
    for (size_t i = 0; i < tracks.size(); ++i) {
        for (size_t j = 0; j < albumTracks.size(); ++j) {
            const DeezerTrack& c = albumTracks[j];
            const double ts = std::max(titleSim(tracks[i].title, c.title), c.titleShort.empty() ? 0.0 : titleSim(tracks[i].title, c.titleShort));
            const bool pos = tracks[i].trackNumber > 0 && tracks[i].trackNumber == c.position;
            double ds = 0.5;
            const bool lengthKnown = tracks[i].lengthSeconds > 0 && c.duration > 0;
            if (lengthKnown) {
                const double d = std::abs(tracks[i].lengthSeconds - c.duration);
                ds = d <= 3 ? 1.0 : std::max(0.0, 1.0 - (d - 3) / 30.0);
            }
            if (ts >= 0.6 || (pos && (ds >= 0.9 || !lengthKnown))) pairs.push_back({ts + (pos ? 0.15 : 0.0) + 0.1 * ds, i, j});
        }
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.score > b.score; });
    std::vector<bool> usedLocal(tracks.size()), usedRemote(albumTracks.size());
    for (const auto& p : pairs) {
        if (usedLocal[p.local] || usedRemote[p.remote]) continue;
        usedLocal[p.local] = usedRemote[p.remote] = true;
        res[p.local] = MatchResult{true, albumTracks[p.remote], p.score, MatchMethod::Manual};
    }
    const std::int64_t avg = albumRank(albumId);
    for (auto& r : res)
        if (r.found) r.albumRank = avg;
    return res;
}

std::int64_t Matcher::parseLink(const std::string& text, std::string& kind) {
    static const std::regex re(R"((album|track)/(\d+))");
    std::smatch m;
    if (std::regex_search(text, m, re)) {
        kind = m[1].str();
        try { return std::stoll(m[2].str()); } catch (...) { return 0; }
    }
    // A bare number: caller decides whether it is an album or a track.
    std::string digits;
    for (char c : text)
        if (c >= '0' && c <= '9') digits.push_back(c);
        else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return 0;
    kind.clear();
    if (digits.empty() || digits.size() > 18) return 0;
    return std::stoll(digits);
}

} // namespace dzr
