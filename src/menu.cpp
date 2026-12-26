#include "menu.h"

#include "buttons.h"
#include "drawing.h"
#include "settings.h"
#include "snow.h"

#include <algorithm>
#include <functional>

namespace menu {
namespace {
using settings::now;
// ---- pages ---------------------------------------------------------------------------------------------------------
enum Page { Main, Hands, Pages };
struct Row {
    const char* label;
    std::string about;
    float* number = nullptr; float lo = 0, hi = 0, step = 0; const char* format = nullptr;
    bool* flag = nullptr;
    int* choice = nullptr; std::vector<const char*> words;
    int to = -1;
    std::function<void()> act;
    std::function<std::string()> shows;
};
struct Shown { const char* title; std::vector<Row> rows; };
bool g_open = false;
int g_page = Main, g_row[Pages] = {}, g_top[Pages] = {};
constexpr int kMost = 13;

struct Catch { int* to = nullptr; bool pad = false, clean = false; std::string name; double from = 0, still = 0; int held = 0; } g_catch;
std::string g_note;
double g_noteUntil = 0, g_boxUntil = 0;
std::string g_box;
void note(const std::string& s) { g_note = s, g_noteUntil = util::now() + 6.0, util::log("menu: %s", s.c_str()); }

void begin(int* to, bool pad, const char* name) {
    g_catch = Catch{};
    g_catch.to = to, g_catch.pad = pad, g_catch.name = name, g_catch.from = util::now();
    g_noteUntil = 0;
}
void stop() { g_catch = Catch{}; }
void take(int code) {
    std::string why;
    const buttons::Fit fit = g_catch.pad ? buttons::padFits(code, &why) : buttons::keyFits(code, &why);
    if (fit == buttons::Fit::No) { note(why), g_catch.clean = false, g_catch.held = 0, g_catch.from = util::now(); return; }
    const std::string name = g_catch.pad ? buttons::padName(code) : buttons::keyName(code);
    *g_catch.to = code;
    settings::touch();
    note(fit == buttons::Fit::Shared ? g_catch.name + ": " + why : g_catch.name + " is now " + name);
    stop();
}
void catchTick(double t, const keys::Pad& p) {
    const bool escape = keys::pressed(VK_ESCAPE);
    if (escape || t - g_catch.from > 15.0) { note("Nothing was changed"); return stop(); }
    // Until everything is let go nothing counts: Enter or A that started this is still down.
    if (!g_catch.clean) {
        g_catch.clean = !p.buttons && t - g_catch.from > 0.15;
        return;
    }
    if (!g_catch.pad) {
        if (p.buttons & 0x2000) { note("Nothing was changed"); return stop(); }
        if (const int k = keys::anyPressed()) take(k);
        return;
    }
    if (p.buttons != g_catch.held) {
        if (!p.buttons && g_catch.held == 0x2000) { note("Nothing was changed"); return stop(); }   // B alone
        g_catch.held = p.buttons, g_catch.still = t;
    } else if (g_catch.held && (g_catch.held & (g_catch.held - 1)) && t - g_catch.still > 0.6) {
        take(g_catch.held);
    }
}

Row link(const char* l, int to, const char* about) { Row r{l, about}; r.to = to; return r; }
Row real(const char* l, float* v, float lo, float hi, float step, const char* f, const char* about) { Row r{l, about}; r.number = v, r.lo = lo, r.hi = hi, r.step = step, r.format = f; return r; }
Row flag(const char* l, bool* v, const char* about) { Row r{l, about}; r.flag = v; return r; }
Row list(const char* l, int* v, std::vector<const char*> w, const char* about) { Row r{l, about}; r.choice = v, r.words = std::move(w); return r; }
Row info(const char* l, const char* about, std::function<std::string()> v) { Row r{l, about}; r.shows = std::move(v); return r; }
Row bind(const char* l, int* v, bool pad, const char* about) {
    Row r{l, about};
    r.act = [=] { begin(v, pad, l); };
    r.shows = [=] {
        if (g_catch.to == v) return std::string(pad ? "hold the buttons" : "press a key");
        const std::string s = pad ? buttons::padName(*v) : buttons::keyName(*v);
        return s.empty() ? std::string("none") : s;
    };
    return r;
}
std::string state() {
    if (drawing::why()) return "not on this setup";
    if (drawing::loading()) return "being prepared";
    const float c = snow::cover();
    if (c <= 0) return now.snow ? "it begins" : "no snow";
    const float goal = now.snow ? now.amount * 0.01f : 0.f;
    return util::fmt("%.0f%% %s", double(c * 100), c < goal - 0.004f ? "and growing" : c > goal + 0.004f ? "and melting" : "lies");
}
std::vector<Shown>& pages() {
    static std::vector<Shown> all = [] {
        std::vector<Shown> v(Pages);
        v[Main] = {"Snowfall", {
            flag("Snow", &now.snow, "White streets, roofs and plants. Off: it melts and everything is as it was."),
            real("Amount", &now.amount, 5, 100, 5, "%.0f%%", "Little lies in soft patches, 100% covers the ground. Under roofs it stays bare."),
            real("Builds Up and Melts in", &now.seconds, 0, 600, 5, "%.0f s", "From bare ground to full snow and back. 0: at once."),
            list("Falling Flakes", &now.flakes, {"None", "By Amount", "Light", "Heavy", "Blizzard"}, "By amount: light below 50%, heavy above. They fall only while snow lies."),
            real("How Many Flakes", &now.rate, 10, 400, 10, "%.0f%%", "100% is how it was made. More costs a little more."),
            real("How Big", &now.size, 25, 400, 25, "%.0f%%", "100% is one to three centimetres."),
            flag("Grey Sky", &now.sky, "Clouds close while snow lies. Off: the weather stays as it is."),
            link("Buttons", Hands, "Change the button that opens this menu."),
            info("Now", "How much snow lies at the moment.", state)}};
        Row normal{"Reset to Default", "Menu key and menu controller buttons as they came."};
        normal.act = [] {
            const settings::Values d;
            now.menuKey = d.menuKey, now.menuPad = d.menuPad;
            settings::touch();
            note("The buttons are as they came: " + buttons::keyName(now.menuKey) + ", " + buttons::padName(now.menuPad));
        };
        v[Hands] = {"Buttons", {
            bind("Menu Key", &now.menuKey, false, "Opens this menu. Select it, then press the new key. Escape: leave it as it is."),
            bind("Menu Controller Buttons", &now.menuPad, true, "Opens this menu. Select it, then hold two or more buttons together for a moment. B alone: leave it as it is."),
            normal}};
        return v;
    }();
    return all;
}

// ---- keys -----------------------------------------------------------------------------------------------------------
struct Key { bool down = false, fired = false, first = false; double since = 0, next = 0; };
Key g_keys[6];   // up, down, left, right, pick, back
void keysTick(double t, const keys::Pad& p) {
    const bool is[6] = {keys::down(VK_UP) || (p.buttons & 0x0001) || p.ly > 16384, keys::down(VK_DOWN) || (p.buttons & 0x0002) || p.ly < -16384,
                        keys::down(VK_LEFT) || (p.buttons & 0x0004) || p.lx < -16384, keys::down(VK_RIGHT) || (p.buttons & 0x0008) || p.lx > 16384,
                        keys::down(VK_RETURN) || (p.buttons & 0x1000), keys::down(VK_BACK) || (p.buttons & 0x2000)};
    const bool combined = (p.buttons & now.menuPad & 0x0370) != 0;   // View or the like is held: not for the menu
    for (int i = 0; i < 6; ++i) {
        Key& k = g_keys[i];
        const bool on = is[i] && !combined;
        k.first = on && !k.down, k.fired = false;
        if (k.first) k.fired = true, k.since = t, k.next = t + 0.32;
        else if (on && t >= k.next) k.fired = true, k.next = t + (t - k.since > 1.2 ? 0.030 : 0.075);
        k.down = on;
    }
}
void adjust(Row& r, int by) {
    if (r.number) *r.number = std::min(r.hi, std::max(r.lo, std::round((*r.number + float(by) * r.step) / r.step) * r.step));
    else if (r.flag) *r.flag = !*r.flag;
    else if (r.choice) *r.choice = (*r.choice + by + int(r.words.size())) % int(r.words.size());
    else return;
    settings::touch();
}
void navigate() {
    std::vector<Row>& rows = pages()[size_t(g_page)].rows;
    const int n = int(rows.size());
    int& at = g_row[g_page];
    if (g_keys[0].fired) at = at > 0 ? at - 1 : g_keys[0].first ? n - 1 : 0;
    if (g_keys[1].fired) at = at < n - 1 ? at + 1 : g_keys[1].first ? 0 : n - 1;
    int& top = g_top[g_page];
    top = std::max(std::min(top, at), at - kMost + 1);
    Row& r = rows[size_t(at)];
    if (g_keys[2].fired) adjust(r, -1);
    else if (g_keys[3].fired) adjust(r, 1);
    if (g_keys[4].first) {
        if (r.to >= 0) g_page = r.to;
        else if (r.act) r.act();
        else if (r.flag || r.choice) adjust(r, 1);
        return;
    }
    if (g_keys[5].first) { if (g_page != Main) g_page = Main; else shut(); }
}

// ---- the picture ---------------------------------------------------------------------------------------------------
constexpr uint32_t kFace = 0x0A1018EB, kHead = 0x2F6E9EFF, kPicked = 0x2F6E9ED8, kText = 0xE2E8EDFF, kSoft = 0xA4B0B9FF, kWhite = 0xFFFFFFFF;
float wide(const std::string& s, float size) { return float(s.size()) * size * 0.50f / screen::aspect(); }
std::vector<std::string> wrapped(const std::string& s, float most, float size) {
    std::vector<std::string> out(1);
    for (const std::string& w : util::split(s, ' ')) {
        if (!out.back().empty() && wide(out.back() + " " + w, size) > most) out.emplace_back();
        out.back() += (out.back().empty() ? "" : " ") + w;
    }
    return out;
}
std::string valueOf(const Row& r) {
    if (r.shows) return r.shows();
    if (r.number) return util::fmt(r.format, double(*r.number));
    if (r.flag) return *r.flag ? "On" : "Off";
    if (r.choice) return r.words[size_t(std::max(0, std::min(int(r.words.size()) - 1, *r.choice)))];
    return r.to >= 0 ? ">" : "";
}
}  // namespace

bool open() { return g_open; }
bool catching() { return g_catch.to != nullptr; }
void toggle() {
    if (catching()) return;
    g_open = !g_open;
    if (g_open) g_page = Main, g_noteUntil = 0, g_boxUntil = 0;
    for (Key& k : g_keys) k.down = true, k.next = 1e18;   // what is held while it opens moves nothing
}
void shut() { g_open = false, stop(); }
void hint(const std::string& line, double seconds) { g_box = line, g_boxUntil = util::now() + seconds; }

void tick(double t, const keys::Pad& p) {
    if (!g_open) return;
    if (catching()) { catchTick(t, p); for (Key& k : g_keys) k.down = true, k.next = 1e18; return; }
    keysTick(t, p);
    navigate();
}

void draw(double t) {
    const float a = screen::aspect();
    if (t < g_boxUntil) {
        const float size = 0.0215f, w = wide(g_box, size) + 0.03f;
        screen::rect(0.5f - 0.5f * w, 0.060f, w, 0.046f, kFace);
        screen::rect(0.5f - 0.5f * w, 0.060f, w, 0.004f, kHead);
        screen::text(g_box, 0.5f, 0.085f, size, kWhite, 1);
    }
    if (!g_open) return;
    const Shown& page = pages()[size_t(g_page)];
    const float x = 0.026f, w = 0.52f / a, pad = 0.014f / a, line = 0.0345f, size = 0.0195f;
    float y = 0.10f;
    screen::rect(x, y, w, 0.058f, kHead);
    screen::text(page.title, x + pad, y + 0.029f, 0.030f, kWhite, 0);
    y += 0.058f;
    const int n = int(page.rows.size()), top = g_top[g_page], shown = std::min(kMost, n);
    screen::rect(x, y, w, line * float(shown) + 0.008f, kFace);
    y += 0.004f;
    for (int i = top; i < top + shown; ++i, y += line) {
        const Row& r = page.rows[size_t(i)];
        const bool on = i == g_row[g_page];
        if (on) screen::rect(x, y, w, line, kPicked);
        const std::string value = valueOf(r);
        screen::text(r.label, x + pad, y + 0.5f * line, size, on ? kWhite : kText, 0);
        const bool turns = on && (r.number || r.choice || r.flag);
        screen::text(turns ? "<  " + value + "  >" : value, x + w - pad, y + 0.5f * line, size, on ? kWhite : kSoft, 2);
    }
    y += 0.004f;
    if (n > shown) {
        const float h = line * float(shown);
        screen::rect(x + w - 0.0035f / a, y - 0.004f - h + h * float(top) / float(n), 0.0035f / a, h * float(shown) / float(n), kHead);
    }
    const Row& r = page.rows[size_t(g_row[g_page])];
    std::string about = r.about;
    if (catching()) about = g_catch.pad ? "Hold the new buttons together for a moment. B alone or Escape: leave it as it is." : "Press the new key. Escape or B: leave it as it is.";
    if (g_page == Main && g_row[Main] == 0 && drawing::why()) about = drawing::why();
    if (g_page == Main && g_row[Main] == 3 && drawing::whyNoFlakes()) about = std::string("No flakes here: ") + drawing::whyNoFlakes() + ".";
    std::vector<std::string> text = wrapped(about, w - 2 * pad, 0.0170f);
    const size_t first = text.size();
    if (t < g_noteUntil) for (const std::string& s : wrapped(g_note, w - 2 * pad, 0.0170f)) text.push_back(s);
    y += 0.006f;
    screen::rect(x, y, w, 0.0235f * float(text.size()) + 0.016f, kFace);
    y += 0.008f;
    for (size_t i = 0; i < text.size(); ++i, y += 0.0235f) screen::text(text[i], x + pad, y + 0.01175f, 0.0170f, i < first ? kText : 0x9FD6FFFF, 0);
    y += 0.014f;
    screen::rect(x, y, w, 0.028f, kFace);
    screen::text("Arrows or D-pad: move, change     Enter or A: pick     Backspace or B: back", x + pad, y + 0.014f, 0.0145f, kSoft, 0);
}
}  // namespace menu
