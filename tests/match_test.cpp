// Linux/desktop test harness for the portable matching core.
// Usage: match_test tracks.json   (array of {title, artist, album_artist, album, isrc, tracknumber, length})
// Mode "album <id>" maps the tracks onto a given Deezer album instead; "each" matches every track separately.

#include "../src/core/matcher.h"
#include "../src/core/text.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

static std::string httpGet(const std::string& url) {
    std::string cmd = "curl -s -m 20 -A 'foo_deezer_rank-tests/0.1 ( https://github.com/Th3EvilGod/foo_deezer_rank )' '" + url + "'";
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) throw std::runtime_error("popen failed");
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
    if (pclose(p) != 0) throw std::runtime_error("curl failed: " + url);
    return out;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: match_test tracks.json [album <id>]\n";
        return 2;
    }
    std::ifstream in(argv[1]);
    nlohmann::json j = nlohmann::json::parse(in);
    std::vector<dzr::LocalTrack> tracks;
    for (const auto& t : j) {
        dzr::LocalTrack lt;
        lt.title = t.value("title", "");
        lt.artist = t.value("artist", "");
        lt.albumArtist = t.value("album_artist", "");
        lt.album = t.value("album", "");
        lt.isrc = t.value("isrc", "");
        lt.trackNumber = t.value("tracknumber", 0);
        lt.lengthSeconds = t.value("length", 0.0);
        lt.savedId = t.value("deezer_id", 0LL);
        tracks.push_back(lt);
    }
    dzr::Matcher m(httpGet, [] {}, [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); });
    std::vector<dzr::MatchResult> res;
    if (argc >= 4 && std::string(argv[2]) == "album") {
        res = m.mapToAlbum(tracks, std::stoll(argv[3]));
    } else if (argc >= 3 && std::string(argv[2]) == "each") {
        // every track on its own, like a library of loose files
        for (const auto& t : tracks) res.push_back(m.matchGroup({t}).front());
    } else {
        res = m.matchGroup(tracks);
    }
    m.fillAlbumRanks(res);
    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto& r = res[i];
        printf("%-40.40s -> ", tracks[i].title.c_str());
        if (!r.found) { printf("N/A\n"); continue; }
        printf("%7lld (album %7lld)  %-32.32s | %-18.18s | %-30.30s %.2f %s\n", (long long)r.track.rank, (long long)r.albumRank, r.track.title.c_str(),
               r.track.artist.c_str(), r.track.albumTitle.c_str(), r.score, dzr::methodName(r.method));
    }
    std::string kind;
    auto id = dzr::Matcher::parseLink("https://www.deezer.com/en/album/664124241?utm=x", kind);
    printf("parseLink: %s %lld\n", kind.c_str(), (long long)id);
    printf("core: [%s] [%s] [%s]\n", dzr::core("Bohemian Rhapsody - Remastered 2011").c_str(), dzr::core("Señorita (feat. X) [Live]").c_str(),
           dzr::clean("ＤＡＲＫ　ＳＯＵＬＳ Original Soundtrack").c_str());
    return 0;
}
