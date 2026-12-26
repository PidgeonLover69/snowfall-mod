#include "slots.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

namespace slots {
bool write(void** slot, void* value) {
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

namespace {
const IMAGE_THUNK_DATA64* names(BYTE* base, DWORD at) { return reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + at); }
void** named(BYTE* base, DWORD table, DWORD slots, const char* name) {
    const IMAGE_THUNK_DATA64* n = names(base, table);
    for (int i = 0; n[i].u1.AddressOfData; ++i)
        if (!(n[i].u1.Ordinal & IMAGE_ORDINAL_FLAG64) && !strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + n[i].u1.AddressOfData)->Name, name)) return reinterpret_cast<void**>(base + slots) + i;
    return nullptr;
}
}  // namespace

void** import(HMODULE module, const char* from, const char* name) {
    if (!module) return nullptr;
    BYTE* const base = reinterpret_cast<BYTE*>(module);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY* dir = nt->OptionalHeader.DataDirectory;
    if (const DWORD at = dir[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress)   // libraries that are loaded at the first call
        for (auto d = reinterpret_cast<const IMAGE_DELAYLOAD_DESCRIPTOR*>(base + at); d->DllNameRVA; ++d)
            if (d->Attributes.RvaBased && !_stricmp(reinterpret_cast<const char*>(base + d->DllNameRVA), from))
                if (void** const slot = named(base, d->ImportNameTableRVA, d->ImportAddressTableRVA, name)) return slot;
    const DWORD at = dir[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!at) return nullptr;
    const HMODULE dll = GetModuleHandleA(from);
    void* const wanted = dll ? reinterpret_cast<void*>(GetProcAddress(dll, name)) : nullptr;
    for (auto d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + at); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), from)) continue;
        if (d->OriginalFirstThunk)
            if (void** const slot = named(base, d->OriginalFirstThunk, d->FirstThunk, name)) return slot;
        for (auto slot = reinterpret_cast<void**>(base + d->FirstThunk); wanted && *slot; ++slot) if (*slot == wanted) return slot;   // imported by its number
    }
    return nullptr;
}

bool (*g_imitated)(void* code) = nullptr;

// ---- whose function is it -----------------------------------------------------------------------------------------------
namespace {
using Below = void* (*)(void** table, int slot);
struct Origin { bool foreign = false; Below below = nullptr; };   // below: of a mod with the same rule
SRWLOCK g_originLock = SRWLOCK_INIT;
std::unordered_map<void*, Origin> g_origins;
bool startsWith(const wchar_t* s, const wchar_t* with) { return !_wcsnicmp(s, with, wcslen(with)); }
Origin originOf(void* code) {
    AcquireSRWLockShared(&g_originLock);
    const auto it = g_origins.find(code);
    const bool known = it != g_origins.end();
    Origin o = known ? it->second : Origin{};
    ReleaseSRWLockShared(&g_originLock);
    if (known) return o;
    HMODULE in = nullptr;
    wchar_t path[1024] = {}, windows[MAX_PATH] = {};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(code), &in);
    if (g_imitated && g_imitated(code)) {
        o.foreign = false;
    } else if (!in) {
        o.foreign = true;   // written at run time
    } else if (in == GetModuleHandleW(nullptr)) {
        o.below = reinterpret_cast<Below>(GetProcAddress(in, "TableBelow")), o.foreign = o.below || g_imitated;   // the program itself is no mod, but a test may be
    } else {
        GetModuleFileNameW(in, path, 1023), GetSystemDirectoryW(windows, MAX_PATH - 1);   // the drivers' folder is in it
        const wchar_t* const cut = wcsrchr(path, L'\\');
        const wchar_t* const name = cut ? cut + 1 : path;
        o.foreign = !startsWith(path, windows) && _wcsicmp(name, L"D3D12Core.dll") && _wcsicmp(name, L"d3d12SDKLayers.dll") && _wcsicmp(name, L"d3d10warp.dll");
        if (o.foreign) o.below = reinterpret_cast<Below>(GetProcAddress(in, "TableBelow"));
    }
    AcquireSRWLockExclusive(&g_originLock);
    g_origins[code] = o;
    ReleaseSRWLockExclusive(&g_originLock);
    return o;
}
// What a table in a module holds in the file it was loaded from: the driver's function, whoever stands there now.
void* onDisk(void** at) {
    HMODULE in = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(at), &in) || !in) return nullptr;
    const BYTE* const base = reinterpret_cast<const BYTE*>(in);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD rva = DWORD(reinterpret_cast<const BYTE*>(at) - base);
    const IMAGE_SECTION_HEADER* const s = IMAGE_FIRST_SECTION(nt);
    DWORD place = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        if (rva >= s[i].VirtualAddress && rva + 8 <= s[i].VirtualAddress + s[i].SizeOfRawData) place = rva - s[i].VirtualAddress + s[i].PointerToRawData;
    wchar_t path[1024] = {};
    if (!place || !GetModuleFileNameW(in, path, 1023)) return nullptr;
    FILE* const f = _wfsopen(path, L"rb", _SH_DENYNO);
    if (!f) return nullptr;
    LONG headers = 0;
    ULONGLONG preferred = 0, value = 0;
    const bool read = !fseek(f, long(offsetof(IMAGE_DOS_HEADER, e_lfanew)), SEEK_SET) && fread(&headers, 4, 1, f) == 1 && !fseek(f, headers + long(offsetof(IMAGE_NT_HEADERS64, OptionalHeader.ImageBase)), SEEK_SET) && fread(&preferred, 8, 1, f) == 1 &&
                      !fseek(f, long(place), SEEK_SET) && fread(&value, 8, 1, f) == 1;
    fclose(f);
    const ULONGLONG to = value - preferred;
    if (!read || value < preferred || to >= nt->OptionalHeader.SizeOfImage) return nullptr;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        if ((s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) && to >= s[i].VirtualAddress && to < s[i].VirtualAddress + s[i].Misc.VirtualSize) return const_cast<BYTE*>(base) + to;
    return nullptr;
}

// ---- tables ----------------------------------------------------------------------------------------------------------------
struct Record {
    void** table = nullptr;
    bool inModule = false;
    const Tables* of = nullptr;
    void* was[kMostSlots] = {};
    void* mine[kMostSlots] = {};      // not null: taken
    void* drivers[kMostSlots] = {};
    bool other[kMostSlots] = {};      // what stood there is of a mod without the rule
};
SRWLOCK g_recordLock = SRWLOCK_INIT;
std::unordered_map<void**, Record*> g_records;   // never given back: a hook may be on its way through one
struct Near { void** table = nullptr; Record* record = nullptr; };
thread_local Near t_near[4];
thread_local unsigned t_nearNext = 0;
Record* recordOf(void** table) {
    for (const Near& n : t_near) if (n.table == table) return n.record;
    AcquireSRWLockShared(&g_recordLock);
    const auto it = g_records.find(table);
    Record* const r = it == g_records.end() ? nullptr : it->second;
    ReleaseSRWLockShared(&g_recordLock);
    if (r) t_near[t_nearNext++ & 3] = {table, r};
    return r;
}
// Another mod with the rule that has this table and does not lead to us. When a mod without the rule is passed over, what it led to
// must not fall out with it: a mod that gets only some of a list's calls no longer knows what is set there.
using Own = void* (*)(void** table, int slot);
// before: of these, one that stands before us in the table now. It is the one that has to lead to us.
void* besideUs(void** table, int slot, void* mine, void** before) {
    HMODULE in[512];
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), in, sizeof in, &bytes)) return nullptr;
    const auto leadsTo = [&](void* from, void* to) {
        for (int i = 0; from && i < 8; ++i) {
            if (from == to) return true;
            const Origin o = originOf(from);
            from = o.below ? o.below(table, slot) : nullptr;
        }
        return false;
    };
    void* best = nullptr;
    *before = nullptr;
    for (DWORD i = 0; i < bytes / sizeof(HMODULE) && i < 512; ++i) {
        const auto own = reinterpret_cast<Own>(GetProcAddress(in[i], "TableOwn"));
        void* const theirs = own && GetProcAddress(in[i], "TableBelow") ? own(table, slot) : nullptr;
        if (!theirs || theirs == mine || leadsTo(theirs, mine)) continue;
        if (leadsTo(table[slot], theirs)) *before = leadsTo(*before, theirs) || !*before ? theirs : *before;   // the last of them
        else if (!best || leadsTo(theirs, best)) best = theirs;
    }
    return best;
}
struct OneAtATime {   // over all mods with the rule in this program, or two could lead to each other
    HANDLE mutex;
    OneAtATime() {
        static const HANDLE h = CreateMutexA(nullptr, FALSE, ("TableRule-" + std::to_string(GetCurrentProcessId())).c_str());
        if ((mutex = h) != nullptr) WaitForSingleObject(mutex, INFINITE);
    }
    ~OneAtATime() { if (mutex) ReleaseMutex(mutex); }
};
HMODULE moduleOf(void* code) {
    HMODULE in = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(code), &in);
    return in;
}
enum class Where { Ours, Below, Hidden };   // ours stands first; mods with the rule stand before it; someone without it does
Where whereIs(void** table, int slot, void* mine) {
    void* p = table[slot];
    if (p == mine) return Where::Ours;
    for (int i = 0; p && i < 8; ++i) {
        const Origin o = originOf(p);
        if (!o.below) return Where::Hidden;
        p = o.below(table, slot);
        if (p == mine) return Where::Below;
    }
    return Where::Hidden;
}
}  // namespace

thread_local void *t_under[kMostSlots] = {}, *t_asked = nullptr;
thread_local int t_askedSlot = 0;
std::atomic<unsigned> g_again{0};
void* (*g_onDisk)(void**) = &onDisk;
bool foreign(void* code) { return originOf(code).foreign; }

bool Tables::knows(void* object) const { return recordOf(*static_cast<void***>(object)) != nullptr; }
void Tables::remember(void** table, int slot, void* code) {
    if (Record* const r = recordOf(table)) r->drivers[slot] = code, learned_[r->inModule ? 0 : 1][slot].store(code, std::memory_order_relaxed);
}
void Tables::learn(void* object, const Hook* hooks, int n) {
    void** const table = *static_cast<void***>(object);
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(table, &m, sizeof m) || m.State != MEM_COMMIT) return;
    for (int i = 0; i < n; ++i) if (void* const now = table[hooks[i].slot]; now != hooks[i].to && !foreign(now)) learned_[m.Type == MEM_IMAGE ? 0 : 1][hooks[i].slot].store(now, std::memory_order_relaxed);
}
void* Tables::drivers(void* object, int slot) const {
    void** const table = *static_cast<void***>(object);
    const Record* const r = recordOf(table);
    if (r && r->drivers[slot]) return r->drivers[slot];
    if (void* const same = learned_[r && r->inModule ? 0 : 1][slot].load(std::memory_order_relaxed)) return same;
    if (r) return r->was[slot];
    void** const first = first_.load(std::memory_order_acquire);
    const Record* const f = first ? recordOf(first) : nullptr;
    return f ? f->was[slot] : nullptr;
}
void* Tables::original(void* object, int slot) const {
    void** const table = *static_cast<void***>(object);
    Record* const r = recordOf(table);
    if (!r || !r->was[slot]) return drivers(object, slot);
    if (r->other[slot] && whereIs(table, slot, r->mine[slot]) == Where::Hidden) pass(object);   // the one before us is most likely the one that was there already
    return r->was[slot];
}
void Tables::pass(void* object, HMODULE who) const {   // for good: it may go out of the table again and still lead to us
    void** const table = *static_cast<void***>(object);
    Record* const r = recordOf(table);
    const OneAtATime turn;
    struct Tell { HMODULE who, passed; } tell[8];
    int tellCount = 0;
    for (int i = 0; i < count_; ++i) {
        void* const theirs = r->other[i] ? drivers(object, i) : nullptr;
        const HMODULE passed = moduleOf(r->was[i]);
        if (!theirs || theirs == r->was[i] || (who && passed != who)) continue;
        void* before = nullptr;
        void* const beside = besideUs(table, i, r->mine[i], &before);
        r->was[i] = beside ? beside : theirs, r->other[i] = false;
        for (void* const one : {before, beside}) {
            bool told = !one;
            for (int k = 0; k < tellCount && !told; ++k) told = tell[k].who == moduleOf(one) && tell[k].passed == passed;
            if (!told && tellCount < 8) tell[tellCount++] = {moduleOf(one), passed};
        }
    }
    // They must not lead to the one passed over either, who may lead back to us. Only now: the order must be the same in every entry.
    for (int k = 0; k < tellCount; ++k)
        if (const auto leave = reinterpret_cast<void (*)(void**, HMODULE)>(GetProcAddress(tell[k].who, "TableLeave"))) leave(table, tell[k].passed);
}
bool Tables::take(void* object, const Hook* hooks, int n, bool fresh, bool closed) {
    void** const table = *static_cast<void***>(object);
    Record* r = recordOf(table);
    bool all = r != nullptr;
    for (int i = 0; i < n && all; ++i) all = table[hooks[i].slot] == hooks[i].to;
    if (all) return true;
    if (!r) {
        MEMORY_BASIC_INFORMATION m{};
        const uint8_t* const end = reinterpret_cast<const uint8_t*>(table + count_);
        if (!VirtualQuery(table, &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || static_cast<const uint8_t*>(m.BaseAddress) + m.RegionSize < end) return false;
        const bool inModule = m.Type == MEM_IMAGE;
        if (!inModule && (m.Type != MEM_PRIVATE || !(m.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)))) return false;
        AcquireSRWLockExclusive(&g_recordLock);
        Record*& made = g_records[table];
        if (!made) made = new Record, made->table = table, made->inModule = inModule, made->of = this, memcpy(made->was, table, size_t(count_) * sizeof(void*)), tables_.fetch_add(1, std::memory_order_release);
        r = made;
        ReleaseSRWLockExclusive(&g_recordLock);
        void** none = nullptr;
        first_.compare_exchange_strong(none, table);
        fresh = true;
    }
    static SRWLOCK takeLock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&takeLock);
    bool good = true, hidden = false;
    for (int i = 0; i < n && good && !r->inModule; ++i) {   // without the driver's function there would be no way past the other mod
        const int slot = hooks[i].slot;
        const Origin o = originOf(table[slot]);
        good = table[slot] == hooks[i].to || !o.foreign || o.below || r->drivers[slot] || learned_[1][slot].load(std::memory_order_relaxed);
    }
    // 1 the mod with this module leads on to us, -1 it does not, 0 it cannot be asked
    struct Asked { HMODULE who; int says; } asked[8];
    int askedCount = 0;
    const auto leadsOn = [&](void* code) {
        HMODULE who = nullptr, other = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(code), &who);
        for (int i = 0; i < askedCount; ++i) if (asked[i].who == who) return asked[i].says;
        int says = 0;
        for (int i = 0; i < n && !says && !r->inModule; ++i) {
            void* const at = table[hooks[i].slot];
            if (!hooks[i].harmless || !r->mine[hooks[i].slot] || at == hooks[i].to) continue;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(at), &other);
            if (other != who) continue;
            t_asked = object, t_askedSlot = hooks[i].slot;
            hooks[i].harmless(at, object);
            says = t_asked ? -1 : 1, t_asked = nullptr;
        }
        if (askedCount < 8) asked[askedCount++] = {who, says};
        return says;
    };
    for (int i = 0; i < n && good; ++i) {
        const Hook& h = hooks[i];
        void* const now = table[h.slot];
        if (now == h.to) continue;
        const Origin o = originOf(now);
        if (!o.foreign) remember(table, h.slot, now);
        else if (const int says = r->mine[h.slot] && whereIs(table, h.slot, h.to) == Where::Hidden && !(fresh && closed) ? leadsOn(now) : 0; r->mine[h.slot] && (says > 0 || (!says && (r->inModule || !fresh)) || whereIs(table, h.slot, h.to) == Where::Below)) { hidden = hidden || (r->other[h.slot] && whereIs(table, h.slot, h.to) == Where::Hidden); continue; }   // it leads on to us
        else if (r->inModule && !r->drivers[h.slot]) if (void* const theirs = g_onDisk(table + h.slot)) remember(table, h.slot, theirs);
        r->was[h.slot] = now, r->other[h.slot] = o.foreign && !o.below, r->mine[h.slot] = h.to;
        if (r->inModule) good = write(table + h.slot, h.to) && good;
        else InterlockedExchangePointer(table + h.slot, h.to);
    }
    if (hidden) pass(object);
    ReleaseSRWLockExclusive(&takeLock);
    return good;
}
std::string Tables::state() const { return std::to_string(count()) + " tables, led back " + std::to_string(g_again.load()) + " times"; }
}  // namespace slots

extern "C" __declspec(dllexport) void* TableBelow(void** table, int slot) {
    const slots::Record* const r = slot >= 0 && slot < slots::kMostSlots ? slots::recordOf(table) : nullptr;
    return r && r->mine[slot] ? r->was[slot] : nullptr;
}
extern "C" __declspec(dllexport) void* TableOwn(void** table, int slot) {
    const slots::Record* const r = slot >= 0 && slot < slots::kMostSlots ? slots::recordOf(table) : nullptr;
    return r ? r->mine[slot] : nullptr;
}
extern "C" __declspec(dllexport) void TableLeave(void** table, HMODULE who) {
    if (const slots::Record* const r = slots::recordOf(table)) r->of->pass(&table, who);
}
