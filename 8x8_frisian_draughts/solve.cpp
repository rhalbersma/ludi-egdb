//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Does ATTACKER win these positions? Depth-first proof-number search (Nagai 2002) with a hash table shared by threads, above
// databases of few pieces, and after it a check of the answer that does not rest on the search:
//   a win      the whole proof is checked: every move of the defender, one of the attacker, never round in a circle
//   no win     a set of positions that the attacker cannot leave: with the attacker to move every move stays in it, with the
//              defender to move one does, and no win of the attacker in the databases is in it. Whoever stays in it never
//              loses, going round in circles too, so nothing rests on how a position was reached (no graph-history interaction)
// In the search a position already on the path is no win for the attacker. So a proof (pn = 0) never rests on a repetition and
// holds whatever the path; a refutation may, and then carries a mark (taint) up to its ancestors.
// The rules, the goal (a giveaway game too) and the board are those of the builder: compile it as tbgen/tbgen.cpp.
// STORE wl: breakthrough, with the databases in one bit a position, made in memory first; plies are then to a database.
// usage: solve STORE PIECES ATTACKER(0 white, 1 black) MIB THREADS SECONDS[,SECONDS...] [FEN...]
//   Several positions share the table: each is searched for so many seconds, and with more than one number the positions that
//   are then still open are searched again for the next number of seconds.
#define main tbgen_main
#include "tbgen.cpp"
#undef main
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <functional>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
using u32 = std::uint32_t; using u64 = std::uint64_t;
constexpr u32 OO = 1u << 28;
u32 cap(u64 x) { return x >= OO ? OO - 1 : u32(x); }
struct Val { u32 pn, dn; bool taint = false; int plies = 0; };      // plies: of a win, at most so many to the end
Val const WON{ 0, OO }, LOST{ OO, 0 }, LOST_PATH{ OO, 0, true };
struct Hk { u64 a, b; };
u64 mixer(u64 h) { h ^= h >> 32; h *= 0xd6e8feb86659fd93ull; h ^= h >> 32; h *= 0xd6e8feb86659fd93ull; return h ^ (h >> 32); }
Hk key(Pos const& p)
{
        u64 m[2], k[2];
        for (int s : { 0, 1 }) { m[s] = u64(block_bits(p.m[s], 0)); k[s] = u64(block_bits(p.k[s], 0)); }
        u64 x = m[0] | m[1] << 32, y = k[0] | k[1] << 32, z = u64(p.stm);
        for (int s : { 0, 1 }) z = z << 9 | u64(p.streak.king(s) * 4 + p.streak.moves(s));
        return { mixer(mixer(mixer(x + 0x9E3779B97F4A7C15ull) ^ y) + z), mixer(mixer(mixer(y ^ 0xC2B2AE3D27D4EB4Full) + x) ^ (z * 0x9E3779B97F4A7C15ull)) };
}
// One word: 38 bits of the key, 5 bits of the logarithm of the work, 1 mark, 10 bits pn, 10 bits dn. A number is exact below 128 and
// then rounded up to 64 steps an octave, so a number that reached its threshold still does when it is read back. A decided entry
// has a zero for one number, and in the place of the other, which is infinite, ten more bits of the key; of a win, four, and half
// the plies to the end, which show the check a way that comes nearer to it with every move.
using Entry = std::atomic<u64>;
constexpr int WAYS = 8;                                                                                       // entries per bucket: a cache line
Entry* tt; u64 buckets; std::atomic<u64> filled{ 0 };
constexpr u64 squeeze(u32 x)
{
        if (x < 128) return x;
        int const o = std::bit_width(x) - 7; u64 const m = (u64(x) + (1u << o) - 1) >> o;                        // 64...128
        return std::min<u64>(64 * u64(o) + m, 1023);
}
constexpr u32 stretch(u64 c) { return c < 128 ? u32(c) : u32(64 + c % 64) << (c / 64 - 1); }
static_assert([] { for (u32 x = 1; x < 1 << 20; x += 1 + x / 1000) if (stretch(squeeze(x)) < x || stretch(squeeze(x)) > x + x / 32 || squeeze(stretch(squeeze(x))) != squeeze(x)) return false; return true; }());
u64 more_key(Hk k) { return 1 + (k.b & 0xFFFFF) % 1023; }
u64 key_and_plies(Hk k, int plies) { return u64(1 + (k.b & 0xFFFFF) % 15) << 6 | u64(std::min((plies + 1) / 2, 63)); }
u64 pack(Hk k, Val v, unsigned w)
{
        u64 const pn = v.pn == 0 ? 0 : v.dn == 0 ? more_key(k) : squeeze(v.pn), dn = v.pn == 0 ? key_and_plies(k, v.plies) : v.dn == 0 ? 0 : squeeze(v.dn);
        return k.b >> 26 << 26 | u64(std::min(w, 31u)) << 21 | u64(v.taint) << 20 | dn << 10 | pn;
}
unsigned work_of(u64 d) { return unsigned(d >> 21 & 31); }
bool same(u64 d, Hk k)
{
        if ((d ^ k.b) >> 26 || !d) return false;
        u64 const pn = d & 1023, dn = d >> 10 & 1023;
        return pn && dn ? true : pn ? pn == more_key(k) : dn >> 6 == key_and_plies(k, 0) >> 6;
}
Val unpack(u64 d)
{
        u64 const pn = d & 1023, dn = d >> 10 & 1023;
        return { !pn ? 0 : !dn ? OO : stretch(pn), !dn ? 0 : !pn ? OO : stretch(dn), (d >> 20 & 1) != 0, pn ? 0 : int(dn & 63) * 2 };
}
Entry* bucket(Hk k) { return tt + u64((static_cast<unsigned __int128>(k.a) * buckets) >> 64) * WAYS; }
bool look_up(Hk k, Val& v)
{
        Entry* e = bucket(k);
        for (int i = 0; i < WAYS; ++i) { u64 const d = e[i].load(std::memory_order_relaxed); if (same(d, k)) { v = unpack(d); return true; } }
        return false;
}
void keep(Hk k, Val v, u64 work)
{
        unsigned w = unsigned(std::bit_width(work)); if (v.pn == 0 || v.dn == 0) w += 2;                  // a decided one is worth more
        Entry* e = bucket(k); int at = 0; unsigned least = 1000;
        for (int i = 0; i < WAYS; ++i) {
                u64 const d = e[i].load(std::memory_order_relaxed);
                if (!d) { if (least) { at = i; least = 0; } continue; }
                if (same(d, k)) { if (unpack(d).pn == 0) return; at = i; w = std::max(w, work_of(d)); least = 0; break; }
                if (work_of(d) < least) { least = work_of(d); at = i; }
        }
        if (!e[at].load(std::memory_order_relaxed)) filled.fetch_add(1, std::memory_order_relaxed);
        e[at].store(pack(k, v, w), std::memory_order_relaxed);
}
constexpr std::size_t BUSY = 1 << 20;
std::array<std::atomic<std::uint8_t>, BUSY> busy;
std::atomic<std::uint8_t>& busy_of(Hk k) { return busy[k.b >> 44]; }

int attacker, n_db; std::atomic<bool> stop{ false }; std::atomic<u64> nodes{ 0 }, hits{ 0 };
double const DIV = std::getenv("DIV") ? std::atof(std::getenv("DIV")) : 4.0;              // men per factor of e
double const EPS = std::getenv("EPS") ? std::atof(std::getenv("EPS")) : 0.25;
bool const SUM = std::getenv("SUM") != nullptr;           // delta: the sum, instead of the largest one and the number of the others
int KING = std::getenv("KING") ? std::atoi(std::getenv("KING")) : 5;                       // in half men
// without a look at the moves: the side to move has no pieces, or the other side just made a king in breakthrough
bool gone(Pos const& p) { return (p.m[p.stm] | p.k[p.stm]).empty() || (BREAKTHROUGH && !(p.k[0] | p.k[1]).empty()); }
// the game has ended, by that or for want of a move: the side to move wins in the giveaway game, else it loses
bool ended_for_attacker(Pos const& p) { return (p.stm == attacker) == GIVEAWAY; }
bool one_bit = false;                                     // the databases: win or loss in memory (tbgen/wl.hpp), or a store of the builder
bool won_by_attacker(Pos const& p)
{
        if (!one_bit) { int const w = wdl_of(probe(p)); return (p.stm == attacker ? w : -w) == 2; }
        u64 const w = u64(block_bits(p.m[0], 0)), b = u64(block_bits(p.m[1], 0));
        return (p.stm == 0 ? wl::wins(w, b) : wl::wins(wl::turned(b), wl::turned(w))) == (p.stm == attacker);
}
// of a position in the databases that is won
int plies_of(Pos const& p) { return one_bit ? 0 : int(shown_plies(plies(probe(p)))); }
struct Child { Pos p; Hk k; Val v; bool fixed; };

struct Thread {
        std::vector<Hk> path; u64 mine = 0; unsigned id = 0;
        // alone: a search that takes only the wins from the table. The rest may rest on a repetition in another line, so it keeps its own
        bool alone = false; std::unordered_map<u64, Val> notes;
        // settled: of the wins only those too that this tells (the plies, or -1). limit: gives up after so many nodes
        std::function<int(Hk)> settled; u64 limit = ~u64(0);
        bool find(Hk k, Val& v) const
        {
                if (settled) {
                        if (int const d = settled(k); d >= 0) { v = WON; v.plies = d; return true; }
                        if (auto const n = notes.find(k.a); n != notes.end()) { v = n->second; return true; }
                        return false;
                }
                if (Val t; look_up(k, t) && (!alone || t.pn == 0)) { v = t; return true; }
                if (auto const n = alone ? notes.find(k.a) : notes.end(); n != notes.end()) { v = n->second; return true; }
                return false;
        }
        Val search_from(Pos const& p, std::function<int(Hk)> told, u64 most)
        {
                path.clear(); notes.clear(); settled = std::move(told); limit = mine + most; Val const v = search(p, key(p), OO, OO);
                settled = nullptr; limit = ~u64(0); notes.clear(); return v;
        }
        Val search_alone(Pos const& p) { path.clear(); notes.clear(); alone = true; Val const v = search(p, key(p), OO, OO); alone = false; notes.clear(); return v; }
        static int material(Pos const& p, int s) { return 2 * int(p.m[s].size()) + KING * int(p.k[s].size()); }
        Val leaf(Pos const& p, std::vector<Move> const& ms)
        {
                // the material after the captures that are due, one line of them
                Pos q = p; std::vector<Move> n = ms;
                for (int i = 0; i < 6 && !n.empty() && !n[0].captured.empty(); ++i) { q = n[0].next; if (gone(q)) break; n = ludi_moves::moves(q); }
                double const a = (material(q, attacker) - material(q, 1 - attacker)) / (GIVEAWAY ? -2.0 : 2.0);
                double const total = (material(q, 0) + material(q, 1)) / 2.0;
                double const f = std::exp(std::clamp(a * (1 + 6 / (total + 2)) / DIV * 2, -7.0, 7.0));
                double const n0 = double(ms.size());
                double const pn = 8 / f * (p.stm == attacker ? 1 : n0), dn = 8 * f * (p.stm == attacker ? n0 : 1);
                return { cap(u64(std::max(1.0, pn))), cap(u64(std::max(1.0, dn))) };
        }
        // the value of a child on first sight; fixed: nothing will change it
        void look(Child& c)
        {
                Pos const& p = c.p; c.fixed = false;
                if (gone(p)) { c.v = ended_for_attacker(p) ? WON : LOST; c.fixed = true; return; }
                if (int(p.occ().size()) <= n_db) {
                        ++hits;
                        c.v = won_by_attacker(p) ? WON : LOST; if (c.v.pn == 0) c.v.plies = plies_of(p); c.fixed = true; return;
                }
                for (Hk const& k : path) if (k.a == c.k.a && k.b == c.k.b) { c.v = LOST_PATH; c.fixed = true; return; }
                if (find(c.k, c.v)) return;
                auto const ms = ludi_moves::moves(p);
                if (ms.empty()) { c.v = ended_for_attacker(p) ? WON : LOST; c.fixed = true; return; }
                c.v = leaf(p, ms);
        }
        Val again(Pos const& p, Hk k) { return search(p, k, OO, OO); }
        Val search(Pos const& p, Hk k, u32 tp, u32 td)
        {
                ++mine; if ((mine & 1023) == 0) nodes += 1024;
                u64 const before = mine;
                bool const any = p.stm == attacker;
                path.push_back(k); auto& b = busy_of(k); ++b;
                std::vector<Child> cs;
                ludi_moves::for_each_move(p, [&](Move const& mv) { cs.push_back({ mv.next, key(mv.next), {}, false }); return true; });
                for (auto& c : cs) look(c);
                Val r{};
                bool first = true;
                for (;;) {
                        // phi: what one child has to reach, delta: what all have to
                        u32 best = OO, delta_max = 0; u64 delta = 0; int open = 0, undecided = 0; bool taint = false, clean_choice = false;
                        for (auto& c : cs) {
                                if (!c.fixed && !first) { Val v; if (find(c.k, v)) c.v = v; }
                                u32 const phi = any ? c.v.pn : c.v.dn, dl = any ? c.v.dn : c.v.pn;
                                best = std::min(best, phi);
                                if (dl == OO) ++open; else if (dl) { delta += dl; delta_max = std::max(delta_max, dl); ++undecided; }
                                taint |= c.v.taint; clean_choice |= phi == 0 && !c.v.taint;
                        }
                        first = false;
                        u32 const d = open ? OO : SUM ? cap(delta) : undecided ? cap(u64(delta_max) + u64(undecided - 1)) : 0;
                        r = any ? Val{ best, d } : Val{ d, best };
                        if (r.dn == 0) r.taint = any ? taint : !clean_choice; else r.taint = false;
                        if (r.pn == 0) { r.plies = any ? 1 << 20 : 0; for (auto const& c : cs) if (c.v.pn == 0) r.plies = 1 + (any ? std::min(r.plies - 1, c.v.plies) : std::max(r.plies - 1, c.v.plies)); }
                        if (r.pn >= tp || r.dn >= td || r.pn == 0 || r.dn == 0 || mine > limit || stop.load(std::memory_order_relaxed)) break;
                        // the child to search: the least phi, a busy one counted as more
                        int at = -1; double least = 1e30; u32 second = OO;
                        for (int i = 0; i < int(cs.size()); ++i) {
                                u32 const phi = any ? cs[std::size_t(i)].v.pn : cs[std::size_t(i)].v.dn;
                                if (phi == OO || phi == 0) continue;
                                double const x = phi * (1.0 + busy_of(cs[std::size_t(i)].k).load(std::memory_order_relaxed)) + (id ? double((mixer(cs[std::size_t(i)].k.a + id) & 7)) * 0.01 : 0);
                                if (x < least) { least = x; at = i; }
                        }
                        for (int i = 0; i < int(cs.size()); ++i) if (i != at) second = std::min(second, any ? cs[std::size_t(i)].v.pn : cs[std::size_t(i)].v.dn);
                        Child& c = cs[std::size_t(at)];
                        u32 const phi = any ? c.v.pn : c.v.dn, dl = any ? c.v.dn : c.v.pn, tphi = any ? tp : td, tdl = any ? td : tp;
                        u32 const np = std::max(phi + 1, std::min(tphi, second == OO ? OO : cap(u64(double(second) * (1 + EPS)) + 1)));
                        u32 const others = d - dl > OO ? 0 : d - dl;
                        u32 const nd = tdl == OO ? OO : SUM ? std::max(dl + 1, tdl - others) : std::max(dl + 1, tdl - u32(undecided - 1));
                        c.v = search(c.p, c.k, any ? np : nd, any ? nd : np);
                }
                path.pop_back(); --b;
                if (settled || (alone && r.pn != 0)) notes[k.a] = r; else keep(k, r, mine - before + 1);
                return r;
        }
};

#include <unordered_set>

// The check of a proof: every move of the defender, and of the attacker one that wins. The positions are gathered first, each once,
// and then settled from the ends back, as in a database: a position counts as won only by way of positions settled before it, so
// nothing rests on a circle. The move is the one with the shortest win by the table, so circles are rare. Where they leave some
// unsettled, the attacker's other proven moves are gathered too, for a part of those at a time.
// The last one gathered is looked at first, so few are open at a time. Of a settled one only its hash and its depth are kept.
struct Walk {
        static constexpr u32 none = ~u32(0);
        struct Ref { u32 x = none, gen = 0; };                          // a node, unless it has been settled and its place used again
        struct Node { Pos p; u32 parents = none, left = 0, gen = 0; int deepest = 0; bool all = false, live = false, looked = false; };
        struct Edge { Ref parent; u32 next; };
        std::vector<Node> node; std::vector<Edge> edge; std::vector<u32> free_nodes, free_edges; std::vector<Ref> todo; std::unordered_map<u64, u32> at;
        // the settled: 54 bits of the hash, of which the place tells the other ten, and ten bits of depth, plus one
        static constexpr int room_bits = 28; static constexpr u64 room = 1ull << room_bits, open_room = 8'000'000;
        u64* settled = static_cast<u64*>(mmap(nullptr, room * 8, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
        u64 n_settled = 0, researched = 0, leaves = 0; int root_depth = -1; std::string bad;
        std::mutex door;
        ~Walk() { munmap(settled, room * 8); }
        u64 positions() const { return n_settled + at.size(); }

        std::atomic_ref<u64> place(u64 h) const        // (read beside the one that writes)
        {
                for (u64 i = h >> (64 - room_bits);; i = (i + 1) & (room - 1))
                        if (u64 const x = std::atomic_ref(settled[i]).load(std::memory_order_relaxed); x == 0 || x >> 10 == (h & (~u64(0) >> 10))) return std::atomic_ref(settled[i]);
        }
        int depth_of(Hk k) const { return int(place(id(k)) & 1023) - 1; }        // -1: not settled
        int depth_of(Pos const& p) const { return depth_of(key(p)); }

        // the plies to the end where the game or the databases tell; -1: not won there, -2: they do not tell
        static int told(Pos const& c)
        {
                if (gone(c)) return ended_for_attacker(c) ? 0 : -1;
                if (int(c.occ().size()) <= n_db) return !won_by_attacker(c) ? -1 : plies_of(c);
                return ludi_moves::moves(c).empty() ? (ended_for_attacker(c) ? 0 : -1) : -2;
        }
        static std::vector<Pos> children(Pos const& p)
        {
                std::vector<Pos> cs; for (auto const& m : ludi_moves::moves(p)) if (std::ranges::find(cs, m.next) == cs.end()) cs.push_back(m.next);
                return cs;
        }
        static int proven(Pos const& c) { Val v; return look_up(key(c), v) && v.pn == 0 ? v.plies : -1; }       // the plies the table tells, or -1
        static u64 id(Hk k) { return k.a ^ (k.b * 0x9E3779B97F4A7C15ull); }
        static u64 id(Pos const& p) { return id(key(p)); }

        bool open(Ref r) const { return node[r.x].live && node[r.x].gen == r.gen; }
        u32 enter(Pos const& p)
        {
                auto const [it, is_new] = at.try_emplace(id(p), 0);
                if (!is_new) return it->second;
                u32 x;
                if (free_nodes.empty()) { x = u32(node.size()); node.emplace_back(); } else { x = free_nodes.back(); free_nodes.pop_back(); }
                u32 const gen = node[x].gen + 1;
                node[x] = { .p = p, .gen = gen, .live = true };
                return it->second = x;
        }
        void settle(u32 first, int first_depth)
        {
                for (std::vector<std::pair<u32, int>> now{ { first, first_depth } }; !now.empty();) {
                        auto const [c, depth] = now.back(); now.pop_back();
                        if (!node[c].live) continue;
                        if (depth > 1022) { bad = "too deep"; return; }
                        if (n_settled > room / 8 * 7) { bad = "more positions than there is room for"; return; }
                        u64 const h = id(node[c].p);
                        place(h) = h << 10 | u64(depth + 1); ++n_settled; at.erase(h);
                        if (h == root_id) root_depth = depth;
                        node[c].live = false; free_nodes.push_back(c);
                        for (u32 e = node[c].parents; e != none;) {
                                Edge const up = edge[e]; free_edges.push_back(std::exchange(e, up.next));
                                if (!open(up.parent)) continue;
                                Node& n = node[up.parent.x];
                                n.deepest = std::max(n.deepest, depth + 1);
                                if (n.p.stm == attacker) now.emplace_back(up.parent.x, depth + 1); else if (--n.left == 0) now.emplace_back(up.parent.x, n.deepest);
                        }
                }
        }
        // The wins that the table knows of the open positions lead only to each other. So the attacker's ones are searched again, some at
        // a time, with no other wins than the settled ones to rest on, with ever more nodes until enough are won. Whether any was settled
        bool break_circles(int T)
        {
                bool any = false;
                for (u64 most = 1000; most <= 100'000'000 && root_depth < 0; most *= 10) {
                        std::vector<Ref> open_ones; for (u32 x = 0; x < node.size(); ++x) if (node[x].live && node[x].p.stm == attacker) open_ones.push_back({ x, node[x].gen });
                        // those with the fewest pieces first: the others mostly rest on them
                        std::ranges::stable_sort(open_ones, {}, [&](Ref r) { return node[r.x].p.occ().size(); });
                        std::size_t const n = std::min<std::size_t>(open_ones.size(), 100'000'000 / most);
                        std::atomic<std::size_t> next{ 0 }, found{ 0 }; std::vector<std::thread> ts;
                        for (int me = 0; me < T; ++me) ts.emplace_back([&, me] {
                                Thread t; t.id = unsigned(me);
                                for (std::size_t i; (i = next++) < n;) {
                                        Pos p; { std::lock_guard const l(door); if (!open(open_ones[i])) continue; p = node[open_ones[i].x].p; }
                                        Val const v = t.search_from(p, [&](Hk k) { return depth_of(k); }, most);
                                        std::lock_guard const l(door);
                                        if (v.pn == 0 && open(open_ones[i])) { ++found; settle(open_ones[i].x, v.plies); }
                                }
                        });
                        for (auto& t : ts) t.join();
                        std::printf("   check: circles: %zu of %zu searched from the settled ones with %lu nodes each were won; %zu still open\n", found.load(), n, most, at.size()); std::fflush(stdout);
                        any |= found != 0;
                        if (found * 100 >= n) return any;
                }
                return any;
        }
        // x to the position c, which is open
        void link(u32 x, Pos const& c)
        {
                u32 const k = enter(c); if (!node[k].looked) todo.push_back({ k, node[k].gen });      // not left waiting below others: what rests on it would pile up
                Edge const e{ { x, node[x].gen }, node[k].parents };
                if (free_edges.empty()) { node[k].parents = u32(edge.size()); edge.push_back(e); }
                else { node[k].parents = free_edges.back(); free_edges.pop_back(); edge[node[k].parents] = e; }
        }
        // all: every proven move of the attacker, else one
        void look_at(Ref r, bool all, Thread& t)
        {
                u32 const x = r.x;
                Pos p; { std::lock_guard const l(door); if (!open(r) || std::exchange(node[x].looked, true)) return; p = node[x].p; }
                auto const cs = children(p); std::vector<int> told_of; for (auto const& c : cs) told_of.push_back(told(c));
                if (p.stm != attacker) {
                        std::lock_guard const l(door);
                        if (!open(r)) return;
                        for (std::size_t i = 0; i < cs.size(); ++i) {
                                if (told_of[i] == -1) { bad = "a move of the defender is not lost: " + fen_of(cs[i]); return; }
                                if (told_of[i] >= 0) ++leaves; else told_of[i] = depth_of(cs[i]);
                                if (told_of[i] >= 0) node[x].deepest = std::max(node[x].deepest, told_of[i] + 1); else { link(x, cs[i]); ++node[x].left; }
                        }
                        if (node[x].left == 0) settle(x, node[x].deepest);
                        return;
                }
                // to a position that is known to be won, if there is one
                auto const known = [&] {
                        int best = -1; bool leaf = false;
                        for (std::size_t i = 0; i < cs.size(); ++i) if (int const d = told_of[i] == -2 ? depth_of(cs[i]) : told_of[i]; d >= 0 && (best < 0 || d < best)) { best = d; leaf = told_of[i] >= 0; }
                        if (best >= 0) { leaves += leaf; settle(x, best + 1); }
                        return best >= 0;
                };
                { std::lock_guard const l(door); if (!open(r) || known()) return; }
                std::vector<std::pair<int, Pos>> won;
                for (int round = 0; round < 3 && won.empty(); ++round) {
                        for (std::size_t i = 0; i < cs.size(); ++i) if (int const d = told_of[i] == -2 ? proven(cs[i]) : -1; d >= 0) won.emplace_back(d, cs[i]);
                        if (!won.empty()) break;
                        { std::lock_guard const l(door); ++researched; }
                        t.path.clear();
                        if (round == 0) t.again(p, key(p)); else if (round == 1) t.search_alone(p); else for (std::size_t i = 0; i < cs.size(); ++i) if (told_of[i] == -2) if (Val const v = t.search_alone(cs[i]); v.pn == 0) { won.emplace_back(v.plies, cs[i]); break; }
                }
                std::lock_guard const l(door);
                if (!open(r) || known()) return;
                if (won.empty()) { bad = "not proven again: " + fen_of(p); return; }
                if (!all) std::swap(won.front(), *std::ranges::min_element(won, {}, &std::pair<int, Pos>::first)), won.resize(1);
                for (auto const& c : won) link(x, c.second);
        }
        // the plies to the end along this proof; -1: not shown, and why in bad
        u64 root_id = 0;
        int go(Pos const& root, int T)
        {
                root_id = id(root); todo.push_back({ enter(root), 1 }); auto const t0 = std::chrono::steady_clock::now(); double next = 60;
                for (bool all = false;; all = true) {
                        if (all) {
                                std::size_t n = 0;
                                for (u32 x = 0; x < node.size() && n < 100'000; ++x) if (node[x].live && node[x].p.stm == attacker && !node[x].all) { node[x].all = true; node[x].looked = false; todo.push_back({ x, node[x].gen }); ++n; }
                                std::printf("   check: %zu positions rest on a circle so far, all moves of %zu\n", at.size(), n); std::fflush(stdout);
                                if (n == 0 && !break_circles(T)) { bad = "a circle"; return -1; }
                                if (!bad.empty()) return -1;
                                if (root_depth >= 0) return root_depth;
                        }
                        for (bool full = true; std::exchange(full, false);) {
                        std::atomic<int> working{ 0 }; std::vector<std::thread> ts;
                        for (int me = 0; me < T; ++me) ts.emplace_back([&, me] {
                                Thread t; t.id = unsigned(me);
                                for (;;) {
                                        Ref r; bool every = false;
                                        {
                                                std::lock_guard const l(door);
                                                if (at.size() > open_room) full = true;
                                                if (full || !bad.empty() || root_depth >= 0 || (todo.empty() && working == 0)) return;
                                                if (!todo.empty()) { r = todo.back(); todo.pop_back(); ++working; every = open(r) && node[r.x].all; }
                                                if (me == 0) if (double const s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); s > next) { next *= 1.5; std::printf("   check %6.0f s %lu positions, %zu of them open, %lu searched again\n", s, positions(), at.size(), researched); std::fflush(stdout); }
                                        }
                                        if (r.x == none) { std::this_thread::yield(); continue; }
                                        look_at(r, every, t); --working;
                                }
                        });
                        for (auto& t : ts) t.join();
                        // most of the open ones wait for a circle: break some to make room
                        while (full && bad.empty() && root_depth < 0 && at.size() > open_room / 4 * 3)
                                if (!break_circles(T)) bad = "more open positions than there is room for";
                        if (!bad.empty()) return -1;
                        if (root_depth >= 0) return root_depth;
                        }
                }
        }
};

int main(int argc, char** argv)
{
        if (argc < 7) return 2;
        init_tables(); init_cc(); g_metric = Metric::dtm; g_granularity = Granularity::material;
        n_db = std::atoi(argv[2]); one_bit = std::string(argv[1]) == "wl";
        if (one_bit) { if (wl::run(n_db, "") != 0) return 1; }
        else { open_store(argv[1], n_db); g_dir = argv[1]; g_frozen = true; }
        attacker = std::atoi(argv[3]);
        u64 const mib = std::strtoull(argv[4], nullptr, 10); buckets = (mib << 20) / (WAYS * sizeof(Entry));
        u64 const bytes = buckets * WAYS * sizeof(Entry);
        // TABLE: a file in /dev/shm, which the next run goes on with
        char const* const file = std::getenv("TABLE"); int const fd = file ? ::open(file, O_RDWR | O_CREAT, 0644) : -1;
        if (file && (fd < 0 || ftruncate(fd, off_t(bytes)) != 0)) { std::perror(file); return 2; }
        tt = static_cast<Entry*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, file ? MAP_SHARED : MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, fd, 0));
        if (tt == MAP_FAILED) { std::perror("the table"); return 2; }
        madvise(tt, bytes, MADV_HUGEPAGE);
        if (file) { for (u64 i = 0; i < buckets * WAYS; ++i) filled += tt[i].load(std::memory_order_relaxed) != 0; std::printf("table %s: %lu entries\n", file, filled.load()); std::fflush(stdout); }
        int const T = std::atoi(argv[5]);
        std::vector<double> rounds; for (char* p = argv[6]; ; ++p) { rounds.push_back(std::strtod(p, &p)); if (*p != ',') break; }
        std::vector<bool> settled(std::size_t(std::max(argc, 8)));
        constexpr int n = N / BOARD_H * ((BOARD_H - 2) / 2);
        std::string w, b; for (int i = 1; i <= n; ++i) { b += (i > 1 ? "," : "") + std::to_string(i); w += (i > 1 ? "," : "") + std::to_string(N - n + i); }
        Pos root; if (!parse_fen(argc > 7 ? argv[7] : "W:W" + w + ":B" + b, root)) return 2;

        for (double const secs : rounds) for (int arg = 7; arg < std::max(argc, 8); ++arg) {   // every root in turn, with the table of the ones before it
        if (settled[std::size_t(arg)]) continue;
        if (arg < argc && !parse_fen(argv[arg], root)) return 2;
        std::cout << fen_of(root) << " attacker " << (attacker ? "black" : "white") << std::endl;
        {
                stop = false; nodes = 0; for (auto& b : busy) b = 0;
                auto const t1 = std::chrono::steady_clock::now(); auto const gone = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count(); };
                Hk const rk = key(root); std::atomic<int> left{ T }; std::vector<std::thread> us; double next = 60; Val v{ 1, 1 };
                for (int me = 0; me < T; ++me) us.emplace_back([&, me] { Thread t; t.id = unsigned(me); Val const x = t.search(root, rk, OO, OO); nodes += t.mine & 1023; if (x.pn == 0 || x.dn == 0) stop = true; --left; });
                auto const tell = [&](char const* what) { look_up(rk, v); std::printf("%s %6.0f s %12lu nodes %5.1f%% full  pn %u dn %u%s ", what, gone(), nodes.load(), 100. * double(filled) / double(buckets * WAYS), v.pn, v.dn, v.taint ? " provisional" : ""); Val c; for (auto const& m : ludi_moves::moves(root)) if (look_up(key(m.next), c)) std::printf(" %d-%d:%u/%u", m.from + 1, m.to + 1, c.pn, c.dn); std::puts(""); std::fflush(stdout); };
                while (left > 0) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); if (gone() > secs) stop = true; if (gone() > next) { next *= 1.5; tell("  "); } }
                for (auto& t : us) t.join();
                tell("search"); 
                if (v.pn == 0) {
                        stop = false; for (auto& b : busy) b = 0;
                        Walk w; auto const t2 = std::chrono::steady_clock::now(); int const d = w.go(root, T);
                        if (d < 0) { std::printf("WON by the search, the check failed: %s; %lu positions, %lu searched again\n", w.bad.c_str(), w.positions(), w.researched); std::fflush(stdout); continue; }
                        std::printf("PROVEN; walked: %lu positions, %lu leaves in the databases, %lu searched again, at most %d plies, %.0f s\n", w.positions(), w.leaves, w.researched, d, std::chrono::duration<double>(std::chrono::steady_clock::now() - t2).count()); std::fflush(stdout);
                        settled[std::size_t(arg)] = true; continue;
                }
                if (v.dn != 0) { std::puts("open"); std::fflush(stdout); continue; }
                stop = false; for (auto& b : busy) b = 0;
        }
        // the closed set
        constexpr u64 ROOM = 1ull << 27;
        auto* const seen = static_cast<std::atomic<u64>*>(mmap(nullptr, ROOM * 8, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
        std::atomic<u64> n_seen{ 0 }, n_db_ends{ 0 }, n_ends{ 0 }, again{ 0 }, again_nodes{ 0 }, provisional{ 0 }, bad{ 0 }; std::array<std::atomic<u64>, 33> by_pieces{};
        auto const id = [](Hk k) { u64 const h = k.a ^ (k.b * 0x9E3779B97F4A7C15ull); return h ? h : 1; };
        auto const is_seen = [&](Hk k) { u64 const h = id(k); for (u64 i = h >> 37;; i = (i + 1) & (ROOM - 1)) { u64 const x = seen[i].load(); if (x == h) return true; if (!x) return false; } };
        auto const enter = [&](Hk k) { u64 const h = id(k); for (u64 i = h >> 37;; i = (i + 1) & (ROOM - 1)) { u64 x = seen[i].load(); if (x == h) return false; if (!x) { if (seen[i].compare_exchange_strong(x, h)) { ++n_seen; return true; } if (x == h) return false; } } };
        std::vector<Pos> heap; std::mutex door; std::atomic<int> idle{ 0 }; auto const t0 = std::chrono::steady_clock::now(); auto const el = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
        // -1: a win for the attacker, 1: held for good, 0: to be looked into
        auto const known = [&](Pos const& c) {
                if (gone(c)) { ++n_ends; return ended_for_attacker(c) ? -1 : 1; }
                if (int(c.occ().size()) <= n_db) { ++n_db_ends; return won_by_attacker(c) ? -1 : 1; }
                if (ludi_moves::moves(c).empty()) { ++n_ends; return ended_for_attacker(c) ? -1 : 1; }
                return 0;
        };
        enter(key(root)); heap.push_back(root); std::atomic<int> alive{ T }; std::vector<std::thread> ts;
        for (int me = 0; me < T; ++me) ts.emplace_back([&, me] {
                Thread t; t.id = unsigned(me); std::vector<Pos> mine; bool rests = false;
                while (!stop) {
                        if (mine.empty()) {
                                std::unique_lock const l(door);
                                if (heap.empty()) { if (!rests) { rests = true; ++idle; } if (idle == T) break; }
                                else { if (rests) { rests = false; --idle; } auto const n = std::min<std::size_t>(heap.size(), 64); mine.assign(heap.end() - std::ptrdiff_t(n), heap.end()); heap.resize(heap.size() - n); }
                        }
                        if (mine.empty()) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue; }
                        if (mine.size() > 256) { std::unique_lock const l(door); if (heap.size() < 4096) { heap.insert(heap.end(), mine.begin(), mine.begin() + 128); mine.erase(mine.begin(), mine.begin() + 128); } }
                        Pos const p = mine.back(); mine.pop_back(); ++by_pieces[std::size_t(p.occ().size())];
                        auto const ms = ludi_moves::moves(p);
                        if (p.stm == attacker) {                                                // every move; none at all: the attacker has lost
                                for (auto const& m : ms) { int const v = known(m.next); if (v < 0) { ++bad; std::printf("BAD: %s wins\n", fen_of(m.next).c_str()); } else if (v == 0 && enter(key(m.next))) mine.push_back(m.next); }
                                continue;
                        }
                        if (ms.empty()) { ++bad; std::printf("BAD: %s has ended\n", fen_of(p).c_str()); continue; }
                        bool held = false; std::vector<Pos> open;
                        for (auto const& m : ms) { int const v = known(m.next); if (v > 0) { held = true; break; } if (v == 0) open.push_back(m.next); }
                        if (held) continue;
                        for (auto const& c : open) if (is_seen(key(c))) { held = true; break; }
                        if (held) continue;
                        for (int round = 0; round < 2 && !held; ++round) {
                                Pos const* maybe = nullptr;
                                for (auto const& c : open) { Val v; if (!look_up(key(c), v) || v.dn != 0) continue; if (!v.taint) { maybe = &c; held = true; break; } maybe = &c; }
                                if (maybe) { if (!held) ++provisional; held = true; if (enter(key(*maybe))) mine.push_back(*maybe); }
                                else if (!round) { ++again; u64 const n = t.mine; t.path.clear(); Val const v = t.search(p, key(p), OO, OO); again_nodes += t.mine - n; if (stop) break; if (v.dn != 0) { ++bad; std::printf("BAD: %s lost after all\n", fen_of(p).c_str()); break; } }
                        }
                        if (!held && !stop) { ++bad; std::printf("BAD: no reply kept for %s\n", fen_of(p).c_str()); }
                }
                --alive;
        });
        double next = 20;
        auto const say = [&] { std::printf("%6.0f s  %lu positions, %lu ends in the databases, %lu searched again (%lu nodes), %lu on a provisional reply, bad %lu\n", el(), n_seen.load(), n_db_ends.load(), again.load(), again_nodes.load(), provisional.load(), bad.load()); std::fflush(stdout); };
        while (alive > 0) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); if (el() > secs || n_seen > ROOM / 10 * 9 || bad > 20) stop = true; if (el() > next) { next *= 1.6; say(); } }
        for (auto& t : ts) t.join();
        say(); std::puts(stop ? "not finished" : bad ? "NOT HELD" : "HELD"); settled[std::size_t(arg)] = !stop;
        for (std::size_t n = 0; n < 33; ++n) if (by_pieces[n]) std::printf("%zu:%lu ", n, by_pieces[n].load());
        std::puts("");
        munmap(seen, ROOM * 8);
        }
}
