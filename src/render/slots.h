// Tables of functions (virtual methods) in which this mod puts its own entries, and an import slot.
//
// Other mods may do the same, in any order, and may do it again and again. So that nobody ever leads in a circle:
// - A table is taken once. While another mod's function stands before ours, nothing is taken again: it leads on to us.
// - What stood there is kept for each table, never for each object, and is never used for another kind of table.
// - When a mod that stood there before us has put itself before us as well, the driver's function comes after ours.
// - Whether the other one still leads on to us is asked with a call that changes nothing. If not, the table is taken again.
// - Mods with this same rule find each other by the exports TableBelow, TableOwn and TableLeave and serve each other in any order, also when
//   a mod without it that stood between them is passed over.
#pragma once
#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <string>

namespace slots {
constexpr int kMostSlots = 162;
struct Hook {
    int slot;
    void* to;
    void (*harmless)(void* code, void* object) = nullptr;   // a call that changes nothing on an object that has just begun
};
bool write(void** slot, void* value);
void** import(HMODULE module, const char* from, const char* name);   // where a module keeps the address of an imported function
// Tests put their imitation of a driver here: its function for an entry, and whether a function is one of its own.
extern void* (*g_onDisk)(void** at);
extern bool (*g_imitated)(void* code);
bool foreign(void* code);                                            // of another mod or tool: not the driver's, Windows' or the program's

class Tables {
public:
    explicit Tables(int count) : count_(count) {}
    bool take(void* object, const Hook* hooks, int n, bool fresh = false, bool closed = false);   // fresh: just made, and closed since. false: this object cannot be followed
    void* original(void* object, int slot) const;                            // what comes after this mod
    void* drivers(void* object, int slot) const;                             // past every mod
    void learn(void* object, const Hook* hooks, int n);                       // an object no mod has seen yet: takes nothing
    bool knows(void* object) const;
    int count() const { return tables_.load(std::memory_order_acquire); }
    void pass(void* object, HMODULE who = nullptr) const;                    // no longer lead to that mod, or to any without the rule
    std::string state() const;                                               // for the log
private:
    void remember(void** table, int slot, void* code);
    int count_;
    std::atomic<int> tables_{0};
    std::atomic<void*> learned_[2][kMostSlots] = {};   // the driver's functions, of tables in a module and of tables in memory
    std::atomic<void**> first_{nullptr};
};

// While one of this mod's functions calls on, it says so here: should another mod lead back to it all the same, the driver's
// function comes next and nothing is done twice.
extern thread_local void *t_under[kMostSlots], *t_asked;
extern thread_local int t_askedSlot;
extern std::atomic<unsigned> g_again;   // how often that was needed
template <class F> struct Next {
    F to;
    void* object;
    int slot;
    template <class... A> auto operator()(A... a) const {
        struct Under { void** at; void* was; ~Under() { *at = was; } } const back{&t_under[slot], t_under[slot]};
        *back.at = object;
        return to(a...);
    }
};
template <class F> Next<F> next(const Tables& t, void* object, int slot) { return {reinterpret_cast<F>(t.original(object, slot)), object, slot}; }
template <auto& T, auto To, class F = decltype(To)> struct Once;
template <auto& T, auto To, class R, class O, class... A> struct Once<T, To, R(STDMETHODCALLTYPE*)(O*, A...)> {
    template <int Slot> static R STDMETHODCALLTYPE call(O* o, A... a) {
        if (t_asked == static_cast<void*>(o) && t_askedSlot == Slot) return t_asked = nullptr, R();
        if (t_under[Slot] != static_cast<void*>(o)) return To(o, a...);
        g_again.fetch_add(1, std::memory_order_relaxed);
        return reinterpret_cast<R(STDMETHODCALLTYPE*)(O*, A...)>(T.drivers(o, Slot))(o, a...);
    }
};
}  // namespace slots
