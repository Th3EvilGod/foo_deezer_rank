#pragma once
// Deezer lookup and matching logic. Portable C++: networking is injected as a callback.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace dzr {

struct LocalTrack {
    std::string title;
    std::string artist;
    std::string albumArtist;
    std::string album;
    std::string isrc;
    int trackNumber = 0;       // 0 = unknown
    double lengthSeconds = 0;  // 0 = unknown
    std::int64_t savedId = 0;  // DEEZER TRACK ID tag from an earlier run or manual match
};

struct DeezerTrack {
    std::int64_t id = 0;
    std::string title;
    std::string titleShort;
    std::string artist;
    std::int64_t albumId = 0;
    std::string albumTitle;
    std::int64_t rank = 0;
    int duration = 0;
    int position = 0;
    std::string isrc;
    std::string link() const { return "https://www.deezer.com/track/" + std::to_string(id); }
};

struct DeezerAlbum {
    std::int64_t id = 0;
    std::string title;
    std::string artist;
    int trackCount = 0;
    std::string recordType;
    std::string releaseDate;
};

enum class MatchMethod { None, SavedId, Isrc, Search, Album, Manual, MusicBrainz };
const char* methodName(MatchMethod m);

struct MatchResult {
    bool found = false;
    DeezerTrack track;
    double score = 0;
    MatchMethod method = MatchMethod::None;
    std::int64_t albumRank = 0;  // average rank of all tracks on the matched Deezer album, 0 = unknown
};

// Fetches a URL and returns the response body. Throws std::exception on network errors.
using HttpGet = std::function<std::string(const std::string& url)>;
// Throws to abort (for example when the user presses Cancel).
using AbortCheck = std::function<void()>;
// Sleeps for the given milliseconds while still honoring aborts.
using SleepFn = std::function<void(int ms)>;

class Matcher {
public:
    Matcher(HttpGet get, AbortCheck abort, SleepFn sleep);

    bool useSavedIds = true;
    // When Deezer's search finds nothing (it hides tracks not licensed in your country),
    // look the recording up on MusicBrainz and try its ISRCs on Deezer.
    bool useMusicBrainz = true;
    // Where Deezer API requests go. Point this at a relay (for example a Cloudflare Worker
    // placed in the US) to get another country's catalog instead of your own.
    std::string apiBase = "https://api.deezer.com";

    // Country Deezer thinks the requests come from (two-letter code), or "" if unknown.
    std::string region();

    // Called as each track of a group is looked at (index into the group, title).
    std::function<void(size_t, const std::string&)> onProgress;

    // Matches all tracks of one album (or a single track). Results are in input order.
    std::vector<MatchResult> matchGroup(const std::vector<LocalTrack>& tracks);

    // Manual album match: maps local tracks onto the given Deezer album's tracklist.
    std::vector<MatchResult> mapToAlbum(const std::vector<LocalTrack>& tracks, std::int64_t albumId);

    std::vector<DeezerAlbum> searchAlbums(const std::string& query, int limit = 25);
    std::vector<DeezerTrack> searchTracks(const std::string& query, int limit = 25);
    std::optional<DeezerTrack> getTrack(std::int64_t id);
    std::optional<DeezerAlbum> getAlbum(std::int64_t id);
    std::optional<DeezerTrack> getTrackByIsrc(const std::string& isrc);
    std::vector<DeezerTrack> getAlbumTracks(std::int64_t albumId, std::string* albumTitleOut = nullptr);

    // Average rank of all tracks on a Deezer album (cached per Matcher), 0 if unknown.
    std::int64_t albumRank(std::int64_t albumId);
    // Sets albumRank on every found result.
    void fillAlbumRanks(std::vector<MatchResult>& results);

    // Reads a Deezer album/track id out of a pasted link like https://www.deezer.com/en/album/123.
    // kind is set to "album" or "track". Returns 0 when nothing was found.
    static std::int64_t parseLink(const std::string& text, std::string& kind);

private:
    std::string request(const std::string& pathAndQuery);  // returns body, handles quota errors
    std::optional<MatchResult> searchOne(const LocalTrack& t);
    std::optional<std::int64_t> findAlbum(const std::vector<LocalTrack>& tracks);
    std::optional<MatchResult> viaMusicBrainz(const LocalTrack& t);
    // Finds the album through the artist's own album list. Deezer's search hides tracks that
    // aren't licensed in your country, but artist album lists and album track lists don't.
    std::optional<std::int64_t> findAlbumViaArtist(const std::vector<LocalTrack>& tracks, const std::string& albumTitle);
    std::vector<std::int64_t> searchArtists(const std::string& name);
    std::vector<DeezerAlbum> artistAlbums(std::int64_t artistId);
    // Maps still-unmatched tracks (or ones matched to another album) onto an album's tracklist.
    size_t mapOnto(const std::vector<LocalTrack>& tracks, std::vector<MatchResult>& res, std::int64_t albumId, MatchMethod method);
    void consolidate(const std::vector<LocalTrack>& tracks, std::vector<MatchResult>& res, bool allowAlbumSearch);
    std::string mbRequest(const std::string& url);
    std::vector<DeezerTrack> fetchTrackList(std::int64_t albumId);  // /album/{id}/tracks, cached

    std::map<std::int64_t, std::vector<DeezerTrack>> m_trackLists;
    std::map<std::int64_t, std::int64_t> m_albumRanks;
    std::map<std::string, std::vector<std::int64_t>> m_artistSearch;
    std::map<std::int64_t, std::vector<DeezerAlbum>> m_artistAlbums;
    HttpGet m_get;
    AbortCheck m_abort;
    SleepFn m_sleep;
};

} // namespace dzr
