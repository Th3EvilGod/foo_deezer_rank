# foo_deezer_rank

A foobar2000 component that looks up how popular your tracks are on Deezer and writes the Deezer rank into a tag, the same way Dynamic Range Meter writes `DYNAMIC RANGE`.

The Deezer rank runs from 0 to 1,000,000. Higher means more popular. Deezer recalculates it every day from streams.

## Install

1. Download `foo_deezer_rank.fb2k-component` from the latest [build](../../actions) or release.
2. foobar2000 > File > Preferences > Components > Install... > pick the file > Apply (foobar2000 restarts).

Requires foobar2000 v2.0 or newer, 64-bit.

## Use

Select tracks, right-click > **Deezer Rank**:

| Command | What it does |
| --- | --- |
| Get Deezer rank | Looks up every selected track and writes the tags. A results window lists each track with its rank, or N/A if it wasn't found. |
| Match album manually... | Search Deezer (or paste an album link) and pick the right album for the selected tracks. |
| Match track manually... | Same for one track. Shown when exactly one track is selected. |
| Remove Deezer rank tags | Deletes the tags again. |

In the results window you can also select a row and click **Match album...** or **Match track...** (or double-click a row), sort by any column, and open the matched track on Deezer.

### Tags written

| Tag | Example | Notes |
| --- | --- | --- |
| `DEEZER RANK` | `435097` | The rank. |
| `DEEZER TRACK ID` | `3069067941` | The Deezer track it matched. Next time the rank is refreshed straight from this ID, so manual matches stick. |

Tracks that aren't found are not touched.

### Columns UI column

Preferences > Display > Columns UI > Playlist view > Columns > New:

- Display: `$if2(%deezer rank%,N/A)`
- Sort: `$num($if2(%deezer rank%,0),7)`

## How matching works

For each track, in this order:

1. Saved `DEEZER TRACK ID` tag (refresh only).
2. `ISRC` tag, if present (exact).
3. Search by artist + title, then title + album, scored on title, artist, album and length.
4. Tracks from the same album in the same folder are lined up against the Deezer album most of them matched, which also catches tracks the search missed.

## Settings

Preferences > Advanced > Tools > Deezer Rank: tag names, whether to write the ID tag, whether to write tags automatically, and whether to reuse saved IDs.

## Build

GitHub Actions builds it on every push (`.github/workflows/build.yml`). Locally:

```
git clone --recursive https://github.com/Th3EvilGod/foo_deezer_rank
cmake -S . -B build -A x64
cmake --build build --config Release
```

Uses the foobar2000 SDK (via reupen's mirrors as submodules) and nlohmann/json (MIT). Data comes from the public Deezer API. Not affiliated with Deezer.
