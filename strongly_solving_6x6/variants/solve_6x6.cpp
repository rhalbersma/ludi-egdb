//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// The start position of a draughts game on the 6x6 board, solved by proof-number search above databases of few pieces: a
// weak solution. One program per game (-DEGDB_VARIANT, -DEGDB_WIDTH=6, -DEGDB_HEIGHT=6), see solve_6x6.py, which builds and
// runs them all.
//
//     solve_6x6 build ...                      tbgen's build of one database (tbgen/tbgen.cpp)
//     solve_6x6 solve <store> <pieces>         the value of the start position, above the databases up to so many pieces
//
// First the question whether White wins, then whether Black does: two times no is a draw. The search is on a tree (Allis,
// 1994), so without the problem of graph-history interaction: a position that is already on the path is no win for the
// attacker. A win, and a refutation in which no repetition had a part, holds whatever the path, and is remembered.
// Then the length of a win, by the same search for a win within n plies, n going up by two.

#include <ludi/dctl.hpp> // goals, variants

// the giveaway games that Ludi-dctl has no name for; short, for the tag in the header of a database
namespace ludi::dctl::variants {
inline constexpr auto g_kil = killer | goals::misere;
inline constexpr auto g_fri = frisian | goals::misere;
inline constexpr auto g_poo = pool | goals::misere;
inline constexpr auto g_rus = russian | goals::misere;
inline constexpr auto g_tha = thai | goals::misere;
inline constexpr auto g_cze = czech | goals::misere;
inline constexpr auto g_spa = spanish | goals::misere;
inline constexpr auto g_ita = italian | goals::misere;
} // namespace ludi::dctl::variants

#define main tbgen_main
#include "../../tbgen/tbgen.cpp"
#undef main

#include <unordered_map>

namespace {

constexpr std::uint32_t NEVER = 1u << 30;               // a proof or disproof number: there is none
constexpr int UNBOUNDED = 1 << 18;                      // a win in any number of plies
constexpr std::size_t MAX_NODES = 60'000'000;

struct Node {
        std::uint32_t pn, dn, first = 0;                // the children are nodes first ... first + n - 1, in the order of the moves
        std::uint8_t n = 0;
        bool clean = true;                              // no repetition had a part in its value
};
constexpr Node won() { return { .pn = 0, .dn = NEVER }; }
constexpr Node lost(bool clean = true) { return { .pn = NEVER, .dn = 0, .clean = clean }; }

struct Hash {
        std::size_t operator()(Pos const& p) const
        {
                std::uint64_t h = std::uint64_t(p.stm);
                auto const mix = [&](std::uint64_t x) { h = (h ^ x) * 0x9E3779B97F4A7C15ull; h ^= h >> 32; };
                for (int const s : { 0, 1 }) {
                        std::uint64_t m = 0, k = 0;
                        for (auto const q : p.m[s]) m |= std::uint64_t(1) << q;
                        for (auto const q : p.k[s]) k |= std::uint64_t(1) << q;
                        mix(m); mix(k); mix(std::uint64_t(p.streak.king(s) * 8 + p.streak.moves(s)));
                }
                return h;
        }
};

class Search {
        struct Bound { int win = 1 << 20, no = -1; };   // a win within so many plies; no win within so many
        int pieces, attacker = 0, budget = UNBOUNDED;
        std::vector<Node> t;
        std::unordered_map<Pos, Bound, Hash> known;
        std::vector<Pos> pos;                           // the path
        std::vector<std::uint32_t> path;

        // the side to move has no move
        Node end(Pos const& p) const { return (p.stm == attacker) == GIVEAWAY ? won() : lost(); }
        int left(std::size_t ply) const { return budget == UNBOUNDED ? UNBOUNDED : budget - int(ply); }

        Node leaf(Pos const& p, int within) const
        {
                if ((p.m[p.stm] | p.k[p.stm]).empty()) return end(p);
                if (int(p.occ().size()) <= pieces) {
                        auto const v = probe(p);
                        int const w = p.stm == attacker ? wdl_of(v) : -wdl_of(v);
                        return w == 2 && int(shown_plies(plies(v))) <= within ? won() : lost();
                }
                if (auto const it = known.find(p); it != known.end()) {
                        if (it->second.win <= within) return won();
                        if (it->second.no >= within) return lost();
                }
                if (std::ranges::find(pos, p) != pos.end()) return lost(false);
                auto const n = std::uint32_t(ludi_moves::moves(p).size());
                if (n == 0) return end(p);
                if (within <= 0) return lost();
                return p.stm == attacker ? Node{ .pn = 1, .dn = n } : Node{ .pn = n, .dn = 1 };
        }

        void update(std::uint32_t i, Pos const& p, int within)
        {
                Node& x = t[i];
                bool const any = p.stm == attacker;     // one winning move is enough
                std::uint32_t least = NEVER;
                std::uint64_t sum = 0;
                bool refuted = true, clean = true, clean_choice = false;
                for (Node const& c : std::span(t).subspan(x.first, x.n)) {
                        std::uint32_t const u = any ? c.pn : c.dn, v = any ? c.dn : c.pn;
                        least = std::min(least, u); sum += v;
                        refuted &= v == 0; clean &= c.clean; clean_choice |= u == 0 && c.clean;
                }
                std::uint32_t const total = least == 0 ? NEVER : refuted ? 0 : std::uint32_t(std::min<std::uint64_t>(sum, NEVER - 1));
                if (refuted) least = NEVER;
                x.pn = any ? least : total; x.dn = any ? total : least;
                if (x.pn != 0 && x.dn != 0) return;
                x.clean = x.pn == 0 || (any ? clean : clean_choice);
                if (!x.clean) return;
                Bound& b = known[p];
                if (x.pn == 0) b.win = std::min(b.win, within); else b.no = std::max(b.no, within);
        }

public:
        explicit Search(int n) : pieces(n) { t.reserve(MAX_NODES + 1000); }

        std::size_t nodes() const { return t.size(); }

        void attack(int side) { attacker = side; known.clear(); }

        // does the attacker win from root, within so many plies? 1 yes, 0 no, -1 not found
        int solve(Pos const& root, int within)
        {
                budget = within;
                t.assign(1, Node{ .pn = 1, .dn = 1 });
                while (t[0].pn != 0 && t[0].dn != 0 && t.size() < MAX_NODES) {
                        std::uint32_t i = 0;
                        Pos p = root;
                        pos.assign(1, p); path.assign(1, 0);
                        while (t[i].n != 0) {
                                auto const number = p.stm == attacker ? &Node::pn : &Node::dn;
                                auto const children = std::span(t).subspan(t[i].first, t[i].n);
                                auto const best = std::size_t(std::ranges::min_element(children, {}, number) - children.begin());
                                p = ludi_moves::moves(p)[best].next;
                                i = t[i].first + std::uint32_t(best);
                                pos.push_back(p); path.push_back(i);
                        }
                        auto const ms = ludi_moves::moves(p);
                        if (ms.empty()) t[i] = end(p);
                        else {
                                t[i].first = std::uint32_t(t.size()); t[i].n = std::uint8_t(ms.size());
                                for (auto const& m : ms) t.push_back(leaf(m.next, left(path.size())));
                        }
                        for (std::size_t k = path.size(); k-- > 0;) if (t[path[k]].n != 0) update(path[k], pos[k], left(k));
                }
                return t[0].pn == 0 ? 1 : t[0].dn == 0 ? 0 : -1;
        }
};

int solve_start(char const* store, int pieces)
{
        init_tables(); init_cc();
        g_metric = Metric::dtm; g_granularity = Granularity::material;
        open_store(store, pieces); g_dir = store; g_frozen = true;
        Pos root;
        if (!parse_fen("W:W13,14,15,16,17,18:B1,2,3,4,5,6", root)) return 2;
        Search s(pieces);
        std::array<int, 2> wins{};
        std::array<std::size_t, 2> nodes{};
        for (int const side : { 0, 1 }) { s.attack(side); wins[std::size_t(side)] = s.solve(root, UNBOUNDED); nodes[std::size_t(side)] = s.nodes(); }
        auto const print = [&](std::string const& value) { std::cout << value << " " << nodes[0] << " " << nodes[1] << std::endl; };
        if (wins[0] == 0 && wins[1] == 0) { print("D"); return 0; }
        if (wins[0] < 0 || wins[1] < 0 || wins[0] == wins[1]) { print("?"); return 1; }
        int const winner = wins[0] == 1 ? 0 : 1;
        s.attack(winner);
        // the last ply is the winner's, but in giveaway the loser's: the winner has no move left
        for (int n = (root.stm == winner) != GIVEAWAY ? 1 : 2; n < 200; n += 2) {
                int const x = s.solve(root, n);
                if (x < 0) break;
                if (x == 1) { print((winner == 0 ? "W" : "L") + std::to_string(n)); return 0; }
        }
        print(winner == 0 ? "W?" : "L?");
        return 1;
}

} // namespace

int main(int argc, char** argv)
{
        std::string_view const what = argc > 1 ? argv[1] : "";
        if (what == "build") return tbgen_main(argc, argv);
        if (what == "solve" && argc == 4) return solve_start(argv[2], std::atoi(argv[3]));
        std::cerr << "usage: solve_6x6 build ... | solve <store> <pieces>\n";
        return 2;
}
