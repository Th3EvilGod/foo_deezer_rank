#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <regex>
#include <set>
#include <sstream>

namespace dzr {

#include "latin_fold.inc"

namespace {

std::u32string decode(const std::string& s) {
    std::u32string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        char32_t cp = 0;
        size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c >> 5) == 0x6 && i + 1 < s.size()) {
            cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            len = 2;
        } else if ((c >> 4) == 0xE && i + 2 < s.size()) {
            cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            len = 3;
        } else if ((c >> 3) == 0x1E && i + 3 < s.size()) {
            cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
            len = 4;
        } else {
            cp = 0xFFFD;
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

void append(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool isSeparator(char32_t c) {
    if (c < 0x80) {
        return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'));
    }
    if (c >= 0x80 && c <= 0xBF) return c != 0xAA && c != 0xB5 && c != 0xBA;
    if (c == 0xD7 || c == 0xF7) return true;
    if (c >= 0x2000 && c <= 0x206F) return true;  // general punctuation
    if (c >= 0x20A0 && c <= 0x20CF) return true;  // currency
    if (c >= 0x2190 && c <= 0x2BFF) return true;  // arrows, math, shapes, symbols
    if (c >= 0x3000 && c <= 0x3004) return true;  // CJK punctuation
    if (c >= 0x3008 && c <= 0x3020) return true;  // CJK brackets
    if (c == 0x30FB) return true;                 // katakana middle dot
    if (c >= 0xFE10 && c <= 0xFE6F) return true;  // vertical/small forms
    if (c >= 0xFF01 && c <= 0xFF0F) return true;  // fullwidth punctuation (normally folded already)
    if (c == 0xFFFD) return true;
    return false;
}

char32_t foldOne(char32_t c, std::string& out) {
    // fullwidth ASCII -> ASCII
    if (c >= 0xFF01 && c <= 0xFF5E) c -= 0xFEE0;
    if (c == 0x3000) c = ' ';
    if (c < 0x80) {
        if (c >= 'A' && c <= 'Z') c += 32;
        append(out, c);
        return c;
    }
    if (c >= 0xC0 && c < 0x250) {
        const char* m = kLatinFold[c - 0xC0];
        if (m && *m) {
            out += m;
            return 'a';
        }
    }
    if (c >= 0x410 && c <= 0x42F) c += 0x20;          // Cyrillic capitals
    else if (c >= 0x400 && c <= 0x40F) c += 0x50;
    else if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) c += 0x20;  // Greek capitals
    append(out, c);
    return c;
}

std::string collapseSpaces(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool space = true;
    for (char ch : s) {
        if (ch == ' ') {
            if (!space) out.push_back(' ');
            space = true;
        } else {
            out.push_back(ch);
            space = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Replaces every separator code point with a space and "&" with " and ".
std::string stripPunct(const std::string& folded) {
    std::string out;
    for (char32_t c : decode(folded)) {
        if (c == '&') {
            out += " and ";
        } else if (c == '\'' || c == 0x2019 || c == 0x2018) {
            // apostrophes join words ("don't" -> "dont")
        } else if (isSeparator(c)) {
            out.push_back(' ');
        } else {
            append(out, c);
        }
    }
    return collapseSpaces(out);
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string w;
    while (in >> w) out.push_back(w);
    return out;
}

} // namespace

std::string fold(const std::string& utf8) {
    std::string out;
    out.reserve(utf8.size());
    for (char32_t c : decode(utf8)) foldOne(c, out);
    return out;
}

std::string clean(const std::string& utf8) {
    return stripPunct(fold(utf8));
}

std::string core(const std::string& utf8) {
    std::string s = fold(utf8);
    // fullwidth brackets were folded to ASCII already
    static const std::regex brackets(R"(\([^\)]*\)|\[[^\]]*\]|\{[^\}]*\})");
    static const std::regex feat(R"(\s(feat|ft|featuring)\.?\s.*$)");
    static const std::regex suffix(R"(\s-\s.*(remaster|version|edit|mix|live|mono|stereo|demo|instrumental).*$)");
    s = std::regex_replace(s, brackets, " ");
    s = std::regex_replace(s, feat, " ");
    s = std::regex_replace(s, suffix, " ");
    return stripPunct(s);
}

double levRatio(const std::string& a8, const std::string& b8) {
    if (a8 == b8) return 1.0;
    const std::u32string a = decode(a8), b = decode(b8);
    if (a.empty() || b.empty()) return 0.0;
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t sub = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, sub});
        }
        std::swap(prev, cur);
    }
    return 1.0 - static_cast<double>(prev[b.size()]) / static_cast<double>(std::max(a.size(), b.size()));
}

double tokenCover(const std::string& a, const std::string& b) {
    auto wa = words(a), wb = words(b);
    std::set<std::string> sa(wa.begin(), wa.end()), sb(wb.begin(), wb.end());
    if (sa.empty() || sb.empty()) return 0.0;
    const auto& small = sa.size() <= sb.size() ? sa : sb;
    const auto& big = sa.size() <= sb.size() ? sb : sa;
    size_t hit = 0;
    for (const auto& w : small) hit += big.count(w);
    return static_cast<double>(hit) / static_cast<double>(small.size());
}

double titleSim(const std::string& a, const std::string& b) {
    const std::string va[2] = {clean(a), core(a)};
    const std::string vb[2] = {clean(b), core(b)};
    double best = 0.0;
    for (const auto& x : va)
        for (const auto& y : vb)
            if (!x.empty() && !y.empty()) best = std::max(best, levRatio(x, y));
    return best;
}

double albumSim(const std::string& a, const std::string& b) {
    return std::max(titleSim(a, b), 0.9 * tokenCover(core(a), core(b)));
}

double artistSim(const std::vector<std::string>& localArtists, const std::string& candidate) {
    const std::string c = clean(candidate);
    double best = 0.0;
    for (const auto& la : localArtists) {
        const std::string a = clean(la);
        if (a.empty() || c.empty()) continue;
        best = std::max({best, levRatio(a, c), 0.9 * tokenCover(a, c)});
    }
    return best;
}

std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

} // namespace dzr
