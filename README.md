# foo_deezer_rank

A foobar2000 component that looks up how popular your tracks are on Deezer and writes the Deezer rank into a tag, the same way Dynamic Range Meter writes `DYNAMIC RANGE`.

The Deezer rank runs from 0 to 1,000,000. Higher means more popular. Deezer recalculates it every day from streams.

## Install

1. Download `foo_deezer_rank.fb2k-component` from the latest [build](../../actions) or release.
2. foobar2000 > File > Preferences > Components > Install... > pick the file > Apply (foobar2000 restarts).

Works in 32-bit and 64-bit foobar2000 (v1.5 or newer; dark mode needs v2).

## Use

Select tracks, right-click > **Deezer Rank**:

| Command | What it does |
| --- | --- |
| Get Deezer rank | Looks up every selected track and writes the tags. A results window lists each track with its rank, or N/A if it wasn't found. |
| Match album manually... | Search Deezer (or paste an album link) and pick the right album for the selected tracks. |
| Match track manually... | Same for one track. Shown when exactly one track is selected. |
| Remove Deezer rank tags | Deletes all three tags again. |

In the results window you can also select a row and click **Match album...** or **Match track...** (or double-click a row), sort by any column, and open the matched track on Deezer.

### Tags written

| Tag | Example | Notes |
| --- | --- | --- |
| `DEEZER RANK` | `435097` | The rank. |
| `ALBUM DEEZER RANK` | `193363` | Average rank of all tracks on the matched Deezer album (like `ALBUM DYNAMIC RANGE`). For a loose single this is the album or compilation it matched on. |
| `DEEZER TRACK ID` | `3069067941` | The Deezer track it matched. Next time the rank is refreshed straight from this ID, so manual matches stick. |

Tracks that aren't found are not touched.

### Columns UI column

Preferences > Display > Columns UI > Playlist view > Columns > New:

- Display: `$if2(%deezer rank%,N/A)`
- Sort: `$num($if2(%deezer rank%,0),7)`

## How matching works

For each album (tracks with the same album tag in the same folder) or loose track:

1. Saved `DEEZER TRACK ID` tag (refresh only), then the `ISRC` tag if present. Both are exact.
2. Albums: find the album in the artist's own Deezer album list and match the tracks against its tracklist. Deezer doesn't filter artist album lists by country, so this finds the original release even when search hides it.
3. Search each remaining track by artist + title, then title + album, scored on title, artist, album and length.
4. A loose track that search missed: look through the artist's albums and singles.
5. Line the tracks of an album up with the Deezer album whose title matches the album tag (or the one most of them matched).
6. Still nothing: look the recording up on MusicBrainz and try its ISRCs on Deezer. Slow (MusicBrainz allows one request a second), so it only runs for tracks nothing else found.

Live, remix, instrumental, acoustic and similar versions are scored down unless your tag says the same, so the studio version wins.

**Region note:** Deezer's API answers based on the country you connect from. Tracks that aren't licensed there are hidden from search, and an ISRC lookup returns the version that is licensed there (often a compilation with a lower rank). Step 2 gets around this for albums (it finds the original release through the artist's album list), and step 6 recovers most other hidden tracks, though those can come back as a lower-ranked compilation version.

To use the US catalog instead, deploy the small Cloudflare Worker in [`relay/`](relay/) and paste its URL into Preferences > Advanced > Tools > Deezer Rank > Deezer relay URL. The results window title shows which Deezer region answered.

## Settings

Preferences > Advanced > Tools > Deezer Rank: tag names, whether to write the album rank and ID tags, whether to write tags automatically, whether to reuse saved IDs, whether to use the MusicBrainz fallback, and the Deezer relay URL.

## Build

GitHub Actions builds it on every push (`.github/workflows/build.yml`). Locally:

```
git clone --recursive https://github.com/Th3EvilGod/foo_deezer_rank
cmake -S . -B build -A x64      # or -A Win32 for 32-bit
cmake --build build --config Release
```

Uses the foobar2000 SDK (via reupen's mirrors as submodules) and nlohmann/json (MIT). Data comes from the public Deezer API and MusicBrainz. Not affiliated with Deezer.
