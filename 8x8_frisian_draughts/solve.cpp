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
#include <sys/mman.h>
using u32 = std::uint32_t; using u64 = std::uint64_t;
constexpr u32 OO = 1u << 28;
u32 cap(u64 x) { return x >= OO ? OO - 1 : u32(x); }
struct Val { u32 pn, dn; bool taint = false; };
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
// has a zero for one number, and in the place of the other, which is infinite, ten more bits of the key.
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
u64 pack(Hk k, Val v, unsigned w)
{
        u64 const pn = v.pn == 0 ? 0 : v.dn == 0 ? more_key(k) : squeeze(v.pn), dn = v.pn == 0 ? more_key(k) : v.dn == 0 ? 0 : squeeze(v.dn);
        return k.b >> 26 << 26 | u64(std::min(w, 31u)) << 21 | u64(v.taint) << 20 | dn << 10 | pn;
}
unsigned work_of(u64 d) { return unsigned(d >> 21 & 31); }
bool same(u64 d, Hk k)
{
        if ((d ^ k.b) >> 26 || !d) return false;
        u64 const pn = d & 1023, dn = d >> 10 & 1023;
        return pn && dn ? true : (pn | dn) == more_key(k);
}
Val unpack(u64 d)
{
        u64 const pn = d & 1023, dn = d >> 10 & 1023;
        return { !pn ? 0 : !dn ? OO : stretch(pn), !dn ? 0 : !pn ? OO : stretch(dn), (d >> 20 & 1) != 0 };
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
struct Child { Pos p; Hk k; Val v; bool fixed; };

struct Thread {
        std::vector<Hk> path; u64 mine = 0; unsigned id = 0;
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
                        c.v = won_by_attacker(p) ? WON : LOST; c.fixed = true; return;
                }
                for (Hk const& k : path) if (k.a == c.k.a && k.b == c.k.b) { c.v = LOST_PATH; c.fixed = true; return; }
                if (look_up(c.k, c.v)) return;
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
                                if (!c.fixed && !first) { Val v; if (look_up(c.k, v)) c.v = v; }
                                u32 const phi = any ? c.v.pn : c.v.dn, dl = any ? c.v.dn : c.v.pn;
                                best = std::min(best, phi);
                                if (dl == OO) ++open; else if (dl) { delta += dl; delta_max = std::max(delta_max, dl); ++undecided; }
                                taint |= c.v.taint; clean_choice |= phi == 0 && !c.v.taint;
                        }
                        first = false;
                        u32 const d = open ? OO : SUM ? cap(delta) : undecided ? cap(u64(delta_max) + u64(undecided - 1)) : 0;
                        r = any ? Val{ best, d } : Val{ d, best };
                        if (r.dn == 0) r.taint = any ? taint : !clean_choice; else r.taint = false;
                        if (r.pn >= tp || r.dn >= td || r.pn == 0 || r.dn == 0 || stop.load(std::memory_order_relaxed)) break;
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
                keep(k, r, mine - before + 1);
                return r;
        }
};

#include <unordered_set>

// The check of a proof: every move of the defender, and of the attacker one that wins. The positions are gathered first, each once,
// and then settled from the ends back, as in a database: a position counts as won only by way of positions settled before it, so
// nothing rests on a circle. Where that leaves some unsettled, the attacker's other proven moves are gathered too.
struct Walk {
        static constexpr u32 none = ~u32(0);
        struct Node { Pos p; u32 parents = none, left = 0; int depth = -1, deepest = 0; bool all = false; };
        struct Edge { u32 parent, next; };
        std::vector<Node> done; std::vector<Edge> edges; std::unordered_map<u64, u32> at; std::vector<u32> todo;
        u64 researched = 0, leaves = 0, room = 16'000'000; std::string bad;
        std::mutex door;

        // the plies to the end where the game or the databases tell; -1: not won there, -2: they do not tell
        static int told(Pos const& c)
        {
                if (gone(c)) return ended_for_attacker(c) ? 0 : -1;
                if (int(c.occ().size()) <= n_db) return !won_by_attacker(c) ? -1 : one_bit ? 0 : int(shown_plies(plies(probe(c))));
                return ludi_moves::moves(c).empty() ? (ended_for_attacker(c) ? 0 : -1) : -2;
        }
        static std::vector<Pos> children(Pos const& p)
        {
                std::vector<Pos> cs; for (auto const& m : ludi_moves::moves(p)) if (std::ranges::find(cs, m.next) == cs.end()) cs.push_back(m.next);
                return cs;
        }
        static bool proven(Pos const& c) { Val v; return look_up(key(c), v) && v.pn == 0; }
        static u64 id(Pos const& p) { Hk const k = key(p); return k.a ^ (k.b * 0x9E3779B97F4A7C15ull); }

        u32 enter(Pos const& p)
        {
                auto const [it, is_new] = at.try_emplace(id(p), u32(done.size()));
                if (is_new) { done.push_back({ p }); todo.push_back(it->second); }
                return it->second;
        }
        void settle(u32 x, int depth)
        {
                if (done[x].depth >= 0) return;
                done[x].depth = depth;
                for (std::vector<u32> now{ x }; !now.empty();) {
                        u32 const c = now.back(); now.pop_back();
                        for (u32 e = done[c].parents; e != none; e = edges[e].next) {
                                Node& n = done[edges[e].parent];
                                if (n.depth >= 0) continue;
                                n.deepest = std::max(n.deepest, done[c].depth + 1);
                                if (n.p.stm != attacker) { if (--n.left != 0) continue; n.depth = n.deepest; } else n.depth = done[c].depth + 1;
                                now.push_back(edges[e].parent);
                        }
                }
        }
        // x to the position c: whether it was settled already
        bool link(u32 x, Pos const& c)
        {
                u32 const k = enter(c);
                if (done[k].depth >= 0) { done[x].deepest = std::max(done[x].deepest, done[k].depth + 1); return true; }
                edges.push_back({ x, done[k].parents }); done[k].parents = u32(edges.size() - 1);
                return false;
        }
        // all: every proven move of the attacker, else one
        void look_at(u32 x, bool all, Thread& t)
        {
                Pos p; { std::lock_guard const l(door); p = done[x].p; }
                auto const cs = children(p); std::vector<int> told_of; for (auto const& c : cs) told_of.push_back(told(c));
                if (p.stm != attacker) {
                        std::lock_guard const l(door);
                        u32 left = 0; int deepest = 0;
                        for (std::size_t i = 0; i < cs.size(); ++i) {
                                if (told_of[i] == -1) { bad = "a move of the defender is not lost: " + fen_of(cs[i]); return; }
                                if (told_of[i] >= 0) { ++leaves; deepest = std::max(deepest, told_of[i] + 1); } else left += !link(x, cs[i]);
                        }
                        done[x].left = left; done[x].deepest = std::max(done[x].deepest, deepest);
                        if (left == 0) settle(x, done[x].deepest);
                        return;
                }
                int best = -1; for (int const d : told_of) if (d >= 0 && (best < 0 || d < best)) best = d;
                if (best >= 0) { std::lock_guard const l(door); ++leaves; settle(x, best + 1); return; }
                std::vector<Pos> won;
                for (int round = 0; round < 3 && won.empty(); ++round) {
                        for (std::size_t i = 0; i < cs.size(); ++i) if (told_of[i] == -2 && proven(cs[i])) won.push_back(cs[i]);
                        if (!won.empty()) break;
                        { std::lock_guard const l(door); ++researched; }
                        t.path.clear();
                        if (round == 0) t.again(p, key(p)); else for (std::size_t i = 0; i < cs.size(); ++i) if (told_of[i] == -2 && t.search(cs[i], key(cs[i]), OO, OO).pn == 0) { won.push_back(cs[i]); break; }
                }
                std::lock_guard const l(door);
                if (won.empty()) { bad = "not proven again: " + fen_of(p); return; }
                if (all) { for (auto const& c : won) if (link(x, c)) { settle(x, done[x].deepest); return; } return; }
                auto const known = std::ranges::find_if(won, [&](Pos const& c) { auto const it = at.find(id(c)); return it != at.end() && done[it->second].depth >= 0; });
                if (link(x, known != won.end() ? *known : won.front())) settle(x, done[at[id(known != won.end() ? *known : won.front())]].depth + 1);
        }
        // the plies to the end along this proof; -1: not shown, and why in bad
        int go(Pos const& root, int T)
        {
                enter(root); done[0].all = false; auto const t0 = std::chrono::steady_clock::now(); double next = 60;
                for (bool all = false;; all = true) {
                        if (all) {
                                std::size_t n = 0;
                                for (u32 x = 0; x < done.size(); ++x) if (done[x].depth < 0 && done[x].p.stm == attacker && !done[x].all) { done[x].all = true; todo.push_back(x); ++n; }
                                if (n == 0) { bad = "a circle"; return -1; }
                        }
                        std::atomic<int> working{ 0 }; std::vector<std::thread> ts;
                        for (int me = 0; me < T; ++me) ts.emplace_back([&, me] {
                                Thread t; t.id = unsigned(me);
                                for (;;) {
                                        u32 x = none; bool every = false;
                                        {
                                                std::lock_guard const l(door);
                                                if (done.size() > room) bad = "more positions than there is room for";
                                                if (!bad.empty() || done[0].depth >= 0 || (todo.empty() && working == 0)) return;
                                                if (!todo.empty()) { x = todo.back(); todo.pop_back(); ++working; every = done[x].all; }
                                                if (me == 0) if (double const s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); s > next) { next *= 1.5; std::printf("   check %6.0f s %zu positions, %zu to look at, %lu searched again\n", s, done.size(), todo.size(), researched); std::fflush(stdout); }
                                        }
                                        if (x == none) { std::this_thread::yield(); continue; }
                                        look_at(x, every, t); --working;
                                }
                        });
                        for (auto& t : ts) t.join();
                        if (!bad.empty()) return -1;
                        if (done[0].depth >= 0) return done[0].depth;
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
        tt = static_cast<Entry*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
        madvise(tt, bytes, MADV_HUGEPAGE);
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
                        if (d < 0) { std::printf("WON by the search, the check failed: %s; %zu positions, %lu searched again\n", w.bad.c_str(), w.done.size(), w.researched); std::fflush(stdout); settled[std::size_t(arg)] = true; continue; }
                        std::printf("PROVEN; walked: %zu positions, %lu leaves in the databases, %lu searched again, at most %d plies, %.0f s\n", w.done.size(), w.leaves, w.researched, d, std::chrono::duration<double>(std::chrono::steady_clock::now() - t2).count()); std::fflush(stdout);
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
