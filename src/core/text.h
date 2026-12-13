#pragma once
// Text normalization and similarity helpers used for matching local tags to Deezer data.
// Portable C++ (no Windows or foobar2000 dependencies) so it can be unit tested anywhere.

#include <string>
#include <vector>

namespace dzr {

// Lowercase, strip common diacritics, map fullwidth ASCII to ASCII. Output is UTF-8.
std::string fold(const std::string& utf8);

// fold() + "&" -> "and", punctuation removed, whitespace collapsed.
std::string clean(const std::string& utf8);

// clean() of the title with bracketed parts, "feat." credits and " - Remastered ..." style suffixes removed.
std::string core(const std::string& utf8);

// 1.0 = identical, 0.0 = nothing in common (normalized Levenshtein on code points).
double levRatio(const std::string& a, const std::string& b);

// Share of the shorter string's words that also appear in the longer one.
double tokenCover(const std::string& a, const std::string& b);

// Best similarity across clean()/core() variants of both strings.
double titleSim(const std::string& a, const std::string& b);

// Album titles: titleSim plus partial credit for word overlap.
double albumSim(const std::string& a, const std::string& b);

// Best similarity between any of the local artist names and the candidate artist.
double artistSim(const std::vector<std::string>& localArtists, const std::string& candidate);

// Percent-encodes a UTF-8 string for use in a URL query value.
std::string urlEncode(const std::string& s);

} // namespace dzr
