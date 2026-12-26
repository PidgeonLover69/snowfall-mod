#include "settings.h"

#include "buttons.h"
#include "log.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern HMODULE g_module;

namespace settings {
Values now;
bool firstStart = false;
namespace {
std::string g_trouble;
double g_saveAt = 0;
bool g_dirty = false;
FILETIME g_seen{};
struct Button { const char* name; int Values::*code; bool pad; const char* about; };
const Button kButtons[] = {
    {"menu_key", &Values::menuKey, false, "Key that opens the menu. Example: menu_key = Page Up"},
    {"menu_pad", &Values::menuPad, true, "Controller buttons that open the menu, held together. Example: menu_pad = LS + RS"},
};
struct Row { const char* name; float Values::*number; bool Values::*flag; int Values::*choice; float lo, hi; const char* about; };
const Row kRows[] = {
    {nullptr, nullptr, nullptr, nullptr, 0, 0, "The snow"},
    {"snow", nullptr, &Values::snow, nullptr, 0, 1, "1: it snows. 0: no snow, everything is as it was."},
    {"amount", &Values::amount, nullptr, nullptr, 5, 100, "How much lies, percent, 5 to 100. Little lies in soft patches, 100 covers the ground."},
    {"change_seconds", &Values::seconds, nullptr, nullptr, 0, 600, "Seconds from bare ground to full snow, and for melting, 0 to 600. 0: at once."},
    {"grey_sky", nullptr, &Values::sky, nullptr, 0, 1, "The sky turns grey while snow lies."},
    {nullptr, nullptr, nullptr, nullptr, 0, 0, "Falling flakes"},
    {"flakes", nullptr, nullptr, &Values::flakes, 0, 4, "0 none, 1 by the amount of snow, 2 light, 3 heavy, 4 blizzard."},
    {"flake_rate", &Values::rate, nullptr, nullptr, 10, 400, "How many, percent, 10 to 400."},
    {"flake_size", &Values::size, nullptr, nullptr, 25, 400, "How big, percent, 25 to 400."},
    {nullptr, nullptr, nullptr, nullptr, 0, 0, "For fault reports"},
    {"measure", nullptr, &Values::measure, nullptr, 0, 1, "1: the log says how long the graphics card draws the snow."},
};
std::wstring path() { return folder() + L"Snowfall.ini"; }
std::string number(float v) { char b[32]; snprintf(b, sizeof b, "%g", double(v)); return b; }
std::string valueOf(const Values& v, const Row& r) { return r.number ? number(v.*r.number) : r.flag ? (v.*r.flag ? "1" : "0") : std::to_string(v.*r.choice); }
std::string valueOf(const Values& v, const Button& b) {
    const int c = v.*b.code;
    return !c ? "none" : b.pad ? buttons::padName(c) : buttons::keyName(c);
}
std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
bool lines(std::vector<std::string>* out) {
    FILE* f = _wfopen(path().c_str(), L"rb");
    if (!f) return false;
    std::string all;
    char b[4096];
    for (size_t n; all.size() < 262144 && (n = fread(b, 1, sizeof b, f)) > 0;) all.append(b, n);
    fclose(f);
    if (all.compare(0, 3, "\xEF\xBB\xBF") == 0) all.erase(0, 3);
    for (size_t from = 0; from < all.size();) {
        const size_t to = std::min(all.find('\n', from), all.size());
        std::string s = all.substr(from, to - from);
        while (!s.empty() && s.back() == '\r') s.pop_back();
        out->push_back(s), from = to + 1;
    }
    return true;
}
std::string nameIn(const std::string& line) {
    const std::string s = trimmed(line);
    const size_t eq = s.find('=');
    return s.empty() || s[0] == ';' || s[0] == '#' || eq == std::string::npos ? "" : trimmed(s.substr(0, eq));
}
void remember() {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (GetFileAttributesExW(path().c_str(), GetFileExInfoStandard, &a)) g_seen = a.ftLastWriteTime;
}
void store(const std::vector<std::string>& all) {   // beside it first: a power cut never leaves half a file
    CreateDirectoryW(folder().c_str(), nullptr);
    const std::wstring part = path() + L".new";
    FILE* f = _wfopen(part.c_str(), L"wb");
    if (!f) return logf("settings: Snowfall.ini cannot be written");
    bool ok = true;
    for (const std::string& s : all) ok = fprintf(f, "%s\r\n", s.c_str()) >= 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok || !MoveFileExW(part.c_str(), path().c_str(), MOVEFILE_REPLACE_EXISTING)) logf("settings: Snowfall.ini cannot be written (error %lu)", GetLastError());
    remember();
}
std::vector<std::string> fresh(const Values& v) {
    std::vector<std::string> out = {"; Snowfall. Save this file and the change counts at once, also while you play. 1 is yes, 0 is no.", "; If something here is unreadable the normal value is used. Delete the file to start over.", "",
                                    "; ---- The buttons (easier: in the menu under Buttons) ----",
                                    "; Keys: F1 to F24, A to Z, 0 to 9, Insert, Delete, Home, End, Page Up, Page Down, Pause, Num 0 to Num 9, none.",
                                    "; Controller: two or more of View, Menu, LB, RB, LS, RS, D-pad up, D-pad down, D-pad left, D-pad right, A, B, X, Y with + between them, or none."};
    for (const Button& b : kButtons) out.push_back(std::string("; ") + b.about), out.push_back(std::string(b.name) + " = " + valueOf(v, b));
    for (const Row& r : kRows) {
        if (!r.name) { out.push_back(""), out.push_back(std::string("; ---- ") + r.about + " ----"); continue; }
        out.push_back(std::string("; ") + r.about), out.push_back(std::string(r.name) + " = " + valueOf(v, r));
    }
    return out;
}
void bad(const std::string& line, const std::string& instead) {
    logf("settings: not usable: %s; %s", line.substr(0, 200).c_str(), instead.c_str());
    if (g_trouble.empty()) g_trouble = "Snowfall: Snowfall.ini has a line that cannot be used: " + line.substr(0, 60) + ". " + instead;
}
void read() {
    std::vector<std::string> all;
    if (!lines(&all)) return;
    Values v;
    const Values normal;
    for (const std::string& line : all) {
        const std::string name = nameIn(line), s = trimmed(line);
        if (name.empty()) {
            if (!s.empty() && s[0] != ';' && s[0] != '#' && s[0] != '[') bad(s, "It is left out.");
            continue;
        }
        const std::string text = trimmed(s.substr(s.find('=') + 1));
        const auto b = std::find_if(std::begin(kButtons), std::end(kButtons), [&](const Button& k) { return name == k.name; });
        if (b != std::end(kButtons)) {
            const int c = b->pad ? buttons::padFrom(text) : buttons::keyFrom(text);
            std::string why;
            if (c < 0 || (c > 0 && (b->pad ? buttons::padFits(c, &why) : buttons::keyFits(c, &why)) == buttons::Fit::No)) bad(s, "Using " + valueOf(normal, *b) + ".");
            else v.*b->code = c;
            continue;
        }
        const auto row = std::find_if(std::begin(kRows), std::end(kRows), [&](const Row& r) { return r.name && name == r.name; });
        char* end = nullptr;
        const float n = strtof(text.c_str(), &end);
        if (row == std::end(kRows)) { bad(s, "It is left out."); continue; }
        if (end == text.c_str() || !std::isfinite(n)) { bad(s, "Using " + valueOf(normal, *row) + "."); continue; }
        const float c = std::min(row->hi, std::max(row->lo, n));
        if (row->number) v.*row->number = c; else if (row->flag) v.*row->flag = c != 0; else v.*row->choice = int(c);
    }
    if (!v.menuKey && !v.menuPad) bad("menu_key and menu_pad are both none", "Using " + valueOf(normal, kButtons[0]) + "."), v.menuKey = normal.menuKey;
    now = v;
}
}  // namespace

std::wstring folder() {
    static const std::wstring at = [] {
        wchar_t p[1024] = {};
        GetModuleFileNameW(g_module, p, 1023);
        std::wstring s(p);
        return s.substr(0, s.find_last_of(L"\\/") + 1) + L"Snowfall\\";
    }();
    return at;
}
std::string trouble() {
    std::string s;
    s.swap(g_trouble);
    return s;
}
void touch() { g_dirty = true, g_saveAt = 0; }
void save() {   // only the values change: whatever else stands in the file stays
    g_dirty = false;
    std::vector<std::string> all;
    if (!lines(&all) || all.empty()) return store(fresh(now));
    const auto put = [&](const std::string& name, const std::string& value) {
        bool there = false;
        for (std::string& s : all) if (nameIn(s) == name) s = name + " = " + value, there = true;
        if (!there) all.push_back(name + " = " + value);
    };
    for (const Button& b : kButtons) put(b.name, valueOf(now, b));
    for (const Row& r : kRows) if (r.name) put(r.name, valueOf(now, r));
    store(all);
}
void look(double t) {
    static double next = 0;
    if (g_dirty) {
        if (!g_saveAt) g_saveAt = t + 1.0;
        else if (t >= g_saveAt) save();
        return;
    }
    if (t < next) return;
    next = t + 1.5;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path().c_str(), GetFileExInfoStandard, &a)) {
        firstStart = true;
        now = Values{};
        store(fresh(now));
        return;
    }
    if (!CompareFileTime(&a.ftLastWriteTime, &g_seen)) return;
    g_seen = a.ftLastWriteTime;
    read();
}
}  // namespace settings
