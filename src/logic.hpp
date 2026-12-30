#pragma once
// Pure text logic (no game code), so it can be tested outside the game.
#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace lz {
    inline std::string lower(std::string_view s) {
        std::string o(s);
        for (auto& c : o) c = char(std::tolower((unsigned char)c));
        return o;
    }
    inline std::string trim(std::string s) {
        while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
        size_t i = 0;
        while (i < s.size() && std::isspace((unsigned char)s[i])) i++;
        return s.substr(i);
    }
    inline std::string alnum(std::string_view s) {
        std::string o;
        for (unsigned char c : s) if (std::isalnum(c)) o += char(std::tolower(c));
        return o;
    }
    inline bool sameName(std::string const& a, std::string const& b) { return lower(trim(a)) == lower(trim(b)); }

    // "sp", "sps", "sp3", "12sp"
    inline bool isSpWord(std::string w) {
        while (!w.empty() && std::isdigit((unsigned char)w.back())) w.pop_back();
        size_t i = 0;
        while (i < w.size() && std::isdigit((unsigned char)w[i])) i++;
        w = w.substr(i);
        return w == "sp" || w == "sps" || w == "spos" || w == "stpos" || w == "starpos" || w == "pos" || w == "start" || w == "startpo";
    }

    // Does `name` look like a StartPos copy of `base`?
    inline bool isStartPosCopy(std::string const& name, std::string const& base) {
        auto a = alnum(name), b = alnum(base);
        if (b.empty() || a == b) return false;
        // Level names stop at 20 characters, so copies of long names are cut short.
        std::string rest;
        if (auto p = a.find(b); p != std::string::npos) rest = a.substr(0, p) + a.substr(p + b.size());
        else {
            size_t n = 0;
            while (n < a.size() && n < b.size() && a[n] == b[n]) n++;
            if (b.size() < 11 || n < 8) return false;
            rest = a.substr(n);
        }
        if (rest.find("startpos") != std::string::npos || rest.find("starpos") != std::string::npos || isSpWord(rest)) return true;
        // Words of the name that are not part of the base name.
        std::set<std::string> baseWords;
        auto words = [](std::string const& s) {
            std::vector<std::string> v; std::string w;
            for (unsigned char c : s) { if (std::isalnum(c)) w += char(std::tolower(c)); else if (!w.empty()) { v.push_back(w); w.clear(); } }
            if (!w.empty()) v.push_back(w);
            return v;
        };
        for (auto& w : words(base)) baseWords.insert(w);
        for (auto& w : words(name)) if (!baseWords.count(w) && isSpWord(w)) return true;
        return false;
    }

    // Query for "<name><suffix>" that fits in the 20 characters a level name can have.
    inline std::string cutQuery(std::string base, std::string const& suffix) {
        base = trim(base);
        if (base.size() + suffix.size() > 20) base = trim(base.substr(0, 20 - suffix.size()));
        return base + suffix;
    }

    // StartPos objects (id 31) of a decompressed level string, always enabled, without repeats.
    inline std::string startPosObjects(std::string_view level, int* count = nullptr) {
        std::string out; std::set<std::string> seen; int n = 0; bool header = true;
        while (!level.empty()) {
            auto e = level.find(';');
            auto o = level.substr(0, e);
            level = e == std::string_view::npos ? std::string_view() : level.substr(e + 1);
            if (header) { header = false; continue; }
            if (o.substr(0, 5) != "1,31,") continue;
            std::string s(o);
            for (size_t p; (p = s.find(",kA21,1")) != std::string::npos && (p + 7 == s.size() || s[p + 7] == ',');) s.erase(p, 7);
            if (!seen.insert(s).second) continue;
            out += s + ";"; n++;
        }
        if (count) *count = n;
        return out;
    }
    inline std::string withStartPos(std::string level, std::string const& sp) {
        if (!level.empty() && level.back() != ';') level += ';';
        return level + sp;
    }
}
