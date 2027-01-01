//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// tbgen: two-sided builds of draughts databases, by the method of the Syzygy tablebases for chess: the passes follow
// those of Ronald de Man's generator rtbgen, and share its vocabulary; none of its code is used. Three metrics, with
// the per-material index of thompson86 (src/materials_6x6.hpp). Built once per rules (international draughts, or
// one variant of Ludi-dctl, its rules and its goal (-DEGDB_VARIANT, src/ludi_moves.hpp), and board (see src/board.hpp:
// EGDB_WIDTH, EGDB_HEIGHT), and named as GCC names its cross compilers: <rules>[-<objective>]-<board>-tbgen (CMake:
// international-6x6-tbgen, checkers-giveaway-6x6-tbgen, international-10x10-tbgen, ...); `tbgen board` prints the
// board, the rules and the objective. Below, `tbgen` stands for any of them. The value of a position, for the side to
// move:
//   0          draw
//   2n + 2     win in n plies (n >= 1; giveaway n >= 0, 0: no move)
//   2n + 1     loss in n plies (n >= 0; 0: no move)
// 16 bits during the build; one byte per position and side in memory (the depth index, see to_depth; escape tokens
// beyond, see g_esc). The metric decides which moves end the count (as in thompson86):
//   dtm   none: the count runs to the end of the game
//   dtc   captures and promotions (a conversion into another material)
//   dtz   captures and man moves (the zeroing moves of the K-move rule, see rule_plies)
//   wdl   there is no count: win, draw or loss only, the dtc without its distances (wdl.hpp)
//   wdlk  the same of the dtz: a cursed win and a blessed loss too, under the K-move rule
// After a goal move only the outcome of the position it leads to counts (win in 1 ply, or loss in 1 ply; dtz: in 2K + 1 if
// the rule makes it a draw, see goal_value).
//
// Materials. Two-sided: both sides to move, wins and losses, so only one of each pair of a material and its colour
// mirror is built (the same 82 materials up to 6 pieces as strongly_solving_6x6/materials); a position in the other
// one is looked up as its mirror image. A build keeps the material in memory and writes its two probe files at the end
// (layout A, see "the probe files" below): <dir>/dtm/<name>.dtm, half the plies of every position whose side to move
// has no capture, and <dir>/wdl/<name>.wdl, its outcome. Nothing else is written. The materials a move leads into are
// read from their .dtm files (pass 0 and the exits; a capture position there is the best of its captures). A dtz
// or dtc store has files of its own (see file_kind).
//
// Slices (src/slices.hpp). With slice=N a material of more than N positions a side is cut into parts of about N by the placement of
// its men, each solved, compressed and forgotten before the next: memory for one part and the files. The files hold
// a sub-table per part; the values are the same.
//
// Groups. Captures and promotions (and in dtz man moves, which end the count) are looked up forward in pass 0, in
// finished files: no uncaptures. A dtm or dtc material is one group, with king moves and man moves inside; a dtz
// material is solved one distance at a time (man moves lead to a smaller distance), with king moves inside.
//
// Passes, in the manner of rtbgen: one byte array per group, both sides to move.
//   pass 0      every position looks up its moves out of the group: without a move inside it is decided at once
//               (captures are compulsory); otherwise its fastest win and its slowest loss through an exit are kept
//               (no loss if an exit draws or wins)
//   round n     losses in n: every position won in n - 1 unmoves to its predecessors, and each undecided one whose
//               exits lose by n is checked forward (rtbgen's check_loss): lost iff every move inside leads to a win
//               in fewer than n plies (pass 0 decides positions of any depth: they are a frontier at their level);
//               also every undecided position whose exits lose in n. Then wins in n: every position lost in n - 1
//               unmoves to its undecided predecessors, and every undecided position whose exit wins in n
// Within a round the losses read only wins of earlier rounds, and the wins only losses of earlier rounds, so each
// half can run in parallel (std::for_each, seq or par, over blocks of positions; every writer writes the same value).
// Rule 6: the group's arrays are in RAM; finished materials are read through read-only memory maps of their probe
// files; each probe file is written once, sequentially.
//
// build: g++-14 -std=c++23 -O2 -march=native -I<ludi-dctl>/include -I<ludi-geom>/include -I<ludi-tree>/include -I<xstd-bits>/include -I<xstd-ints>/include
//        -I<xstd-misc>/include -DEGDB_WIDTH=6 -DEGDB_HEIGHT=6 tbgen/tbgen.cpp -lzstd -ltbb -o international-6x6-tbgen
// usage: tbgen build <dir> wp bp wm bm dtm|dtc|dtz|wdl|wdlk [seq|par|threads=N] [bits=8|4] [primary=depth|wdl] [auto|groups|bytes|array] [nostats] [material|tempi|configuration] [mem=MB] [slice=N]
//                                                            gen of one material (the probe files of the materials its
//                                                            moves lead into must exist): its .dtm and .wdl files; the
//                                                            sink by the claim mem=MB (auto: the bytes if rung 0 fits,
//                                                            else group files), or as given; the granularity of the
//                                                            groups (default material; below it man moves are exits)
//        tbver <dir> wp bp wm bm [seq|par|threads=N]        (the program tbver, -DEGDB_TBVER=1) ver of one material's
//                                                            probe files: every position against its moves, the .wdl
//                                                            against the .dtm
//        tbprobe <dir> [FEN...|-]                           (the program tbprobe, -DEGDB_TBPROBE=1) the value of each
//                                                            position and of each of its moves, from a store's probe
//                                                            files (as tbgen probe; -: the FENs on stdin)
//        tbgen board                                        the board and rules of this binary (e.g. "8x8 checkers")
//        tbgen configure n <metric> [granularity]           per stored material with at most n pieces: slots,
//                                                            positions, groups, the largest group, MB needed (rung 0);
//                                                            run once by a database project's configure step (plan:
//                                                            the same, its old name)
//        tbgen check <dir> [<name>]                         the integrity of a material's probe files (name as the
//                                                            store's, np-wp-bp-wm-bm): the tag, the XXH64 at the end and
//                                                            the package's structure. Exit 0 ok, 1 damaged, 77 not built
//                                                            (ctest's SKIP_RETURN_CODE)
//        tbgen checkall <dir> n dtm                         every value of every material of at most n pieces against its successors,
//                                                            and the .wdl against the values
//        tbgen serve <dir> [white black]                    values on request from a store, on stdin and stdout (see serve)
//        tbgen longest <dir> n dtm                          per endgame of at most n pieces the longest win with White to
//                                                            move: plies, positions, a FEN and the best line, tab-separated
//        tbgen cmp86 <dir> <dir_thompson86> n dtm           the same half results (dmW, dmL) as thompson86, for every
//                                                            material of at most n pieces, both colours
//        tbgen probe <dir> [FEN...]                         the value of each position (default: the start position)
//                                                            and of each of its moves, from the probe files
//        wl N [<dir>]                                        breakthrough: win or loss in one bit, of every position with at
//                                                            most N men, in memory and in one look at each (see wl.hpp);
//                                                            with <dir> each is compared with the files there
// <dir>: the store, <data>/<rules>/<board> (see probe_path)

#include "../src/board.hpp"
#include "../src/checkpoint.hpp"
#include "../src/crc32c.hpp"
#include "../src/durable_file.hpp"
#include "../src/huge_pages.hpp"
#define ZSTD_STATIC_LINKING_ONLY
#include <array>
#include <ranges>
#include <span>
#include <mutex>
#include <deque>
#include <zstd.h>

#include "../src/materials_6x6.hpp"
#include "../src/slices.hpp"
#include "../src/ludi_moves.hpp"

#include "../src/positional_file.hpp"

#ifdef _WIN32
#include <io.h>
inline bool stdout_is_terminal() { return ::_isatty(::_fileno(stdout)) != 0; }
#else
#include <unistd.h>
inline bool stdout_is_terminal() { return ::isatty(STDOUT_FILENO) != 0; }
#endif
#include <atomic>
#include <chrono>
#include <format>
#include <cstdio>
#include <execution>
#include <filesystem>
#include <cassert>
#include <fstream>
#include <functional>
#include <random>
#include "../src/repair_vf.hpp"
#include "../src/value_window.hpp"
#include "../syzygy_layouts/tables.hpp"
#include "../syzygy_layouts/package.hpp"
#include <boost/hash2/xxhash.hpp>
#include <map>
#include <optional>
#include <set>
#if __has_include(<oneapi/tbb/global_control.h>)
#include <oneapi/tbb/global_control.h>
#endif
#if __has_include(<flat_set>)
#include <flat_set>
template<class T> using FlatSet = std::flat_set<T>;
#define EGDB_SORTED_UNIQUE std::sorted_unique
#else
#include <boost/container/flat_set.hpp>
template<class T> using FlatSet = boost::container::flat_set<T>;
#define EGDB_SORTED_UNIQUE boost::container::ordered_unique_range
#endif
#include <thread>
#include <tuple>

namespace {

// ---------------------------------------------------------------- the logs: numbers that read at a glance

// a number with thousands separators: 63836439921 -> 63,836,439,921
inline std::string thousands(std::uint64_t n)
{
        std::string const d = std::to_string(n);
        std::string o;
        for (std::size_t i = 0; i < d.size(); ++i) {
                if (i != 0 && (d.size() - i) % 3 == 0) o += ',';
                o += d[i];
        }
        return o;
}

// a duration: 0.2 s, 96.2 s, 2 min 13 s, 1 h 05 min 13 s
std::string duration(double s)
{
        if (s < 59.95) return std::format("{:.1f} s", s);              // below what rounds to 60.0
        auto const t = std::uint64_t(s + 0.5);
        if (t < 3600) return std::format("{} min {:02} s", t / 60, t % 60);
        return std::format("{} h {:02} min {:02} s", t / 3600, t / 60 % 60, t % 60);
}

// ---------------------------------------------------------------- the objective
//
// The same moves, another end of the game: the goal of the variant (EGDB_VARIANT, see ludi_moves.hpp)
//   standard     a side without moves (no pieces included) loses
//   giveaway     a side without moves (no pieces included) wins: a win in 0 plies. The dtm parity turns over: a win
//                  takes an even number of plies and a loss an odd one (WIN_PARITY)
//   breakthrough the first side to promote a man wins at once; a side without moves loses. A king never stands on the
//                  board, so only the materials of men exist, and a promotion is an exit that wins in 1
enum class Objective { standard, giveaway, breakthrough };
constexpr bool has_goal(ludi::dctl::goals g) { return ludi::dctl::contains(GAME.goals, g); }
static_assert(!has_goal(ludi::dctl::goals::misere) || !has_goal(ludi::dctl::goals::first_king), "a goal the builder does not have");
constexpr Objective OBJECTIVE = has_goal(ludi::dctl::goals::misere)     ? Objective::giveaway
                              : has_goal(ludi::dctl::goals::first_king) ? Objective::breakthrough
                                                                        : Objective::standard;
constexpr bool BREAKTHROUGH = OBJECTIVE == Objective::breakthrough, GIVEAWAY = OBJECTIVE == Objective::giveaway;
constexpr int WIN_PARITY = GIVEAWAY ? 0 : 1;                    // the plies of a dtm win, mod 2 (a loss: the other parity)
char const* objective_name() { return BREAKTHROUGH ? "breakthrough" : GIVEAWAY ? "giveaway" : "standard"; }
bool in_objective(Material m) { return !BREAKTHROUGH || (m.wk == 0 && m.bk == 0); }   // the materials the objective has

// ---------------------------------------------------------------- values

constexpr std::uint16_t win(int n) { return std::uint16_t(2 * n + 2); }   // n >= 0 (giveaway: win(0), no move)
constexpr std::uint16_t loss(int n) { return std::uint16_t(2 * n + 1); }
constexpr std::uint16_t win_value(int n) { return win(n); }    // where a local named win (a window) hides win()
constexpr bool is_win(std::uint16_t v) { return v != 0 && (v & 1) == 0; }
constexpr bool is_loss(std::uint16_t v) { return (v & 1) != 0; }
constexpr int plies(std::uint16_t v) { return (v - 1) >> 1; }
// the value of a position whose side to move has no move (no pieces included)
constexpr std::uint16_t no_move_value() { return GIVEAWAY ? win(0) : loss(0); }

// The K-move rule (dtz only), as the 50-move rule of chess: a game is drawn after K moves by each side, 2K plies, by kings
// without a capture, unless the side to move has no moves then. K is the variant's (25 for international draughts, 40 for
// checkers), or EGDB_K (to test the rule on small boards); 0: no such rule. A win in more than 2K plies, counted from a
// capture or a man move, is a draw under the rule, and so is a loss: a cursed win and a blessed loss, as in Syzygy, with
// their exact plies all the same. A move that ends the count takes 1 ply, or 2K + 1 if it leads to one of them.
static_assert(GAME.draws.max_reversible_moves % 2 == 0);
int const RULE_MOVES = [] {
        char const* const e = std::getenv("EGDB_K");
        return e && *e ? std::max(0, std::atoi(e)) : static_cast<int>(GAME.draws.max_reversible_moves) / 2;
}();
// whether a move out of a material ends the count (dtc, dtz): of the other materials a build then needs only the outcomes. Wins
// and losses can take the same number of plies
bool exits_end_count() { return g_metric != Metric::dtm; }

// The limit on an ending of so many kings against a lone king (Frisian draughts: two kings, 7 moves of each side, 14 plies): the
// win has to be there within them, or the game is drawn. That is a rule of one ending, whatever the metric: a win in it in more
// than 13 plies (the 8th move of the winner is its 15th ply; of a dtc or dtz a win in 14 is one with a last capture still to
// come) is a cursed win, and a loss in more than 14 a blessed loss, and so are the wins and losses of the other materials that
// lead to no other. In every material those count from FAR on, beyond any real one, so that the order of the values stays that
// of what a side prefers, and the engine and the files need nothing else. EGDB_K, whatever it is, turns the rule off
constexpr ludi::dctl::endgame LONE_KING = [] {
        auto const& e = GAME.draws.endgames;
        bool const only = e[0].max_moves != 0 && e[1].max_moves == 0 && e[0].min_kings == e[0].num_pieces && e[0].held_by == ludi::dctl::main_diagonal::anyone;
        return only && GAME.draws.max_reversible_moves == 0 ? e[0] : ludi::dctl::endgame{};
}();
constexpr int FAR = 1000;
bool const LONE_KING_RULE = LONE_KING.max_moves != 0 && !(std::getenv("EGDB_K") && *std::getenv("EGDB_K"));
bool in_limited_ending(Material m)
{
        auto const against = [&](int wm, int wk, int bm, int bk) { return wm + bm == 0 && wk == LONE_KING.num_pieces && bk == 1; };
        return LONE_KING_RULE && (against(m.wm, m.wk, m.bm, m.bk) || against(m.bm, m.bk, m.wm, m.wk));
}
// a value of the limited ending, its plies counted, to the one kept, and back
std::uint16_t limited(std::uint16_t v)
{
        int const n = plies(v);
        return v != 0 && n > LONE_KING.max_moves - is_win(v) && n <= FAR ? std::uint16_t(v + 2 * FAR) : v;
}
std::uint16_t counted(std::uint16_t v) { return v != 0 && plies(v) > FAR ? std::uint16_t(v - 2 * FAR) : v; }

// a win in more than this many plies is cursed, and a loss blessed; 0: none
bool only_outcomes() { return g_metric == Metric::wdl || g_metric == Metric::wdlk; }
int rule_plies() { return LONE_KING_RULE ? FAR : man_moves_end_count() ? 2 * RULE_MOVES : 0; }
bool is_late(int n) { int const k = rule_plies(); return k != 0 && n > k; }
// the plies to show: of a cursed win those until it is there
int shown_plies(int n) { return LONE_KING_RULE && n > FAR ? n - FAR : n; }
bool five_outcomes() { return (exits_end_count() && g_metric != Metric::wdl) || LONE_KING_RULE; }

// The outcome of a position, plies counted from 0. For the other side it is the opposite
using Outcome = std::int8_t;
namespace outcome { inline constexpr Outcome lost = -2, blessed = -1, drawn = 0, cursed = 1, won = 2; }
Outcome wdl_of(std::uint16_t v)
{
        if (v == 0) return outcome::drawn;
        bool const late = is_late(plies(v));
        return is_win(v) ? late ? outcome::cursed : outcome::won : late ? outcome::blessed : outcome::lost;
}
char const* outcome_name(Outcome w)
{
        static constexpr std::array names{ "loss", "blessed loss", "draw", "cursed win", "win" };
        return names[std::size_t(w + 2)];
}
// in a file: 0 a draw, 1 a loss, 2 a win (dtm), else (dtc, dtz) a loss, a blessed loss, a draw, a cursed win, a win from 0 to 4
std::uint16_t outcome_code(Outcome w) { return std::uint16_t(five_outcomes() ? w + 2 : w == outcome::drawn ? 0 : w == outcome::lost ? 1 : 2); }
Outcome outcome_of_code(int code) { return Outcome(five_outcomes() ? code - 2 : code == 0 ? outcome::drawn : code == 1 ? outcome::lost : outcome::won); }

// the value of a move that ends the count (dtc, dtz), for the side making it, from the outcome it leads to
std::uint16_t goal_value(Outcome next)
{
        if (next == outcome::drawn) return 0;
        int const n = next == outcome::blessed || next == outcome::cursed ? rule_plies() + 1 : 1;
        return next < 0 ? win(n) : loss(n);
}

// the better of two values for the side to move: the fastest win, else a draw, else the slowest loss
std::uint16_t better(std::uint16_t a, std::uint16_t b)
{
        auto const key = [](std::uint16_t v) { return is_win(v) ? 4096 - plies(v) : v == 0 ? 0 : -4096 + plies(v); };
        return key(a) >= key(b) ? a : b;
}

// ---------------------------------------------------------------- materials and files

// one of each pair of a material and its colour mirror, as in egdb_6x6 and strongly_solving_6x6/materials
// one of each pair of a material and its colour mirror (every material on a board without the colour mirror)
bool stored(Material m) { return !HAS_MIRROR || !(std::tuple(m.bm, m.wm, m.bk, m.wk) < std::tuple(m.wm, m.bm, m.wk, m.bk)); }

// The tree of a store, <dir> = <data>/<rules>/<board> (e.g. data/international/6x6), flat per kind of file; a material
// is named <np>-<wp>-<bp>-<wm>-<bm> (pieces, white pieces, black pieces, white men, black men, two digits each):
//   dtm/<name>.dtm               the probe file of the dtm (see "the probe files" below): the result, read by the search,
//                                by the gens of the materials that lead into it and by ver
//   wdl/<name>.wdl               the probe file of the outcome, from the same values
//   log/gen/<name>.log, .stats   the gen job's log (the Snakefile's) and with the option stats the stats file
//   log/ver/<name>.log, .ok      the ver job's log, and its marker once the probe files passed
// Nothing else: a build keeps the material in memory and writes its two probe files at the end.
std::string probe_name(Material m) { return std::format("{:02}-{:02}-{:02}-{:02}-{:02}", m.pieces(), m.wp(), m.bp(), m.wm, m.bm); }
// a dtz store has names of its own, so that both can be in one directory: dtz/<name>.dtz, wdlk/<name>.wdlk (the outcome under
// the K-move rule) and depk/<name>.depk, and its logs in log/gen-dtz and log/ver-dtz. So has a dtc store: dtc, wdlc and depc. A wdl
// store has no depths: its wdl/<name>.wdl is the very file of a dtm store, and its dependency file is depw/<name>.depw
enum FileKind { DEP, DEPTH, WDL };
char const* file_kind(int k)
{
        static constexpr std::array<std::array<char const*, 3>, 5> names{ { { "dep", "dtm", "wdl" }, { "depc", "dtc", "wdlc" }, { "depk", "dtz", "wdlk" }, { "depw", "", "wdl" }, { "depk", "", "wdlk" } } };
        return names[std::size_t(g_metric)][std::size_t(k)];
}
// of the directories of a store's logs and checkpoints
std::string store_suffix() { return g_metric == Metric::dtm ? "" : std::string("-") + metric_name(); }
std::string probe_path(std::string const& dir, Material m, int kind) { return dir + "/" + file_kind(kind) + "/" + probe_name(m) + "." + file_kind(kind); }

// A material that is its own colour mirror (the same men and the same kings on both sides) holds every position twice:
// with Black to move it is the mirror image with White to move. Such a material is one-sided: one table while it is
// built and one sub-table per probe file. Whoever meets it with Black to move mirrors the position first
// (build_pos). EGDB_TWO_SIDED keeps both sides, as before.
bool const g_two_sided = std::getenv("EGDB_TWO_SIDED") != nullptr;
bool one_sided(Material m) { return HAS_MIRROR && !g_two_sided && m.wm == m.bm && m.wk == m.bk; }
int sides(Material m) { return one_sided(m) ? 1 : 2; }
slices::Part whole_of(Material m) { return { .mi = &mat_index(m), .one = one_sided(m) }; }

std::string g_dir;
Material g_current{ -1, -1, -1, -1 };
DepthSink<std::uint16_t>* g_sink = nullptr;             // the material being built: its values (src/materials_6x6.hpp)

// Depths beyond one byte (escape tokens): the 8-bit sink holds a depth index d per position (1 + plies, 0 a draw). d
// below E is its own byte; else the byte is the token E + k with one extra byte x, and d = E + 240 k + x. E is 241
// (EGDB_DIRECT=k forces a smaller one, to test the tokens on small builds), so 15 tokens reach d = 3840.
constexpr int ZRANGE = 240;
int const g_esc = std::getenv("EGDB_DIRECT") ? std::clamp(std::atoi(std::getenv("EGDB_DIRECT")), 1, 255) : 241;
int max_depth_index(int esc) { return esc + ZRANGE * (255 - esc) + ZRANGE - 1; }

// at most n threads for std::execution::par, while it lives: a setting of TBB, which GCC's standard library runs on; the
// others have no such setting
struct ThreadLimit {
#if __has_include(<oneapi/tbb/global_control.h>)
        oneapi::tbb::global_control control;
        explicit ThreadLimit(int n) : control(oneapi::tbb::global_control::max_allowed_parallelism, std::size_t(n)) {}
#else
        explicit ThreadLimit(int) {}
#endif
};
int g_threads = 1;                                              // the threads of this run
bool g_frozen = false;                                          // during the passes of a build: the probe files are only read
// The dependency files (dep/<name>.dep: the depth of every position, the capture positions and the draws too; depk/<name>.depk of a
// dtz: the outcome of every position, for every move out of a material ends the count there), for build, tbver and plan of a dtm unless EGDB_DEP=0, of the others with EGDB_DEP=1: a gen reads the dependency files of the materials its moves
// lead into, and nothing else (a lookup is one read, never a capture search), and writes its own beside the final .dtm and .wdl; ver checks the dependency file against
// the moves and the final files against the dependency file. They are intermediate: the Snakefile removes one once every job
// that reads it is done. The other commands (probe, checkall, dep) read the final files
bool g_dep = false;
bool g_exits_in_final = false;                                 // a build without dependency files looks the outcomes of its exits up in the .wdl files (open_inputs)
// by default of a dtm only: where the exits need just an outcome, the .wdl files give it, so nothing is written for it
bool dep_from_env() { char const* const e = std::getenv("EGDB_DEP"); return e ? *e != '0' : g_metric == Metric::dtm; }

Material canonical(Material m) { return stored(m) ? m : mirror_of(m); }

// the stored materials that one move can lead into
std::vector<Material> successors_of(Material c)
{
        std::vector<Material> out;
        for (Material const m : successor_materials(c)) {
                if (!in_objective(m)) continue;                                 // breakthrough: a promotion ends the game
                Material const k = canonical(m);
                if (k != c && std::ranges::find(out, k) == out.end()) out.push_back(k);
        }
        return out;
}

// a position as its material is stored: its mirror image in a material that is not stored, and when a one-sided material is met with Black to move
Pos build_pos(Pos const& p)
{
        Material const m = material_of(p);
        return !stored(m) || (p.stm == 1 && one_sided(m)) ? mirror(p) : p;
}

// in a one-sided material: the White-to-move index of the position that has index i with Black to move
std::uint64_t mirror_index(MatIndex const& mi, std::uint64_t i)
{
        Pos p;
        mi.pos(i, 1, p);
        return mi.index(mirror(p));
}

// no capture on the board, whoever is to move
bool quiet_for_both(Pos p)
{
        bool const captures = ludi_moves::has_capture(p);
        p.stm = 1 - p.stm;
        return !captures && !ludi_moves::has_capture(p);
}

// The depth index d of a value (the build works in plies: 2n + 2 a win, 2n + 1 a loss), 0 a draw:
//   dtm        1 + n for a win or a loss in n plies. A dtm win always takes an odd number of plies and a loss an even number
//              (giveaway: the other way round, WIN_PARITY), so d carries its class
//   dtc, dtz   the value itself: wins and losses can take the same number of plies
// d below E is one byte; above, an escape token and an extra byte (see g_esc).
int to_depth(std::uint16_t v)
{
        if (v == 0 || g_metric != Metric::dtm) return v;
        if ((plies(v) % 2 == WIN_PARITY) != is_win(v)) { std::cerr << "dtm: a win or a loss of the wrong parity of plies (the objective's)" << std::endl; std::exit(1); }
        return 1 + plies(v);
}

std::uint16_t from_depth(int d)
{
        if (d == 0 || g_metric != Metric::dtm) return std::uint16_t(d);
        return (d - 1) % 2 == WIN_PARITY ? win(d - 1) : loss(d - 1);
}

// The code of a win or a loss in a .dtm or .dtz file. Wins and losses share the codes, as the outcome, read first, tells them
// apart. Of the dtm half the plies, rounded down: their parity is that of the outcome. Of the dtz the plies, or for a cursed
// win and a blessed loss those beyond 2K + 1, the fewest they can have
int depth_code(int d)
{
        if (g_metric == Metric::dtm) return (d - 1 - (is_late(d - 1) ? rule_plies() : 0)) >> 1;
        int const n = plies(std::uint16_t(d));
        return is_late(n) ? n - (rule_plies() + 1) : n;
}
int depth_of_code(int code, Outcome w)
{
        if (g_metric == Metric::dtm) return 1 + 2 * code + (w > 0 ? WIN_PARITY : 1 - WIN_PARITY) + (w == outcome::cursed || w == outcome::blessed ? rule_plies() : 0);
        int const n = w == outcome::cursed || w == outcome::blessed ? code + rule_plies() + 1 : code;
        return w > 0 ? win(n) : loss(n);
}

// The scratch files of a build: in EGDB_SCRATCH, else in the store
std::string scratch_dir() { char const* const e = std::getenv("EGDB_SCRATCH"); return e ? e : g_dir; }

// What the engine of signed bytes knows of a solved group besides its cells
using Counts = std::map<std::uint16_t, std::int64_t>;           // positions per value (win, loss), by their plies
values::Ranks ranks_of_metric() { return { g_metric == Metric::dtm, WIN_PARITY }; }
struct SolvedValues {
        using Windows = values::Windows<block_size>;
        values::Window window;
        values::Ranks ranks = ranks_of_metric();
        Windows windows;
        std::array<Counts, 2> counts;                           // per table

        explicit SolvedValues(std::string dir) : windows(std::move(dir)) {}

        // the depth indices (to_depth) of the positions lo, lo + 1, ... of table k with these cells
        void depths(int k, std::uint64_t n_blocks, values::Code const* cells, std::uint64_t lo, std::span<std::uint16_t> out) const
        {
                // the last window's from the bytes; those of the windows before it from the scratch file
                // (the next rank is 2 depth indices up: 2 plies of the dtm, a ply of the dtz, whose indices tell wins from losses)
                int const w = to_depth(win(ranks.win_plies(window.first()))), l = to_depth(loss(ranks.loss_plies(window.first())));
                std::transform(std::execution::unseq, cells + lo, cells + lo + out.size(), out.begin(), [=](values::Code c) {
                        int const win = w + 2 * (values::fastest - c), loss = l + 2 * (values::fastest + c);
                        return std::uint16_t(values::is_win(c) ? win : values::is_loss(c) ? loss : 0);
                });
                if (windows.left() == 0) return;
                for (std::uint64_t at = lo, end = lo + out.size(); at < end;) {
                        std::uint64_t const block = at / block_size, first = block * block_size, to = std::min(end, first + block_size);
                        auto const part = std::span(cells + at, to - at);
                        if (std::ranges::any_of(part, [&](values::Code c) { return window.finished(c); }))
                                windows.for_each_left(std::uint64_t(k) * n_blocks + block, [&](int n, std::span<values::Code const> b) {
                                        values::Window const then = window.at(n);
                                        for (std::uint64_t q = at; q < to; ++q)
                                                if (int const c = b[q - first]; c != 0)
                                                        out[q - lo] = std::uint16_t(to_depth(c > 0 ? win(ranks.win_plies(then.rank(c))) : loss(ranks.loss_plies(then.rank(c)))));
                                });
                        at = to;
                }
        }
        template<class Archive>
        void state(Archive& a)
        {
                a(window);
                windows.state(a);
                struct Count { std::int64_t value, n; };
                for (Counts& c : counts) {
                        std::vector<Count> v;
                        for (auto const& [d, n] : c) v.emplace_back(d, n);
                        a(v);
                        c.clear();
                        for (Count const& x : v) c.emplace_hint(c.end(), std::uint16_t(x.value), x.n);
                }
        }
};

// The 8-bit sink: the material's values as depth indices, a byte per slot and side to move (the White-to-move side only
// for a one-sided material), held in anonymous memory for the whole build (zero pages until touched); a depth beyond the
// direct range is an escape token and an extra byte, the extra byte in a second plane of the same shape (its pages
// touched only where there are escapes). At the end the probe files are written from it; ver fills one from a probe file.
// Concurrent writers and readers, no lock: each byte is a std::atomic_ref, and the token is stored with release after
// its extra byte and loaded with acquire before it, so a reader that sees a token also sees its extra byte.
class ByteSink final : public DepthSink<std::uint16_t>
{
        slices::Part part_;
        AnonymousMemory mem_[2], extra_mem_[2];
        std::uint8_t* map_[2]{};                                // the depth index, or an escape token
        std::uint8_t* extra_[2]{};                              // the extra byte of an escape token
        std::size_t size_ = 0;
        std::atomic<bool> beyond_{ false }, escapes_{ false };  // escapes_: of put_slot
        bool in_file_order_ = false;                            // a slice after to_file_order()
        bool one_ = false;                                      // a one-sided material: the White-to-move side only
        std::unique_ptr<SolvedValues const> solved_;            // set: map_ holds the engine's signed bytes (solved())

        static std::uint8_t* plane(AnonymousMemory& m, std::size_t n, AnonymousOptions opt)
        {
                auto p = AnonymousMemory::allocate(n, opt);
                if (!p) { std::cerr << "bytes sink: " << p.error() << std::endl; std::exit(1); }
                m = std::move(*p);
                return m.data();
        }

        std::uint16_t value(int side, std::uint64_t i) const
        {
                if (one_ && side == 1) return value(0, mirror_index(*part_.mi, i));
                if (solved_) { std::uint16_t d; depths(side, i, std::span(&d, 1)); return from_depth(d); }
                return from_depth(depth(side, i));
        }
        std::uint16_t depth(int side, std::uint64_t i) const
        {
                std::uint8_t const b = std::atomic_ref<std::uint8_t>(map_[side][i]).load(std::memory_order_acquire);
                if (b < g_esc) return b;
                return std::uint16_t(g_esc + ZRANGE * (b - g_esc) + std::atomic_ref<std::uint8_t>(extra_[side][i]).load(std::memory_order_relaxed));
        }

public:
        explicit ByteSink(slices::Part const& part) : part_(part), size_(part.size()), one_(part.one)
        {
                for (int side = 0; side < (one_ ? 1 : 2); ++side) {
                        map_[side] = plane(mem_[side], size_, { .pages = PageHint::huge });   // marked at random
                        extra_[side] = plane(extra_mem_[side], size_, { .noreserve = true });     // rarely touched: no swap reserved for it
                }
        }
        void begin_group(std::size_t, Group const&) override {}
        void end_group() override {}
        // the planes as the engine's byte cells, when a cell's index is its slot: the whole material one group, and a plane
        // per table (one table: a one-sided material solved in one; two: both sides stored). The engine then finalises each
        // cell in place (put_slot over the cell it has just read)
        std::array<std::uint8_t*, 2> lend(Group const& g, int tables) const
        {
                if (!g.all || g.P != size_ || tables != (one_ ? 1 : 2)) return {};
                return { map_[0], map_[1] };
        }
        // the material is solved: the lent cells stay as they are, and v says how to read them
        void solved(std::unique_ptr<SolvedValues const> v) { solved_ = std::move(v); }
        SolvedValues const* solved() const { return solved_.get(); }
        // the values of a solved material, for a checkpoint
        template<class Archive>
        void state(Archive& a)
        {
                bool extra = !Archive::loading && tokens() != 0, is_solved = solved_ != nullptr;
                a(extra, is_solved);
                if (is_solved) {
                        if constexpr (Archive::loading) { auto v = std::make_unique<SolvedValues>(scratch_dir()); v->state(a); solved_ = std::move(v); }
                        else const_cast<SolvedValues&>(*solved_).state(a);
                }
                for (int side = 0; side < (one_ ? 1 : 2); ++side) {
                        a.bulk(std::as_writable_bytes(std::span(map_[side], size_)));
                        if (extra) a.bulk(std::as_writable_bytes(std::span(extra_[side], size_)));
                }
        }
        void put_slot(int side, std::uint64_t i, std::uint16_t v)
        {
                if (one_ && side == 1) return;                  // a loop that still solves both sides: the same values again
                int const d = to_depth(v);
                std::uint8_t b = std::uint8_t(d);
                if (d >= g_esc) {                                               // an escape token and its extra byte
                        if (d > max_depth_index(g_esc)) { beyond_.store(true, std::memory_order_relaxed); return; }
                        b = std::uint8_t(g_esc + (d - g_esc) / ZRANGE);
                        if (!escapes_.load(std::memory_order_relaxed)) escapes_.store(true, std::memory_order_relaxed);
                        std::atomic_ref<std::uint8_t>(extra_[side][i]).store(std::uint8_t((d - g_esc) % ZRANGE), std::memory_order_relaxed);
                }
                std::atomic_ref<std::uint8_t>(map_[side][i]).store(b, std::memory_order_release);
        }
        void put(int side, std::uint64_t, Pos const& p, std::uint16_t v) override
        {
                put_slot(one_ ? 0 : side, part_.cell(one_ && side == 1 ? mirror(p) : p), v);
        }
        void put_block(int side, Group const& g, std::uint64_t lo, std::span<std::uint16_t const> values) override
        {
                if (one_ && side == 1 && g.twin < 0) return;            // the group's own White-to-move values again, mirrored; else its twin's (pair_twins)
                if (part_.slices) {
                        part_.for_each_cell(g, side, lo, lo + values.size(), [&](std::uint64_t slot, std::uint64_t q) { if (std::uint16_t const v = values[q - lo]; v != 0) put_slot(one_ ? 0 : side, slot, v); });
                        return;
                }
                if (one_ && side == 1) return DepthSink::put_block(side, g, lo, values);
                if (!g.all && dual_side(side)) return DepthSink::put_block(side, g, lo, values);
                g.for_each_run(lo, lo + values.size(), [&](std::uint64_t q, std::uint64_t slot, std::uint64_t n) {
                        for (std::uint64_t j = 0; j < n; ++j)
                                if (std::uint16_t const v = values[q - lo + j]; v != 0) put_slot(side, slot + j, v);
                });
        }
        std::uint16_t read(int side, Pos const& p) const override
        {
                if (part_.slices && one_ && side == 1) return value(0, part_.cell(mirror(p)));
                return value(side, part_.cell(p));
        }
        std::uint16_t at(int side, std::uint64_t slot) const override { return value(side, slot); }
        // the depth indices of the slots lo, lo + 1, ... of a stored side to move, after the last group
        void depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const
        {
                assert(!part_.slices || side == 1 || in_file_order_);
                held_depths(side, lo, out);
        }
        // a slice that is solved, and has been copied for the later ones: its cells with White to move from the held order to the file's, a placement of the men at a time
        template<class ExecutionPolicy>
        void to_file_order(ExecutionPolicy const& policy)
        {
                in_file_order_ = true;
                std::uint64_t const kings = part_.mi->kings();
                bool const together = kings >= 64 * block_size;         // one after another, each on all the threads; else side by side
                auto const turn = [&](std::uint8_t* const plane, std::uint64_t first, std::vector<std::uint8_t>& to, auto const& on) {
                        to.resize(kings);
                        for_blocks(on, kings, [&](std::uint64_t a, std::uint64_t b) {
                                part_.slices->for_each_held(part_.slice, first + a, first + b, [&](std::uint64_t i, std::uint64_t held) { to[i - first] = plane[held]; });
                        });
                        for_blocks(on, kings, [&](std::uint64_t a, std::uint64_t b) { std::copy(to.data() + a, to.data() + b, plane + first + a); });
                };
                for (std::uint8_t* const plane : { map_[0], escapes_.load() ? extra_[0] : nullptr }) {
                        if (!plane) continue;
                        std::uint64_t const configurations = size_ / kings;
                        if (together) { std::vector<std::uint8_t> to; for (std::uint64_t u = 0; u < configurations; ++u) turn(plane, u * kings, to, policy); }
                        else {
                                auto const all = std::views::iota(std::uint64_t(0), configurations);
                                std::for_each(policy, all.begin(), all.end(), [&](std::uint64_t u) { thread_local std::vector<std::uint8_t> to; turn(plane, u * kings, to, std::execution::seq); });
                        }
                }
        }
        // the same in the order of the cells
        void held_depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const
        {
                if (solved_) return solved_->depths(side, num_blocks(size_), reinterpret_cast<values::Code const*>(map_[side]), lo, out);
                std::span const cells(map_[side] + lo, out.size());
                std::ranges::copy(cells, out.begin());
                if (std::ranges::max(cells) >= g_esc)
                        for (std::size_t j = 0; j < out.size(); ++j)
                                if (cells[j] >= g_esc) out[j] = std::uint16_t(g_esc + ZRANGE * (cells[j] - g_esc) + extra_[side][lo + j]);
        }
        bool beyond() const { return beyond_.load(); }
        // the slots that hold an escape token (after the writers have finished)
        std::uint64_t tokens() const
        {
                if (solved_) return 0;
                std::uint64_t n = 0;
                for (auto const* m : map_) if (m) n += std::uint64_t(std::count_if(std::execution::par, m, m + size_, [](std::uint8_t b) { return b >= g_esc; }));
                return n;
        }
};

std::uint16_t probe_file_value(Pos const& p0, Pos const& p, Material m);        // the probe files (below)
Outcome probe_file_wdl(Pos const& p0);
std::uint16_t move_value_of_outcome(Pos const& p, Move const& mv, Outcome w);
bool g_inputs_in_memory = false;                                // every input decoded in memory (flatten_inputs)

// The sub-tables of a file for one side to move: one, or of a material cut into slices (src/slices.hpp) one per slice
struct SideTables {
        std::vector<sl::Table const*> table;
        MatIndex const* index = nullptr;
        slices::Slices const* slices = nullptr;
        int stm = 0;

        explicit operator bool() const { return !table.empty(); }
        int code(Pos const& p) const
        {
                slices::Slot const at = slices ? slices->slot(p) : slices::Slot{ 0, index->index(p) };
                sl::Table const& T = *table[at.slice];
                return int(T.fn(T, at.index));
        }
};

// Where the values of a finished material are, for the exits of the one being built: in its dependency file, mapped, the
// depth index of every slot, which tells a win, a draw or a loss too, or of a dtz the outcome of every slot, in one read. A direct table by the numbers of pieces, for a material and for its
// mirror (Inputs)
struct Input {
        std::array<SideTables, 2> const* sliced = nullptr;      // cut into slices: their sub-tables
        MatIndex const* index = nullptr;
        std::array<sl::Table const*, 2> side{};                 // per side to move of the stored material
        bool mirrored = false;                                  // the stored material is the mirror
        bool one = false;                                       // one-sided: with Black to move the mirror image is stored
};
class Inputs {
        std::size_t radix_ = 0;
        std::vector<Input> table_;
        std::size_t key(Material m) const
        {
                return ((std::size_t(m.wm) * radix_ + std::size_t(m.wk)) * radix_ + std::size_t(m.bm)) * radix_ + std::size_t(m.bk);
        }

public:
        void open(Material c);
        void close() { *this = Inputs(); }
        Input const* find(Material m) const
        {
                if (table_.empty()) return nullptr;
                Input const& in = table_[key(m)];
                return in.index ? &in : nullptr;
        }
} g_inputs;

int input_code(Input const& in, Pos const& p0)
{
        Pos const p = in.mirrored || (in.one && p0.stm == 1) ? mirror(p0) : p0;
        if (in.sliced) return (*in.sliced)[std::size_t(p.stm)].code(p);
        sl::Table const& T = *in.side[std::size_t(p.stm)];
        return int(T.fn(T, in.index->index(p)));
}

// the value of a position for the side to move: the material being built from its sink, a finished one from its .dtm file (in a
// build of a dtz with the dependency files only the outcome of a finished one is there, see probe_wdl)
std::uint16_t probe(Pos const& p0)
{
        if ((p0.m[p0.stm] | p0.k[p0.stm]).empty()) return no_move_value();             // no pieces, no move
        if (Input const* const in = g_inputs.find(material_of(p0))) {
                if (exits_end_count()) { std::cerr << "a depth asked of a dependency file of outcomes: " << fen_of(p0) << std::endl; std::abort(); }
                return from_depth(input_code(*in, p0));
        }
        Pos const p = build_pos(p0);
        Material const m = material_of(p);
        if (m == g_current) return g_sink->read(p.stm, p);
        return probe_file_value(p0, p, m);
}

// the outcome of a position for the side to move
Outcome probe_wdl(Pos const& p0)
{
        if (exits_end_count() && !(p0.m[p0.stm] | p0.k[p0.stm]).empty()) {
                Material const m = material_of(p0);
                if (Input const* const in = g_inputs.find(m)) return outcome_of_code(input_code(*in, p0));
                if (g_exits_in_final && canonical(m) != g_current) return probe_file_wdl(p0);
        }
        return wdl_of(probe(p0));
}

// the objective's end of the game by a move: breakthrough's promotion wins for the side making it
bool wins_at_once(Pos const& p, Move const& mv) { return BREAKTHROUGH && is_promotion(p, mv); }

// the outcome of the position a move leads to, for its side to move
Outcome next_wdl(Pos const& p, Move const& mv) { return wins_at_once(p, mv) ? outcome::lost : probe_wdl(mv.next); }

// the value of a move that does not end the count, for the side making it, from that of the position it leads to: a ply more
std::uint16_t moved(Pos const& p, Move const& mv, std::uint16_t v)
{
        if (v == 0) return 0;
        bool const limit = LONE_KING_RULE && in_limited_ending(material_of(p));
        if (limit && in_limited_ending(material_of(mv.next))) v = counted(v);
        std::uint16_t const x = is_loss(v) ? win(plies(v) + 1) : loss(plies(v) + 1);
        return limit ? limited(x) : x;
}

// the value of a move for the side making it: after a goal move only the outcome counts
std::uint16_t move_value(Pos const& p, Move const& mv)
{
        if (wins_at_once(p, mv)) return win(1);
        if (goal_move(p, mv)) return goal_value(probe_wdl(mv.next));
        std::uint16_t const v = probe(mv.next);
        return moved(p, mv, v);
}

// the value recomputed from the successors (for the checks)
std::uint16_t value_from_successors(Pos const& p)
{
        std::uint16_t best = no_move_value();
        bool first = true;
        ludi_moves::for_each_move(p, [&](Move const& mv) {
                std::uint16_t const x = move_value(p, mv);
                best = first ? x : better(best, x);
                first = false;
                return true;
        });
        return best;
}

// ---------------------------------------------------------------- one group in rtbgen's sweeps (DTM, one window)
//
// rtbgen's iteration (Ronald de Man's DTZ50 generator) carried over to DTM: one byte per position in each colour
// (table_w, table_b), one sweep per ply over one colour (white at even plies, black at odd), the loss depth computed
// from the successors' codes, and rtbgen's tbl dispatch on the code. The codes are rtbgenp's (his generator with pawns;
// our men are his pawns), his values and order, and his names but for his PAWN_WIN and PAWN_DRAW: here any move out of
// the group can win or draw, a promotion as well as a man move, hence EXIT_WIN and EXIT_DRAW. Wins from the bottom up,
// losses from the top down:
//   CAPT_WIN    1           (not used: a capture win has a depth here, a WIN_IN_ONE + k)
//   EXIT_WIN    2           a move out of the group wins and moves inside remain: a provisional win, its depth in
//                           the snapshot (below); a faster win replaces it
//   WIN_IN_ONE + k          a win in 2k + 1 plies (3 ... 125: 245 plies)
//   MATE - k                a loss in 2k plies (249 ... 126: 246 plies; MATE: no moves)
//   CAPT_DRAW   0xfa        decided in pass 0 as a draw (all its moves leave the group)
//   EXIT_DRAW   0xfb        undecided, cannot lose: a move out of the group draws
//   CAPT_CLOSS  0xfc        (not used: no 50-move rule)
//   CHANGED     0xfd        a loss candidate
//   UNKNOWN     0xfe        undecided; a draw at the end
//   BROKEN      0xff        (not used: the index has no broken slots)
// In DTM a win and a loss of the same ply never coexist (wins are odd, losses even), so a code covers two plies, and
// the two classes grow toward each other in step: 245 plies of window. rtbgen's LOSS_IN_ONE (0xf8, a loss in 1) has
// no DTM counterpart: 0xf8 is MATE - 1, a loss in 2.
//
// Ply p sweeps colour p mod 2, and each of its cells is read once:
//   CHANGED          rtbgen's check_loss: every move inside to an opened win (one of at most p - 1 plies); the depth e
//                    is 1 + the slowest of them, or the slowest losing exit. A loss in time (e <= p) marks its
//                    predecessors won in e + 1 at once (rtbgen's RETRO(mark_wins)); a deeper one (a slow losing exit)
//                    waits for its own ply, as the losses of pass 0 do
//   a loss of the sweep's even depth (p or p - 1), written by pass 0 or by an early check: its predecessors won
//                    (rtbgen's tbl[MATE] = 3 and mark_win_in_1, at any depth)
//   a win of the sweep's odd depth (p or p - 1): its predecessors UNKNOWN -> CHANGED (rtbgen's mark_changed); and a
//                    EXIT_WIN of that depth becomes a WIN_IN_ONE + k (it is final now) and does the same
// So every loss marks its predecessors exactly once, at its ply, and a win written then is final: a faster one comes
// from a shallower loss, marked at an earlier ply. The win marking writes only over UNKNOWN, CHANGED, EXIT_DRAW and
// EXIT_WIN; no win is ever replaced. That is what makes the unmoves safe without a test of compulsory capture: a
// position with a capture (decided in pass 0) can turn up as a predecessor, but it holds a decided code. A check
// never needs an EXIT_WIN's depth: an EXIT_WIN still in the table is no opened win yet (its own sweep, earlier, would
// have made it a WIN).
//
// The snapshot: pass 0 writes the depths of its EXIT_WINs per colour and per block of the sweeps (one byte per
// position, zstd), with a mask of the depths in each block; the sweep of a colour expands only the blocks with a
// EXIT_WIN of its depth, in step with its own blocks. The sweeps end past the deepest value written.
namespace rtb {
constexpr std::uint8_t ILLEGAL = 0, CAPT_WIN = 1, EXIT_WIN = 2, WIN_IN_ONE = 3, LOSS_IN_ONE = 0xf8, MATE = 0xf9,
                       CAPT_DRAW = 0xfa, EXIT_DRAW = 0xfb, CAPT_CLOSS = 0xfc, CHANGED = 0xfd, UNKNOWN = 0xfe, BROKEN = 0xff;
// the depth codes: in DTM one code per two plies (wins odd, losses even); in DTZ and DTC one per ply and class (no
// parity: rtbgen's DTZ layout, a win in d is WIN_IN_ONE + d - 1, a loss in d is MATE - d)
struct DepthCodes {
        bool dtm;
        int max_win, max_loss;
        bool won(std::uint8_t c) const { return c >= WIN_IN_ONE && c <= win_code(max_win); }
        bool lost(std::uint8_t c) const { return c >= loss_code(max_loss) && c <= MATE; }
        int win_depth(std::uint8_t c) const { return dtm ? 2 * (c - WIN_IN_ONE) + 1 : c - WIN_IN_ONE + 1; }
        int loss_depth(std::uint8_t c) const { return dtm ? 2 * (MATE - c) : MATE - c; }
        std::uint8_t win_code(int d) const { return std::uint8_t(dtm ? WIN_IN_ONE + (d - 1) / 2 : WIN_IN_ONE + d - 1); }
        std::uint8_t loss_code(int d) const { return std::uint8_t(dtm ? MATE - d / 2 : MATE - d); }
};
constexpr DepthCodes dtm_codes{ true, 245, 246 }, dtz_codes{ false, 123, 122 };  // DTM: 125 / 126; DTZ: 125 / 127
// The gen log's passes (see the engine's sweeps): aligned columns, thousands separators (thousands, above), each line
// flushed when written so that `tail -f` follows a build
inline std::string date_time()          // UTC
{
        return std::format("{:%F %T}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
}

class PassLog
{
        int tables_;
        bool on_;                       // off: the counts only (a small group)
        std::uint64_t decided_ = 0, capture_draws_ = 0;
        static void put(std::string const& line) { std::fputs(line.c_str(), stdout); std::fputc('\n', stdout); std::fflush(stdout); }
        static std::string line(std::string const& pass, int stm, char dir, std::string const& plies, std::uint64_t scanned, std::uint64_t losses, std::uint64_t wins, double s)
        {
                char buf[256];
                std::snprintf(buf, sizeof buf, "%s %5s %4s %4c %7s %15s %15s %15s %10.3f %13s", date_time().c_str(), pass.c_str(), stm ? "B" : "W", dir, plies.c_str(),
                              thousands(scanned).c_str(), thousands(losses).c_str(), thousands(wins).c_str(), s, thousands(std::uint64_t(double(scanned) / std::max(s, 1e-6))).c_str());
                return buf;
        }
public:
        explicit PassLog(int tables, bool on = true) : tables_(tables), on_(on)
        {
                if (!on_) return;
                char buf[256];
                std::snprintf(buf, sizeof buf, "%-19s %5s %4s %4s %7s %15s %15s %15s %10s %13s", "date     time (UTC)", "pass", "stm", "dir", "plies", "scanned", "losses", "wins", "s", "pos/s");
                put(buf);
        }
        void pass0(int stm, std::uint64_t scanned, std::uint64_t losses, std::uint64_t wins, std::uint64_t draws, double s)
        {
                decided_ += losses + wins + draws; capture_draws_ += draws;
                if (on_) put(line("0", stm, 'F', "exits", scanned, losses, wins, s) + "  (" + thousands(draws) + " capture draws)");
        }
        // every sweep, those that decide nothing too; plies: the depths it decides (losses of the side to move / wins of the
        // other side), N/A for the closing sweeps (beyond the deepest value: nothing left to decide)
        void sweep(int pass, int stm, bool forward, std::string const& plies, std::uint64_t scanned, std::uint64_t losses, std::uint64_t wins, double s)
        {
                decided_ += losses + wins;
                if (on_) put(line(std::to_string(pass), stm, forward ? 'F' : 'R', plies, scanned, losses, wins, s));
        }
        // passes: pass 0 and the sweeps; closing: the sweeps among them that only confirm nothing is left; deepest: the
        // deepest value in plies (-1: no depths)
        void done(int passes, int closing, int deepest, std::uint64_t positions, double s)
        {
                if (!on_) return;
                std::uint64_t const draws = positions - decided_ + capture_draws_;
                put(date_time() + " done: " + std::to_string(passes) + " passes (pass 0 and " + std::to_string(passes - 1) + " sweeps, the last " + std::to_string(closing)
                    + " closing)" + (deepest >= 0 ? ", deepest value " + std::to_string(deepest) + " plies" : std::string()) + ", " + thousands(positions) + " positions ("
                    + std::to_string(tables_) + (tables_ == 1 ? " table" : " tables") + "), " + thousands(decided_ - capture_draws_) + " won or lost, " + thousands(draws)
                    + " drawn (" + thousands(capture_draws_) + " with a capture), " + duration(s));
        }
};

inline thread_local std::uint64_t wins_written = 0;             // per thread: wins written by the current block
inline thread_local std::uint64_t wins_new = 0;                 // per thread: of those, positions not known to be won before (the log)
enum class Dir { retro, forward };
}

// zstd with one context per thread, made once: ZSTD_compress and ZSTD_decompress make and free a context per call,
// a cost that a small group (a configuration, a few dozen positions) pays per block in pass 0 and per sweep
std::size_t zcompress(void* dst, std::size_t cap, void const* src, std::size_t n, int level)
{
        thread_local std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> const cx(ZSTD_createCCtx(), &ZSTD_freeCCtx);
        return ZSTD_compressCCtx(cx.get(), dst, cap, src, n, level);
}
std::size_t zdecompress(void* dst, std::size_t cap, void const* src, std::size_t n)
{
        thread_local std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> const dx(ZSTD_createDCtx(), &ZSTD_freeDCtx);
        return ZSTD_decompressDCtx(dx.get(), dst, cap, src, n);
}

// The material being built as it stands, for a stop and a resume (src/checkpoint.hpp): checkpoint/<name>.ckpt in the store,
// removed once its files are written. A stop (Ctrl-C, or SIGTERM) saves it within moments and exits; the next build of the
// material goes on from there. A long build saves it every EGDB_CHECKPOINT minutes too (default 60; 0: on a stop only),
// against a power cut. Only a material solved whole in the 8-bit cells has one (rung 0, the sink bytes)
enum class Phase : std::uint8_t { solving, solved };
checkpoint::Checkpoint* g_checkpoint = nullptr;
template<class State>
void save_checkpoint(Phase phase, std::string const& where, State const& state)
{
        auto const t = std::chrono::steady_clock::now();
        auto const bytes = g_checkpoint->save([&](auto& a) { a(phase); state(a); });
        bool const stop = g_checkpoint->stop_asked();
        if (bytes) std::cout << rtb::date_time() << " checkpoint, " << where << ": " << thousands(*bytes) << " bytes, " << duration(seconds_since(t)) << (stop ? "; stopped" : "") << std::endl;
        else std::cerr << rtb::date_time() << " checkpoint, " << where << ": not saved (" << g_checkpoint->path() << ")" << std::endl;
        if (stop) std::_Exit(bytes ? checkpoint::stopped_status : 1);
}

// ---------------------------------------------------------------- one group: the generic engine (synthesis 7.9)
//
// rtbgen's sweeps (solve_group_rtb above is its first form, kept as the reference) over a cell store of any width,
// with the codes laid out by a codec, for every target:
//   ordered, depths    dtm, dtz, dtc: a sweep per ply and colour, the depths as offsets in a sliding window, the
//                      reductions moving the depths below the window into snapshots. A narrow cell is a short window:
//                      with 4 bits (5 win and 5 loss codes) a reduction every other ply, the snapshots being the log
//                      of the plies (wdlz's per-ply logs are this, with a window of two generations)
//   unordered, wdl     no ply order: one fresh win code and one fresh loss code, handled whenever met and then WON or
//                      LOST; a check counts every win. 8 codes: 3 bits (wdl3's states)
// Exits with depths (parity or not: dtm, and dtc or dtm on groups finer than the material) add EXIT_WIN (a provisional
// win through an exit, its depth in a 16-bit snapshot), WIN_LATER and LOSS_LATER (beyond the window). Every sweep
// chooses its direction (retrograde: only candidates are checked; forward: every undecided cell).
namespace eng {
constexpr std::uint8_t NONE = 0xff;                             // a code this layout does not have (wider than any cell)
struct Codec {
        int bits;
        bool parity;
        std::uint8_t WIN_LATER = NONE, WON, EXIT_WIN = NONE, WIN1, MATE, CAPT_DRAW, EXIT_DRAW, LOST, CHANGED, UNKNOWN, LOSS_LATER = NONE;
        int nwin, nloss, max_win, max_loss;                     // codes; plies (offsets from the base)
        // 8 bits, or exits with depths: rtbgenp's layout (ILLEGAL, CAPT_WIN, PAWN_WIN, WIN_IN_ONE .., .. MATE,
        // CAPT_DRAW, PAWN_DRAW, CAPT_CLOSS, CHANGED, UNKNOWN, BROKEN), its PAWN_ codes our EXIT_ ones; else compact
        // (WON, wins, losses, CAPT_DRAW, EXIT_DRAW, LOST, CHANGED, UNKNOWN)
        Codec(int b, bool par, bool exit_depths) : bits(b), parity(par)
        {
                int const N = 1 << b;
                bool const full = exit_depths || b == 8;
                int lo = 0, hi = N - 1;
                if (full) { WIN_LATER = std::uint8_t(lo++); }
                WON = std::uint8_t(lo++);
                if (full) { EXIT_WIN = std::uint8_t(lo++); LOSS_LATER = std::uint8_t(hi--); }
                UNKNOWN = std::uint8_t(hi--); CHANGED = std::uint8_t(hi--); LOST = std::uint8_t(hi--);
                EXIT_DRAW = std::uint8_t(hi--); CAPT_DRAW = std::uint8_t(hi--);
                WIN1 = std::uint8_t(lo); MATE = std::uint8_t(hi);
                int const free = hi - lo + 1;
                nwin = free / 2; nloss = free - nwin;
                max_win = par ? 2 * (nwin - 1) + WP : nwin;
                max_loss = par ? 2 * (nloss - 1) + LP : nloss - 1;
        }
        // parity: a win at the plies WIN_PARITY mod 2, a loss at the others (standard: wins odd from 1, losses even from
        // 0; giveaway: wins even from 0, losses odd from 1); without parity a win from 1 and a loss from 0
        static constexpr int WP = WIN_PARITY, LP = 1 - WIN_PARITY;
        bool won(std::uint8_t c) const { return c >= WIN1 && c < WIN1 + nwin; }
        bool lost(std::uint8_t c) const { return c <= MATE && c > MATE - nloss; }
        int min_win() const { return parity ? WP : 1; }
        int win_depth(std::uint8_t c) const { return parity ? 2 * (c - WIN1) + WP : c - WIN1 + 1; }
        int loss_depth(std::uint8_t c) const { return parity ? 2 * (MATE - c) + LP : MATE - c; }
        std::uint8_t win_code(int d) const { return std::uint8_t(parity ? WIN1 + (d - WP) / 2 : WIN1 + d - 1); }
        std::uint8_t loss_code(int d) const { return std::uint8_t(parity ? MATE - (d - LP) / 2 : MATE - d); }
};

// The cell stores. A store owns the cells of a group; the engine reads them through views, one per side to move: a
// view's cell q is position q of that side (table[stm] in solve_group_engine). A view: [] or get (any thread),
// put (the block's owner: no other thread writes its cells in that phase), cas (a predecessor's write), scan (the
// cells of a block holding one of 8 codes: handle(q); und: its UNKNOWN and CHANGED cells counted), same_cells (two
// views of the same cells: a material that is its own colour mirror, solved in one table)
//
// Byte cells: one vector, a view a span over its cells; or tables lent by the bytes sink (its planes, the material's
// final bytes: the output then finalises each cell in place, and the build holds one byte per position and side)
struct Bytes {
        static constexpr int bits = 8;
        std::uint64_t P;
        std::vector<std::uint8_t, HugePages<std::uint8_t>> t;
        std::array<std::uint8_t*, 2> lent{};
        Bytes(std::uint64_t p, std::uint8_t init, int tables = 2) : P(p), t(std::uint64_t(tables) * p, init) {}
        Bytes(std::uint64_t p, std::uint8_t init, std::array<std::uint8_t*, 2> planes, int tables) : P(p), lent(planes)
        {
                for (int k = 0; k < tables; ++k) std::fill(std::execution::par_unseq, planes[std::size_t(k)], planes[std::size_t(k)] + p, init);
        }
        std::size_t bytes() const { return lent[0] ? std::size_t(P) * (lent[1] ? 2 : 1) : t.size(); }
        struct View {
                std::span<std::uint8_t> s;
                std::uint8_t get(std::uint64_t q) const { return std::atomic_ref<std::uint8_t>(s[q]).load(std::memory_order_relaxed); }
                std::uint8_t operator[](std::uint64_t q) const { return get(q); }
                void put(std::uint64_t q, std::uint8_t c) const { s[q] = c; }
                bool cas(std::uint64_t q, std::uint8_t& from, std::uint8_t to) const { return std::atomic_ref<std::uint8_t>(s[q]).compare_exchange_weak(from, to, std::memory_order_relaxed); }
                bool same_cells(View const& o) const { return s.data() == o.s.data(); }
                template<class F> void scan(std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle) const
                {
                        std::uint8_t const* const cells = s.data();
                        auto const one = [&](std::uint64_t q) {
                                std::uint8_t const c = cells[q];
                                und += c == cu || c == cc;
                                for (std::uint8_t k : codes) if (c == k) { handle(q); return; }
                        };
                        std::uint64_t q = lo;
                        // 64 cells at a time: a byte per cell, 1 where it holds one of the codes (hit) or is undecided (open)
                        constexpr std::size_t n = 64;
                        for (; q + n <= hi; q += n) {
                                alignas(n) std::array<std::uint8_t, n> c, hit, open;
                                std::memcpy(c.data(), cells + q, n);
                                for (std::size_t j = 0; j < n; ++j) {
                                        hit[j] = (c[j] == codes[0]) | (c[j] == codes[1]) | (c[j] == codes[2]) | (c[j] == codes[3])
                                               | (c[j] == codes[4]) | (c[j] == codes[5]) | (c[j] == codes[6]) | (c[j] == codes[7]);
                                        open[j] = (c[j] == cu) | (c[j] == cc);
                                }
                                using Words = std::array<std::uint64_t, n / 8>;
                                for (std::uint64_t const w : std::bit_cast<Words>(open)) und += std::uint64_t(std::popcount(w));
                                Words const hits = std::bit_cast<Words>(hit);
                                for (std::size_t k = 0; k < hits.size(); ++k)
                                        for (std::uint64_t m = hits[k]; m != 0; m &= m - 1) handle(q + 8 * k + std::uint64_t(std::countr_zero(m)) / 8);
                        }
                        for (; q < hi; ++q) one(q);
                }
        };
        View table(int k)
        {
                if (lent[0]) return { std::span<std::uint8_t>(lent[std::size_t(k)], P) };
                return { std::span<std::uint8_t>(t).subspan(std::uint64_t(k) * P, P) };
        }
};

// a view of a store of 4- or 3-bit cells (they cannot be a span): the store and the side's first cell
template<class Store>
struct BitsView {
        Store* s;
        int side;
        std::uint64_t b0;
        std::uint8_t get(std::uint64_t q) const { return s->get(b0 + q); }
        std::uint8_t operator[](std::uint64_t q) const { return get(q); }
        void put(std::uint64_t q, std::uint8_t c) const { s->put(b0 + q, c); }
        bool cas(std::uint64_t q, std::uint8_t& from, std::uint8_t to) const { return s->cas(b0 + q, from, to); }
        bool same_cells(BitsView const& o) const { return s == o.s && side == o.side; }
        template<class F> void scan(std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle) const
        {
                s->scan(side, lo, hi, codes, cu, cc, und, [&](std::uint64_t id) { handle(id - b0); });
        }
};

// two cells per byte, the colours apart (cell i of colour c in byte c * Pb + i / 2): a block of a sweep owns its
// bytes (block bounds are multiples of 16 cells), so put is a plain write; cas swaps the byte
struct Nibbles {
        static constexpr int bits = 4;
        std::uint64_t P, Pb;
        std::vector<std::uint8_t, HugePages<std::uint8_t>> t;
        Nibbles(std::uint64_t p, std::uint8_t init, int = 2) : P(p), Pb((p + 1) / 2), t(2 * ((p + 1) / 2) + 8, std::uint8_t(init * 0x11)) {}
        std::size_t bytes() const { return t.size(); }
        using View = BitsView<Nibbles>;
        View table(int k) { return { this, k, std::uint64_t(k) * P }; }
        std::uint64_t at(std::uint64_t id) const { return (id / P) * Pb + (id % P) / 2; }
        int shift(std::uint64_t id) const { return int(4 * ((id % P) & 1)); }
        std::uint8_t get(std::uint64_t id) const
        {
                return std::uint8_t(std::atomic_ref<std::uint8_t>(const_cast<std::uint8_t&>(t[at(id)])).load(std::memory_order_relaxed) >> shift(id) & 15);
        }
        void put(std::uint64_t id, std::uint8_t c)
        {
                std::uint8_t& b = t[at(id)];
                int const sh = shift(id);
                b = std::uint8_t((b & ~(15 << sh)) | c << sh);
        }
        bool cas(std::uint64_t id, std::uint8_t& from, std::uint8_t to)
        {
                std::atomic_ref<std::uint8_t> a(t[at(id)]);
                int const sh = shift(id);
                std::uint8_t b = a.load(std::memory_order_relaxed);
                for (;;) {
                        std::uint8_t const n = std::uint8_t(b >> sh & 15);
                        if (n != from) { from = n; return false; }
                        if (a.compare_exchange_weak(b, std::uint8_t((b & ~(15 << sh)) | to << sh), std::memory_order_relaxed)) return true;
                }
        }
        template<class F> void scan(int col, std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle)
        {
                constexpr std::uint64_t ones = 0x1111111111111111ull, low3 = 0x7777777777777777ull;
                auto const zero = [](std::uint64_t x) { return ~(((x & low3) + low3) | x | low3); };
                std::uint64_t pat[8];
                for (std::size_t k = 0; k < 8; ++k) pat[k] = ones * codes[k];
                std::uint64_t const pu = ones * cu, pc = ones * cc, b0 = std::uint64_t(col) * P;
                std::uint8_t const* const base = t.data() + std::uint64_t(col) * Pb;
                auto const one = [&](std::uint64_t q) {
                        std::uint8_t const c = get(q);
                        und += c == cu || c == cc;
                        for (std::uint8_t k : codes) if (c == k) { handle(q); return; }
                };
                std::uint64_t i = lo;
                for (; i < hi && i % 16 != 0; ++i) one(b0 + i);
                for (; i + 16 <= hi; i += 16) {
                        std::uint64_t w;
                        std::memcpy(&w, base + i / 2, 8);
                        und += std::uint64_t(std::popcount(zero(w ^ pu) | zero(w ^ pc)));
                        std::uint64_t m = 0;
                        for (std::size_t k = 0; k < 8; ++k) m |= zero(w ^ pat[k]);
                        for (; m != 0; m &= m - 1) handle(b0 + i + std::uint64_t(std::countr_zero(m)) / 4);
                }
                for (; i < hi; ++i) one(b0 + i);
        }
};

// 21 cells of 3 bits per 64-bit word, the colours apart (cell i of colour c in word c * Pw + i / 21). A block of a
// sweep is not a whole number of words, so the owner's write is an atomic xor of the bits that change (it knows the
// old code: nobody else writes its colour); cas swaps the word
struct Bits3 {
        static constexpr int bits = 3;
        std::uint64_t P, Pw;
        std::vector<std::uint64_t, HugePages<std::uint64_t>> t;
        static constexpr std::uint64_t ones = 0x1249249249249249ull, low2 = 3 * ones, high = 4 * ones;
        Bits3(std::uint64_t p, std::uint8_t init, int = 2) : P(p), Pw((p + 20) / 21), t(2 * ((p + 20) / 21) + 1, ones * init) {}
        std::size_t bytes() const { return 8 * t.size(); }
        using View = BitsView<Bits3>;
        View table(int k) { return { this, k, std::uint64_t(k) * P }; }
        std::uint64_t at(std::uint64_t id) const { return (id / P) * Pw + (id % P) / 21; }
        int shift(std::uint64_t id) const { return int(3 * ((id % P) % 21)); }
        std::uint8_t get(std::uint64_t id) const
        {
                return std::uint8_t(std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(t[at(id)])).load(std::memory_order_relaxed) >> shift(id) & 7);
        }
        void put(std::uint64_t id, std::uint8_t c)
        {
                std::atomic_ref<std::uint64_t> a(t[at(id)]);
                int const sh = shift(id);
                std::uint64_t const old = a.load(std::memory_order_relaxed) >> sh & 7;
                a.fetch_xor((old ^ c) << sh, std::memory_order_relaxed);
        }
        bool cas(std::uint64_t id, std::uint8_t& from, std::uint8_t to)
        {
                std::atomic_ref<std::uint64_t> a(t[at(id)]);
                int const sh = shift(id);
                std::uint64_t w = a.load(std::memory_order_relaxed);
                for (;;) {
                        std::uint8_t const n = std::uint8_t(w >> sh & 7);
                        if (n != from) { from = n; return false; }
                        if (a.compare_exchange_weak(w, (w & ~(std::uint64_t(7) << sh)) | std::uint64_t(to) << sh, std::memory_order_relaxed)) return true;
                }
        }
        template<class F> void scan(int col, std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle)
        {
                auto const zero = [](std::uint64_t x) { return ~(((x & low2) + low2) | x) & high; };     // the high bit of each zero field
                std::uint64_t pat[8];
                for (std::size_t k = 0; k < 8; ++k) pat[k] = ones * codes[k];
                std::uint64_t const pu = ones * cu, pc = ones * cc, b0 = std::uint64_t(col) * P;
                std::uint64_t const* const base = t.data() + std::uint64_t(col) * Pw;
                auto const one = [&](std::uint64_t q) {
                        std::uint8_t const c = get(q);
                        und += c == cu || c == cc;
                        for (std::uint8_t k : codes) if (c == k) { handle(q); return; }
                };
                std::uint64_t i = lo;
                for (; i < hi && i % 21 != 0; ++i) one(b0 + i);
                for (; i + 21 <= hi; i += 21) {
                        std::uint64_t const w = std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(base[i / 21])).load(std::memory_order_relaxed);
                        und += std::uint64_t(std::popcount(zero(w ^ pu) | zero(w ^ pc)));
                        std::uint64_t m = 0;
                        for (std::size_t k = 0; k < 8; ++k) m |= zero(w ^ pat[k]);
                        for (; m != 0; m &= m - 1) handle(b0 + i + std::uint64_t(std::countr_zero(m)) / 3);
                }
                for (; i < hi; ++i) one(b0 + i);
        }
};

struct Mode {
        int bits = 8;
        bool parity = false;            // dtm: wins odd, losses even (one code per two plies)
        bool exits_end_count = false;               // moves out count 1 ply, or 2K + 1 (goal_value)
        bool exit_depths = false;       // an exit carries a depth (else every exit is a win, draw or loss in 1)
        bool ordered = true;            // the ply order (false: wdl only)
        bool generic = false;           // the generic engine for the byte cells too
        bool signed_bytes() const { return bits == 8 && ordered && ((parity && exit_depths) || exits_end_count) && !generic; }
};
}
eng::Mode g_eng;                                                // the engine's mode, from the command line
template<class Cells, class ExecutionPolicy>
void solve_group_engine(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy, eng::Mode const M, bool alone)
{
        using rtb::Dir;
        using rtb::wins_written;
        using rtb::wins_new;
        bool const par = M.parity, X = M.exit_depths, ord = M.ordered;
        eng::Codec Z(Cells::bits, par, X);
        if (ord && Z.nwin < (par ? 3 : 5)) { std::cerr << "engine: " << Cells::bits << " bits are too few for this target" << std::endl; std::abort(); }
        if (char const* e = std::getenv("EGDB_RTB_WINDOW"); e && *e) {   // a smaller window (plies), to test the reductions
                int const k = std::max(6, std::atoi(e));             // parity: the deepest of the class's parity up to k
                Z.max_win = std::min(Z.max_win, k - (par ? (k - Z.WP) % 2 : 0));
                Z.max_loss = std::min(Z.max_loss, k - (par ? (k - Z.LP) % 2 : 0));
        }
        std::uint8_t const WON = Z.WON, LOST = Z.LOST, WIN_LATER = Z.WIN_LATER, LOSS_LATER = Z.LOSS_LATER, EXIT_WIN = Z.EXIT_WIN,
                           EXIT_DRAW = Z.EXIT_DRAW, CAPT_DRAW = Z.CAPT_DRAW, CHANGED = Z.CHANGED, UNKNOWN = Z.UNKNOWN,
                           FRESH_WIN = Z.WIN1, FRESH_LOSS = Z.MATE;     // unordered: the two fresh codes
        int base = 0;
        int const wmin = Z.min_win();                                   // the fastest win (giveaway: 0, no move)
        auto const in_win = [&](int d) { return d - base >= wmin && d - base <= Z.max_win; };
        auto const in_loss = [&](int d) { return d >= base && d - base <= Z.max_loss; };
        auto const won = [&](std::uint8_t c) { return c == WON || Z.won(c); };
        auto const win_depth = [&](std::uint8_t c) { return c == WON ? 0 : Z.win_depth(c) + base; };
        auto const loss_depth = [&](std::uint8_t c) { return Z.loss_depth(c) + base; };
        auto const win_code = [&](int d) { return !ord ? FRESH_WIN : in_win(d) ? Z.win_code(d - base) : WIN_LATER; };
        auto const loss_code = [&](int d) { return !ord ? FRESH_LOSS : in_loss(d) ? Z.loss_code(d - base) : LOSS_LATER; };
        std::uint64_t const P = g.P, NB = num_blocks(P);
        // The tables: table[stm] is a view of the store's cells for the side to move stm (0 White, 1 Black). Cell q of
        // a table is position q with that side to move, and a sweep of one side reads and writes its own table and
        // marks in the other's. A one-sided material (dtm, the whole material one group, byte cells) is its own colour
        // mirror: with Black to move a position is its mirror image with White to move, so the store holds one table
        // and table[1] is a view of the cells of table[0]. A cell of such a table is then read as the Black-to-move
        // mirror image of its position (position()): its moves and unmoves lead to White-to-move positions, cells of
        // the same table at their own indices. The plies alternate as for two tables; where both views are the same
        // cells a depth is acted on once: White's sweep checks the candidates and acts on the losses of its depth,
        // Black's lets the wins of its depth mark candidates
        bool const sym = one_sided(g.mi->c) && g.all && par && ord && Cells::bits == 8 && dynamic_cast<ByteSink*>(&sink) != nullptr;
        ByteSink* const bytes_sink = dynamic_cast<ByteSink*>(&sink);
        std::array<std::uint8_t*, 2> lent{};
        if constexpr (std::is_same_v<Cells, eng::Bytes>) if (bytes_sink && ord) lent = bytes_sink->lend(g, sym ? 1 : 2);
        Cells store = [&]() -> Cells {
                if constexpr (std::is_same_v<Cells, eng::Bytes>) if (lent[0]) return Cells(P, UNKNOWN, lent, sym ? 1 : 2);
                return Cells(P, UNKNOWN, sym ? 1 : 2);
        }();
        struct Place { Pos p; std::uint64_t gp; };              // a position and its index in the group
        struct Table {
                typename Cells::View cells;
                Group const* g;
                int stm;                                        // the side to move whose sweep this view is
                int k;                                          // the table's own data (snapshots, counts): 0, or 1 for a second table
                bool both;                                      // the one table of a one-sided material
                std::uint8_t operator[](std::uint64_t q) const { return cells.get(q); }
                bool same_cells(Table const& o) const { return cells.same_cells(o.cells); }
                Pos at(std::uint64_t q) const { return g->pos(q, k); }             // the position cell q is stored for
                Place position(std::uint64_t q) const                               // the position whose moves and unmoves cell q takes
                {
                        if (!both) return { g->pos(q, stm), q };
                        Pos const p = mirror(g->pos(q, 0));
                        return { p, g->index(p) };
                }
        };
        std::array<Table, 2> const table{ Table{ store.table(0), &g, 0, 0, sym }, Table{ store.table(sym ? 0 : 1), &g, 1, sym ? 0 : 1, sym } };
        int const n_tables = table[0].same_cells(table[1]) ? 1 : 2;     // the tables with cells of their own
        std::vector<std::vector<char>> snapz[2];                // per table and block: the EXIT_WIN depths (16 bits), zstd
        std::vector<std::array<std::uint64_t, 4>> snap_mask[2]; // per table and block: their depths mod 256
        std::vector<std::uint8_t> snap_has[2];                  // per table: the depths mod 256 that occur
        std::atomic<std::uint64_t> snap_bytes{ 0 };
        // pass 0's wins by depth, for the sweeps' direction (an estimate: the depths beyond are left out). Its size: at most
        // HMAX, and no larger than the group (64 at least): zeroing 64 KB was most of a small group's time
        constexpr std::uint64_t HMAX = 4096;
        int const hmax = int(std::clamp<std::uint64_t>(P, 64, HMAX));
        std::vector<std::uint64_t> hist[2] = { std::vector<std::uint64_t>(std::size_t(hmax)), std::vector<std::uint64_t>(std::size_t(hmax)) };
        std::atomic<int> max_depth{ 0 };
        auto const note_depth = [&](int d) {
                int cur = max_depth.load(std::memory_order_relaxed);
                while (d > cur && !max_depth.compare_exchange_weak(cur, d, std::memory_order_relaxed)) {}
        };
        std::array<bool, 256> weaker{};                         // the codes any win replaces
        for (std::uint8_t c : { UNKNOWN, CHANGED, EXIT_DRAW, EXIT_WIN }) if (c != eng::NONE) weaker[c] = true;
        bool const faster = ord && !par;        // no parity: a sweep marks wins of two depths, the faster replaces the slower
        auto const set_win_value = [&](Table const& t, std::uint64_t q, std::uint8_t v) {
                std::uint8_t c = t[q];
                while (weaker[c] || (faster && c > v && Z.won(c)))
                        if (t.cells.cas(q, c, v)) { ++wins_written; wins_new += c != EXIT_WIN && !Z.won(c); return; }
        };
        auto const set_changed = [&](Table const& t, std::uint64_t q) {
                std::uint8_t c = t[q];
                while (c == UNKNOWN) if (t.cells.cas(q, c, CHANGED)) return;
        };
        auto const retro = [&](Place const& w, auto&& f) {      // f: the cells of its predecessors, in the other side's table
                ludi_moves::for_each_predecessor_inside(g, w.p, w.gp, men_inside(), f);
        };
        auto const mark_wins = [&](Table const& into, Place const& w, int e) {  // a loss in e: its predecessors won in e + 1
                std::uint8_t v = FRESH_WIN;
                if (ord) {
                        note_depth(e + 1);
                        v = win_code(e + 1);
                        if (v == WIN_LATER) { std::cerr << "engine: a win in " << e + 1 << " beyond the window" << std::endl; std::abort(); }
                }
                retro(w, [&](std::uint64_t u) { set_win_value(into, u, v); });
        };
        // an exit's value for the side moving: unordered as wdl only (win, draw or loss in 1)
        auto const exit_value = [&](Pos const& p, Move const& mv) -> std::uint16_t {
                if (ord) return move_value(p, mv);
                Outcome const r = next_wdl(p, mv);
                return r < 0 ? win(1) : r == outcome::drawn ? std::uint16_t(0) : loss(1);
        };
        auto const exits_value = [&](Pos const& p) -> std::uint16_t {
                int wn = INF, l = 0;
                bool drawn = false;
                ludi_moves::for_each_exit(p, men_inside(), [&](Move const& mv) {
                        std::uint16_t const x = exit_value(p, mv);
                        if (is_win(x)) wn = std::min(wn, plies(x));
                        else if (is_loss(x)) l = std::max(l, plies(x));
                        else drawn = true;
                });
                return wn < INF ? win_value(wn) : drawn ? std::uint16_t(0) : loss(l);
        };

        // the log: a line per pass, written as the pass ends. pass 0 per side to move (its captures), then a sweep per
        // ply: the positions it scanned, the losses of the side to move it found and the wins of the other side it
        // marked (each position counted once, when it is first known to be won or lost), its direction (F forward,
        // R retrograde) and the depths it decides. Every sweep is shown, those that decide nothing too; the last ones,
        // beyond the deepest value, only close the solve (plies N/A)
        // the pass log and the engine's summary line of a group of at least 2^16 positions: the small groups of the fine
        // granularities (118,587 one-position groups in 06-03-03-03-03 by configuration) would spend most of their time on
        // their lines (19 a group); the material's own lines sum them up. Neither do groups solved side by side
        bool const logged = alone && P >= (std::uint64_t(1) << 16);
        rtb::PassLog plog(n_tables, logged);

        // where the sweeps are: their directions (as solve_group_rtb's), what the choice reads, the ply
        static int const dir_mode = [] {
                std::string const e = std::getenv("EGDB_RTB_DIR") ? std::getenv("EGDB_RTB_DIR") : "auto";
                return e == "retro" ? 0 : e == "forward" ? 1 : 2;
        }();
        Dir const first_dir = dir_mode == 1 ? Dir::forward : Dir::retro;
        struct Sweeps {
                std::array<Dir, 2> dir_next;
                std::array<std::uint64_t, 2> undecided;
                std::array<std::uint64_t, 2> wins_into{};
                int forward_sweeps = 0, ply = 0, idle = 0, n_closing = 0;
        };
        Sweeps sweeps{ .dir_next = { first_dir, first_dir }, .undecided = { P, P } };
        auto& [dir_next, undecided, wins_into, forward_sweeps, ply, idle, n_closing] = sweeps;
        // the reductions' snapshots (see reduce)
        struct Chunk { std::uint64_t off = 0; std::uint32_t len = 0; };
        struct Snapshot { int base = 0; std::vector<Chunk> chunk; };
        std::vector<Snapshot> snaps;
        PositionalFile snap;
        std::atomic<std::uint64_t> snap_end{ 0 };
        auto const open_snap = [&] {
                if (snap) return;
                auto f = PositionalFile::scratch(std::getenv("EGDB_SCRATCH") ? std::string(std::getenv("EGDB_SCRATCH")) : g_dir, "snapshots");
                if (!f) { std::cerr << f.error() << std::endl; std::exit(1); }
                snap = std::move(*f);
        };
        // pass 0's finished blocks and its losses, wins and draws, per table
        std::array<std::vector<std::uint8_t>, 2> done;
        std::array<std::array<std::uint64_t, 3>, 2> pass0{};
        for (std::size_t k = 0; k < std::size_t(n_tables); ++k) {
                done[k].assign(NB, 0);
                snapz[k].resize(NB);
                snap_mask[k].assign(NB, {});
                snap_has[k].assign(256, 0);
        }
        // all of that and the cells, at rest: between two blocks of pass 0 or before a sweep
        checkpoint::Checkpoint* const saved = alone && lent[0] ? g_checkpoint : nullptr;
        auto const state = [&](auto& a) {
                auto const value = [&](auto& x) { auto v = x.load(); a(v); x = v; };
                a(base, sweeps, pass0);
                value(max_depth);
                value(snap_bytes);
                value(snap_end);
                for (std::size_t k = 0; k < std::size_t(n_tables); ++k) {
                        a(done[k], hist[k], snap_mask[k], snap_has[k]);
                        a.pieces(snapz[k]);
                        a.bulk(std::as_writable_bytes(std::span(lent[k], P)));
                }
                std::uint64_t n = snaps.size();
                a(n);
                snaps.resize(n);
                for (Snapshot& s : snaps) a(s.base, s.chunk);
                if (snap_end != 0) { open_snap(); a.file(snap, snap_end); }
        };
        if (saved && saved->exists()) {
                Phase phase{};
                if (!saved->load([&](auto& a) { a(phase); state(a); })) {
                        std::cout << "the checkpoint is damaged: from the start" << std::endl;
                        saved->remove();
                        return solve_group_engine<Cells>(g, sink, policy, M, alone);
                }
        }
        auto const rest = [&](std::string const& where) { save_checkpoint(Phase::solving, where, state); };
        // pass 0, table by table (its blocks are the blocks of the sweeps, for the snapshot)
        auto const t0 = std::chrono::steady_clock::now();
        // an exit into a finished material: its outcome first, its depth only where it counts. (Not with the final files
        // decoded in memory: there a lookup has both in one)
        bool const staged = ord && X && g_metric == Metric::dtm && !g_dep && !g_inputs_in_memory;
        for (int stm = 0; stm < n_tables; ++stm) {
                Table const& t = table[std::size_t(stm)];
                auto const& cells = t.cells;
                int const col = t.k;
                auto const tp = std::chrono::steady_clock::now();
                std::vector<std::uint8_t>& finished = done[std::size_t(col)];
                auto const pass0_block = [&](std::uint64_t lo, std::uint64_t hi) {
                        if (finished[lo / block_size] || (saved && saved->due())) return;
                        int md = 0;
                        std::uint64_t n_loss = 0, n_win = 0, n_draw = 0;
                        std::uint64_t const lo0 = lo;
                        // from the final files, the exits of a position into the finished materials and the outcomes they
                        // lead to; from the dependency files a read gives the depth at once
                        std::vector<std::pair<Move, Outcome>> exits;
                        std::vector<std::uint16_t> sdepth;
                        std::array<std::uint64_t, 8> wins_at{};         // this block's wins of depths below 8, the rest singly
                        g.for_each_position(lo, hi, t.k, [&](std::uint64_t id, Pos const& p) {
                                bool drawn = false;
                                int wn = INF, l = 0;
                                auto const add = [&](std::uint16_t x) {
                                        if (is_win(x)) wn = std::min(wn, plies(x));
                                        else if (is_loss(x)) l = std::max(l, plies(x));
                                        else drawn = true;
                                };
                                exits.clear();
                                auto const [any, in] = ludi_moves::for_each_exit(p, men_inside(), [&](Move const& mv) {
                                        // a man move inside the material leads to a group in the sink, the others to files
                                        if (!staged || (mv.captured.empty() && !is_promotion(p, mv)) || goal_move(p, mv) || wins_at_once(p, mv)) add(exit_value(p, mv));
                                        else exits.push_back({ mv, probe_file_wdl(mv.next) });
                                });
                                // the depths of the wins if there are any, of the losses only if every move loses
                                bool won = false;
                                for (auto const& [mv, w] : exits) { won |= w < 0; drawn |= w == outcome::drawn; }
                                if (won) { for (auto const& [mv, w] : exits) if (w < 0) add(move_value_of_outcome(p, mv, w)); }
                                else if (wn == INF && !drawn && !in) for (auto const& [mv, w] : exits) add(move_value_of_outcome(p, mv, w));
                                if (!any) {                                     // no move: the objective's end of the game
                                        if (GIVEAWAY) { cells.put(id, win_code(0)); ++n_win; ++wins_at[0]; }
                                        else { cells.put(id, loss_code(0)); ++n_loss; }
                                        return;
                                }
                                if (wn < INF) {
                                        md = std::max(md, wn);
                                        if (wn < 8) ++wins_at[std::size_t(wn)];
                                        else if (wn < hmax) std::atomic_ref<std::uint64_t>(hist[col][std::size_t(wn)]).fetch_add(1, std::memory_order_relaxed);
                                        ++n_win;                                                         // (an EXIT_WIN is won: its depth may still shrink)
                                        if (!in || !X) { cells.put(id, win_code(wn)); return; }      // decided
                                        cells.put(id, EXIT_WIN);                                     // provisional
                                        if (sdepth.empty()) sdepth.assign(hi - lo, 0);
                                        sdepth[id - lo] = std::uint16_t(wn);
                                        snap_mask[col][lo0 / block_size][std::size_t(wn % 256) / 64] |= std::uint64_t(1) << (wn % 64);
                                        std::atomic_ref<std::uint8_t>(snap_has[col][std::size_t(wn % 256)]).store(1, std::memory_order_relaxed);
                                        return;
                                }
                                if (!in) {
                                        if (drawn) { cells.put(id, CAPT_DRAW); ++n_draw; }
                                        else { cells.put(id, loss_code(l)); ++n_loss; md = std::max(md, l + 1); }
                                        return;
                                }
                                if (drawn) cells.put(id, EXIT_DRAW);     // else UNKNOWN: its exits (if any) all lose
                        });
                        note_depth(md);
                        auto& sum = pass0[std::size_t(col)];
                        for (std::size_t k = 0; std::uint64_t const n : { n_loss, n_win, n_draw }) std::atomic_ref(sum[k++]).fetch_add(n, std::memory_order_relaxed);
                        for (std::size_t d = 0; d < 8; ++d)
                                if (wins_at[d] != 0) std::atomic_ref<std::uint64_t>(hist[col][d]).fetch_add(wins_at[d], std::memory_order_relaxed);
                        if (!sdepth.empty()) {
                                auto& z = snapz[col][lo0 / block_size];
                                char buf[ZSTD_COMPRESSBOUND(2 * block_size)];           // exact size: no spare capacity kept
                                z.assign(buf, buf + zcompress(buf, sizeof buf, sdepth.data(), sdepth.size() * 2, 1));
                                snap_bytes.fetch_add(z.size(), std::memory_order_relaxed);
                        }
                        finished[lo / block_size] = 1;
                };
                for (;;) {
                        for_blocks(policy, P, pass0_block);
                        auto const n = std::uint64_t(std::ranges::count(finished, std::uint8_t(1)));
                        if (n == NB) break;
                        rest(std::format("pass 0 of {}, {} of {} blocks", t.stm == 0 ? "White" : "Black", n, NB));
                }
                plog.pass0(t.stm, P, pass0[std::size_t(col)][0], pass0[std::size_t(col)][1], pass0[std::size_t(col)][2], seconds_since(tp));
        }
        std::atomic_ref(g_stats.pass0).fetch_add(seconds_since(t0), std::memory_order_relaxed);
        auto const t1 = std::chrono::steady_clock::now();

        // rtbgen's check_loss: every move inside to an opened win. Ordered: the depth from the slowest of them and of the
        // exits; in time (e <= ply) it marks its wins at once, a deeper loss waits for its ply. Unordered: LOST at once
        auto const check_loss = [&](Table const& own, Table const& other, std::uint64_t q, int ply) -> bool {
                auto const& cells = own.cells;
                Place const w = own.position(q);
                Pos const& p = w.p;
                std::uint64_t const gp = w.gp;
                int worst = 0;
                auto const wins = [&](std::uint64_t successor) {
                        std::uint8_t const c = other[successor];
                        if (!ord) return c == WON || c == FRESH_WIN;
                        if (!won(c) || win_depth(c) > ply - 1) return false;
                        worst = std::max(worst, win_depth(c));
                        return true;
                };
                bool const all = ludi_moves::all_successors_inside(g, p, gp, men_inside(), wins);
                if (!all) {
                        // the same cells: another thread may have marked this cell won meanwhile (a move of it leads to a loss)
                        if (own.same_cells(other)) { for (std::uint8_t c = CHANGED; c == CHANGED && !cells.cas(q, c, UNKNOWN);) {} }
                        else cells.put(q, UNKNOWN);
                        return false;
                }
                if (!ord) { cells.put(q, LOST); mark_wins(other, w, 0); return true; }
                int e = worst + 1;
                if (X)          // the exits all lose (else pass 0 wrote a win or EXIT_DRAW)
                        ludi_moves::for_each_quiet_exit(p, men_inside(), [&](Move const& mv) { e = std::max(e, plies(move_value(p, mv))); });
                cells.put(q, loss_code(e));
                if (e <= ply) mark_wins(other, w, e);
                else note_depth(e + 1);
                return true;
        };

        // the reductions: a new base behind the ply; the depths below it go to a snapshot (their codes, zstd per block)
        // and become WON or LOST; the others are re-encoded; the LATER ones are re-evaluated from their exits
        // A snapshot's chunks go to a scratch file (in EGDB_SCRATCH, else the store; PositionalFile::scratch, so it
        // disappears with the process), only their places stay in memory: the memory does not grow with the number of
        // reductions
        double t_reduce = 0;
        auto const reduce = [&](int nb) {
                auto const tr = std::chrono::steady_clock::now();
                Snapshot sn{ base, std::vector<Chunk>(2 * NB) };
                open_snap();
                int const old = base;
                eng::Codec const Zc = Z;
                for (int stm = 0; stm < n_tables; ++stm)
                        for_blocks(policy, P, [&, stm](std::uint64_t lo, std::uint64_t hi) {
                                Table const& t = table[std::size_t(stm)];
                                auto const& cells = t.cells;
                                int const col = t.k;
                                std::array<std::uint8_t, block_size> stage{};
                                bool any = false;
                                for (std::uint64_t q = lo; q < hi; ++q) {
                                        std::uint8_t const c = cells.get(q);
                                        if (Zc.won(c)) {
                                                int const d = Zc.win_depth(c) + old;
                                                if (d <= nb) { stage[q - lo] = std::uint8_t(c + 1); any = true; cells.put(q, WON); }
                                                else if (nb != old) cells.put(q, Zc.win_code(d - nb));
                                        } else if (Zc.lost(c)) {
                                                int const d = Zc.loss_depth(c) + old;
                                                if (d < nb) { stage[q - lo] = std::uint8_t(c + 1); any = true; cells.put(q, LOST); }
                                                else if (nb != old) cells.put(q, Zc.loss_code(d - nb));
                                        } else if (X && (c == WIN_LATER || c == LOSS_LATER)) {
                                                std::uint16_t const v = exits_value(t.at(q));
                                                int const d = plies(v);
                                                bool const fits = is_win(v) ? d - nb >= Zc.min_win() && d - nb <= Zc.max_win : d >= nb && d - nb <= Zc.max_loss;
                                                if (fits) cells.put(q, is_win(v) ? Zc.win_code(d - nb) : Zc.loss_code(d - nb));
                                        }
                                }
                                if (!any) return;
                                auto& z = sn.chunk[std::size_t(col) * NB + lo / block_size];
                                char buf[ZSTD_COMPRESSBOUND(block_size)];
                                z.len = std::uint32_t(zcompress(buf, sizeof buf, stage.data(), hi - lo, 1));
                                z.off = snap_end.fetch_add(z.len, std::memory_order_relaxed);
                                if (!snap.write_at(buf, z.len, z.off)) { std::cerr << "snapshot: write failed (scratch space?)" << std::endl; std::exit(1); }
                                snap_bytes.fetch_add(z.len, std::memory_order_relaxed);
                        });
                base = nb;
                snaps.push_back(std::move(sn));
                t_reduce += seconds_since(tr);
        };

        // the sweeps (the direction choice as solve_group_rtb's)
        static double const alpha = std::getenv("EGDB_RTB_ALPHA") ? std::atof(std::getenv("EGDB_RTB_ALPHA")) : 2.0;
        // the sweep of one side at a ply: its own table, and the other side's, which its moves and unmoves lead into. false:
        // cut short by a stop. A sweep may be run again from where it began: what it has marked it marks again, the same
        auto const sweep = [&](Table const& own, Table const& other, int const ply) -> bool {
                auto const& cells = own.cells;
                bool const shared = own.same_cells(other);      // both views the same cells: a depth is acted on once
                int const col = own.k, opp = other.k;           // the tables' own data
                bool const loss_phase = !shared || own.stm == 0, win_phase = !shared || own.stm == 1;
                // this sweep's own losses and wins: parity one depth each, else both p - 1 and p; unordered the fresh codes.
                // Parity: White (the even plies) acts on its losses of depth p and Black on its wins of depth p (standard;
                // giveaway, its wins in 0 first: the other way round), so a loss in d of one side marks the other's wins
                // in d + 1 for its next sweep, and a win in d its loss candidates, checked in its next sweep for d + 1
                bool const own_loss_now = (own.stm == 0) == (WIN_PARITY == 1);
                int const de = own_loss_now ? ply : ply - 1, dw = own_loss_now ? ply - 1 : ply;
                int const de1 = par ? de : ply - 1, de2 = par ? de : ply, dw1 = par ? dw : ply - 1, dw2 = par ? dw : ply;
                auto const lcode = [&](int d) { return d >= 0 && in_loss(d) ? loss_code(d) : UNKNOWN; };
                auto const wcode = [&](int d) { return d >= wmin && in_win(d) ? win_code(d) : UNKNOWN; };
                std::uint8_t const cl = ord ? lcode(de1) : FRESH_LOSS, cl2 = ord ? lcode(de2) : FRESH_LOSS,
                                   cw = ord ? wcode(dw1) : FRESH_WIN, cw2 = ord ? wcode(dw2) : FRESH_WIN;
                bool const has_w = cw != UNKNOWN, has_w2 = cw2 != UNKNOWN;
                bool const has_w_any = !shared || has_w;       // (two tables: whatever the codes are)
                bool const read_snap = X && win_phase && ((has_w && snap_has[col][std::size_t(dw1 % 256)] != 0) || (has_w2 && snap_has[col][std::size_t(dw2 % 256)] != 0));
                Dir const dir = dir_next[col];
                std::uint64_t F = wins_into[col];
                if (!ord) F += ply < 2 ? hist[col][1] : 0;
                else F += (has_w && dw1 < hmax ? hist[col][std::size_t(dw1)] : 0) + (!par && has_w2 && dw2 < hmax ? hist[col][std::size_t(dw2)] : 0);
                if (dir_mode == 2 && win_phase) dir_next[opp] = double(undecided[opp]) < alpha * double(F) ? Dir::forward : Dir::retro;
                bool const mark = dir_next[opp] == Dir::retro;
                bool const fwd = loss_phase && dir == Dir::forward;
                forward_sweeps += fwd;
                std::atomic<std::uint64_t> undecided_now{ 0 }, wins_now{ 0 }, scanned_now{ 0 }, losses_now{ 0 }, new_wins_now{ 0 };
                std::atomic<bool> work{ false }, cut{ false };
                auto const ts = std::chrono::steady_clock::now();
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        if (saved && saved->stopping()) { cut.store(true, std::memory_order_relaxed); return; }
                        std::uint64_t n_scan = 0, n_loss = 0;
                        wins_new = 0;
                        std::uint16_t sbuf[block_size];
                        bool sb = false;
                        if (read_snap) {
                                auto const& mk = snap_mask[col][lo / block_size];
                                auto const has = [&](int d) { return d >= 1 && (mk[std::size_t(d % 256) / 64] >> (d % 64) & 1) != 0; };
                                if (has(dw1) || has(dw2)) {
                                        auto const& z = snapz[col][lo / block_size];
                                        std::size_t const r = zdecompress(sbuf, (hi - lo) * 2, z.data(), z.size());
                                        if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                        sb = true;
                                }
                        }
                        // the fresh wins are met when they mark candidates, turn WON (unordered) or may need a correction
                        // (exits with depths, no parity: an inside win in p written over an EXIT_WIN in p - 1)
                        bool const wins_met = mark || !ord || (sb && !par);
                        std::uint8_t const k_un = fwd ? UNKNOWN : CHANGED, k_pw = sb ? EXIT_WIN : CHANGED,
                                           k_cw = wins_met ? cw : CHANGED, k_cw2 = wins_met ? cw2 : CHANGED;
                        // the same cells: White's sweep meets the candidates and the losses, Black's the wins; a code that
                        // no cell acts on fills the rest
                        std::uint8_t const no = eng::NONE, s_cw = wins_met && has_w ? cw : no;
                        std::array<std::uint8_t, 8> const codes = !shared ? std::array<std::uint8_t, 8>{ CHANGED, k_un, cl, cl2, k_cw, k_cw2, k_pw, CHANGED }
                                                                : loss_phase ? std::array<std::uint8_t, 8>{ CHANGED, k_un, cl, cl2, CHANGED, CHANGED, CHANGED, CHANGED }
                                                                : std::array<std::uint8_t, 8>{ s_cw, s_cw, s_cw, s_cw, s_cw, s_cw, sb ? EXIT_WIN : s_cw, s_cw };
                        bool any = false;
                        auto const handle = [&](std::uint64_t q) {
                                std::uint8_t c = cells.get(q);
                                ++n_scan;
                                if (c == CHANGED) { if (loss_phase) { any = true; n_loss += check_loss(own, other, q, ply); } }
                                else if (c == UNKNOWN) { if (fwd && check_loss(own, other, q, ply)) { any = true; ++n_loss; } }
                                else if (loss_phase && (c == cl || c == cl2)) {
                                        any = true;
                                        if (!ord) cells.put(q, LOST);
                                        mark_wins(other, own.position(q), ord ? loss_depth(c) : 0);
                                } else if (win_phase && has_w_any && (c == cw || c == cw2)) {
                                        any = true;
                                        if (!ord) cells.put(q, WON);
                                        else if (sb && !par && has_w && c == cw2 && sbuf[q - lo] == dw1) cells.put(q, cw);
                                        if (mark) retro(own.position(q), [&](std::uint64_t u) { set_changed(other, u); });
                                } else if (win_phase && sb && c == EXIT_WIN) {
                                        int const d = sbuf[q - lo];
                                        if (d != dw1 && d != dw2) return;
                                        any = true;
                                        cells.put(q, d == dw1 ? cw : cw2);                      // final now
                                        if (mark) retro(own.position(q), [&](std::uint64_t u) { set_changed(other, u); });
                                }
                        };
                        wins_written = 0;
                        std::uint64_t und = 0;
                        cells.scan(lo, hi, codes, UNKNOWN, CHANGED, und, handle);
                        undecided_now.fetch_add(und, std::memory_order_relaxed);
                        wins_now.fetch_add(wins_written, std::memory_order_relaxed);
                        scanned_now.fetch_add(n_scan, std::memory_order_relaxed);
                        losses_now.fetch_add(n_loss, std::memory_order_relaxed);
                        new_wins_now.fetch_add(wins_new, std::memory_order_relaxed);
                        if (any) work.store(true, std::memory_order_relaxed);
                });
                if (cut) return false;
                undecided[col] = undecided_now.load();
                wins_into[opp] = wins_now.load();
                idle = work.load() ? 0 : idle + 1;
                // the depths this sweep decides: the side to move's losses in de, the other side's wins in de + 1 (without the
                // parity: in ply - 1 or ply, and ply or ply + 1); a sweep beyond the deepest value only closes the solve
                bool const closing = losses_now + new_wins_now == 0 && (!ord || (par ? de : ply - 1) > max_depth.load());
                n_closing = closing ? n_closing + 1 : 0;
                if (logged) {
                        std::string const plies = closing ? "N/A" : !ord ? "-" : par ? std::format("{}/{}", de, de + 1) : std::format("{}-{}/{}-{}", ply - 1, ply, ply, ply + 1);
                        plog.sweep(ply + 1, own.stm, fwd, plies, scanned_now, losses_now, new_wins_now, seconds_since(ts));
                }
                return true;
        };
        // the driver: the plies in turn, the sweep of the side ply mod 2 (White's at the even plies), its moves and
        // unmoves leading into the other side's table
        while (ord ? ply <= max_depth.load() + 2 : idle != 2) {
                if (saved && saved->due()) rest(std::format("before sweep {}", ply + 1));
                if (ord && (!in_win(ply + 1) || !in_loss(ply))) reduce(std::max(base, par ? (ply - 2) & ~1 : ply - 3));
                Sweeps const before = sweeps;
                if (sweep(table[std::size_t(ply % 2)], table[std::size_t(1 - ply % 2)], ply)) ++ply;
                else { sweeps = before; rest(std::format("before sweep {}", ply + 1)); }
        }
        double const t_sweeps = seconds_since(t1);
        plog.done(ply + 1, n_closing, ord ? max_depth.load() : -1, P * std::uint64_t(n_tables), seconds_since(t0));

        // the output: a cell's value from the cells (the last window), or for WON and LOST from the one snapshot that
        // has it. Unordered: no depths (placeholders until the wdl target writes wdl files only)
        auto const t3 = std::chrono::steady_clock::now();
        std::uint64_t left = 0;
        for (int stm = 0; stm < n_tables; ++stm)
                left += reduce_blocks<std::uint64_t>(policy, P, [&, stm](std::uint64_t lo, std::uint64_t hi) {
                        std::uint64_t n_left = 0;
                        Table const& t = table[std::size_t(stm)];
                        int const col = t.k;
                        std::array<std::uint16_t, block_size> old{};
                        bool any_old = false;
                        for (auto const& sn : snaps) {
                                auto const& z = sn.chunk[std::size_t(col) * NB + lo / block_size];
                                if (z.len == 0) continue;
                                std::array<std::uint8_t, block_size> stage{};
                                char buf[ZSTD_COMPRESSBOUND(block_size)];
                                if (!snap.read_at(buf, z.len, z.off)) { std::cerr << "snapshot: read failed" << std::endl; std::exit(1); }
                                std::size_t const r = zdecompress(stage.data(), hi - lo, buf, z.len);
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                for (std::uint64_t j = 0; j < hi - lo; ++j) {
                                        if (stage[j] == 0) continue;
                                        std::uint8_t const c = std::uint8_t(stage[j] - 1);
                                        if (Z.won(c)) old[j] = win(Z.win_depth(c) + sn.base);
                                        else if (Z.lost(c)) old[j] = loss(Z.loss_depth(c) + sn.base);
                                }
                                any_old = true;
                        }
                        std::array<std::uint16_t, block_size> values;
                        for (std::uint64_t q = lo; q < hi; ++q) {
                                std::uint8_t const c = t[q];
                                std::uint16_t v = 0;
                                if (!ord) {
                                        if (c == WON) v = win(1);
                                        else if (c == LOST) v = loss(2);
                                        else if (c == FRESH_WIN || c == FRESH_LOSS || c == CHANGED) ++n_left;
                                } else if (c == WON || c == LOST) {
                                        v = any_old ? old[q - lo] : 0;
                                        if (v == 0) ++n_left;
                                } else if (c == EXIT_WIN || c == WIN_LATER || c == LOSS_LATER || c == CHANGED) ++n_left;
                                else if (Z.won(c)) v = win(Z.win_depth(c) + base);
                                else if (Z.lost(c)) v = loss(Z.loss_depth(c) + base);
                                if (lent[0]) bytes_sink->put_slot(t.stm, q, v);       // in place: cell q is slot q (a draw too: its cell held a code)
                                else values[q - lo] = v;
                        }
                        if (!lent[0]) sink.put_block(t.stm, g, lo, std::span(values).first(hi - lo));
                        return n_left;
                });
        if (left != 0) { std::cerr << "engine: " << left << " positions left undecided or without a value" << std::endl; std::abort(); }
        std::atomic_ref(g_stats.rounds).fetch_add(seconds_since(t1), std::memory_order_relaxed);
        if (logged)
                std::cout << "engine steps (" << Cells::bits << " bits, " << (n_tables == 1 ? "one table" : "two tables") << ", table " << thousands(store.bytes()) << " bytes): sweeps " << duration(t_sweeps) << " (" << ply << " sweeps, "
                          << forward_sweeps << " forward, " << snaps.size() << " reductions " << duration(t_reduce) << "), output " << duration(seconds_since(t3))
                          << ", snapshot " << thousands(snap_bytes.load()) << " bytes" << std::endl;
}

// a group of a one-sided material that is its own mirror image: the whole material, or all the configurations of one total tempo
bool own_mirror_image(Group const& g) { return g.all || (g.white < 0 && g.only == ~std::uint64_t(0)); }

// ---------------------------------------------------------------- one group: a signed byte per position
//
// The sweeps of the generic engine for the depths of a dtm or dtz build, over the value bytes of src/value_window.hpp: a win is
// a positive byte and a loss its opposite, so a step back turns a loss into a win by its sign.
//
// Pass 0 looks up every move that leaves the group and writes what it knows: a win at once with its depth, also when a
// move inside may still win faster; a loss or a draw only when every move leaves. A depth beyond the window goes to the
// waiting list of its own window. Ply p then sweeps colour p mod 2 and acts on three bytes (of a dtc or dtz, where a win and a
// loss both take any number of plies, those of ply p - 1 and of ply p):
//   a loss of this ply   its predecessors have won, a ply later. A faster win replaces a slower one, unless the position
//                        has a capture: then the move just taken back was not legal, and its win is exact
//   a win of this ply    nothing faster can come any more: its unknown predecessors become candidates
//   a candidate          every move inside to a win that has had its turn: lost, one ply after the slowest of them, or
//                        after the slowest losing move out of the group if that is deeper
// The positions won and lost are counted by depth as they are found (Counts). The counts tell which sweep has work, so
// none is spent on finding that there is nothing left, and which window comes next.
//
// A table of outcomes (Cells::outcomes) is the same without the depths in its cells, the windows and the faster wins: a sweep acts on the
// wins and losses that are new instead of on those of its ply, and makes them old. The counts are those of the new ones, a loss
// in 0 and a win in 1. Five outcomes take two rounds of sweeps, see wdl.hpp; under a K-move rule round 1 counts by the plies.

// What a block of a pass has done; those of a pass add up, in any order
struct Found {
        std::array<Counts, 2> counts;
        std::array<std::int64_t, 2> undecided{};                // the positions that may still be lost
        std::uint64_t scanned = 0, losses = 0, wins = 0, draws = 0;
        SolvedValues::Windows::Lists waiting;
        bool candidates = false, cut = false;                   // some were marked; a stop came before all the blocks were done
        bool beyond = false;                                    // outcomes: a loss beyond the K-move rule
        friend Found operator+(Found a, Found b)
        {
                for (std::size_t k : { 0, 1 }) {
                        if (a.counts[k].size() < b.counts[k].size()) a.counts[k].swap(b.counts[k]);
                        for (auto const& [d, n] : b.counts[k]) a.counts[k][d] += n;
                        a.undecided[k] += b.undecided[k];
                }
                a.scanned += b.scanned;
                a.losses += b.losses;
                a.wins += b.wins;
                a.draws += b.draws;
                if (a.waiting.size() < b.waiting.size()) a.waiting.swap(b.waiting);
                for (auto& [n, places] : b.waiting) a.waiting[n].append_range(places);
                a.candidates |= b.candidates;
                a.cut |= b.cut;
                a.beyond |= b.beyond;
                return a;
        }
};

// A bit for each of 64 cells: does it hold one of the codes? The compiler vectorizes the comparison of the loop, but not the step to bits
inline constexpr std::size_t CELLS_AT_A_TIME = 64;
template<std::size_t N>
std::uint64_t cells_with(values::Code const* cells, std::array<values::Code, N> const& codes)
{
#if defined(__AVX2__)
        auto const half = [&](values::Code const* at) {
                __m256i const c = _mm256_loadu_si256(reinterpret_cast<__m256i const*>(at));
                __m256i any = _mm256_setzero_si256();
                for (values::Code const code : codes) any = _mm256_or_si256(any, _mm256_cmpeq_epi8(c, _mm256_set1_epi8(code)));
                return std::uint64_t(std::uint32_t(_mm256_movemask_epi8(any)));
        };
        return half(cells) | half(cells + 32) << 32;
#else
        std::uint64_t bits = 0;
        for (std::size_t j = 0; j < CELLS_AT_A_TIME; ++j) bits |= std::uint64_t(std::ranges::contains(codes, cells[j])) << j;
        return bits;
#endif
}

// f(q) for the cells of [lo, hi) that hold one of the codes; f may change the cells
template<std::size_t N, class F>
void for_each_code(values::Code const* cells, std::uint64_t lo, std::uint64_t hi, std::array<values::Code, N> const& codes, F const& f)
{
        std::uint64_t q = lo;
        for (; q + CELLS_AT_A_TIME <= hi; q += CELLS_AT_A_TIME)
                for (std::uint64_t m = cells_with(cells + q, codes); m != 0; m &= m - 1) f(q + std::uint64_t(std::countr_zero(m)));
        for (; q < hi; ++q) if (std::ranges::contains(codes, cells[q])) f(q);
}

// The cells of a table, one of two kinds: a signed byte with the depth in it, or the three or four bits of an outcome (wdl::Cells)
struct ByteCells {
        using Code = values::Code;
        using Held = std::vector<Code, HugePages<Code>>;
        static constexpr bool outcomes = false, two_rounds = false;     // whether there are no depths
        static constexpr values::Code at_least_draw = values::at_least_draw;
        static constexpr int bits = 8;
        static constexpr Code drawn = values::drawn;
        static constexpr std::size_t held_size(std::uint64_t positions) { return positions; }
        Code* cells = nullptr;

        // the sink's own cells, if it has these and the whole material is one group; else none
        static std::array<ByteCells, 2> lend(DepthSink<std::uint16_t>& sink, Group const& g, int tables)
        {
                auto* const bytes = dynamic_cast<ByteSink*>(&sink);
                auto const m = bytes ? bytes->lend(g, tables) : std::array<std::uint8_t*, 2>{};
                return { ByteCells{ reinterpret_cast<Code*>(m[0]) }, ByteCells{ reinterpret_cast<Code*>(m[1]) } };
        }
        static bool one_table(DepthSink<std::uint16_t> const& sink) { return dynamic_cast<ByteSink const*>(&sink) != nullptr; }

        Code get(std::uint64_t q) const { return std::atomic_ref(cells[q]).load(std::memory_order_relaxed); }
        void put(std::uint64_t q, Code c) const { std::atomic_ref(cells[q]).store(c, std::memory_order_relaxed); }
        bool cas(std::uint64_t q, Code& from, Code to) const { return std::atomic_ref(cells[q]).compare_exchange_weak(from, to, std::memory_order_relaxed); }
        std::span<std::byte> bytes(std::uint64_t positions) const { return std::as_writable_bytes(std::span(cells, positions)); }
        // the first values of a block, in order
        struct Writer {
                Code* cells;
                void operator()(std::uint64_t q, Code c) const { cells[q] = c; }
        };
        Writer writer() const { return { cells }; }
        template<std::size_t N, class F>
        void for_each_code(std::uint64_t lo, std::uint64_t hi, std::array<Code, N> const& codes, F const& f) const { ::for_each_code(cells, lo, hi, codes, f); }
};

#include "wdl.hpp"

template<class Cells, class ExecutionPolicy>
void solve_group_signed(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy, bool alone)
{
        using rtb::Dir;
        using values::Code;
        values::Ranks const R = ranks_of_metric();
        std::uint64_t const P = g.P, NB = num_blocks(P);

        // The tables: cell q of table[stm] is position q with stm to move (0 White, 1 Black). A one-sided material is its
        // own colour mirror: one set of cells, position q with White to move, which Black's table reads as the mirror image
        // (position()): its moves and unmoves lead to White-to-move positions, cells of the same table. A depth is then acted on
        // once: White's sweep takes the candidates and the losses, Black's the wins.
        // (So is a group of all the configurations of one total tempo, the dtz's.)
        // The cells are the sink's own when the whole material is one group: its values are read from them in place
        constexpr bool outcomes = Cells::outcomes;
        bool const sym = one_sided(g.mi->c) && own_mirror_image(g) && Cells::one_table(sink);
        int const n_tables = sym ? 1 : 2;
        std::array<Cells, 2> lent = Cells::lend(sink, g, n_tables);
        bool const in_place = lent[0].cells != nullptr;
        std::array<typename Cells::Held, 2> held;
        if (!in_place) for (int k = 0; k < n_tables; ++k) { held[std::size_t(k)].resize(Cells::held_size(P)); lent[std::size_t(k)].cells = held[std::size_t(k)].data(); }
        struct Place { Pos p; std::uint64_t gp; };              // a position and its index in the group
        struct Table : Cells {
                Group const* g;
                int stm, k;                                     // the side to move; the table's own data (counts)
                bool both;                                      // the one table of a one-sided material
                Pos at(std::uint64_t q) const { return g->pos(q, k); }             // the position cell q is stored for
                Place position(std::uint64_t q) const                               // the position whose moves and unmoves cell q takes
                {
                        if (!both) return { g->pos(q, stm), q };
                        Pos const p = mirror(g->pos(q, 0));
                        return { p, g->index(p) };
                }
        };
        std::array<Table, 2> const table{ Table{ lent[0], &g, 0, 0, sym }, Table{ lent[sym ? 0 : 1], &g, 1, sym ? 0 : 1, sym } };

        // what is known besides the cells
        auto solved = std::make_unique<SolvedValues>(scratch_dir());
        auto& window = solved->window;
        auto& windows = solved->windows;
        auto& counts = solved->counts;
        if (!R.halved) window = { .overlap = 3, .step = values::Window::ranks - 3 };     // (a sweep takes two depths, and marks one more)
        if (char const* e = std::getenv("EGDB_RTB_WINDOW"); e && *e)    // a smaller window (plies), to test the later ones
                window.step = std::clamp(R.rank(std::atoi(e)) - window.overlap, 1, window.step);
        static int const dir_mode = [] {
                std::string const e = std::getenv("EGDB_RTB_DIR") ? std::getenv("EGDB_RTB_DIR") : "auto";
                return e == "retro" ? 0 : e == "forward" ? 1 : 2;
        }();
        static double const alpha = std::getenv("EGDB_RTB_ALPHA") ? std::atof(std::getenv("EGDB_RTB_ALPHA")) : 2.0;
        Dir const first_dir = dir_mode == 1 ? Dir::forward : Dir::retro;
        struct Sweeps {
                std::array<Dir, 2> dir_next;                    // how a table's sweep finds its candidates: marked, or every unknown cell
                std::array<std::int64_t, 2> undecided;
                std::array<bool, 2> pending{};                  // the other side's last sweep had wins: there may be candidates
                int forward_sweeps = 0, ply = 0, n = 0;
                bool again = false;                             // the next sweep was cut short: with the same directions
                int round = 1;                                  // of a table of five outcomes
                std::array<bool, 2> waiting{};                  // there are candidates for round 2
        };
        Sweeps sweeps{ .dir_next = { first_dir, first_dir }, .undecided = { std::int64_t(P), std::int64_t(P) } };
        std::array<std::vector<std::uint8_t>, 2> done;          // pass 0's finished blocks, and its losses, wins and draws
        std::array<std::array<std::uint64_t, 3>, 2> pass0{};
        for (std::size_t k = 0; k < std::size_t(n_tables); ++k) done[k].assign(NB, 0);
        std::vector<std::uint8_t> finished_part(NB, 0);         // the finished blocks of a sweep that was cut short
        // outcomes under a K-move rule: 2K; else 0. In round 1 the sweeps then go by the plies, and the cells tell the two depths of a ply apart
        int const limit = outcomes && g_metric == Metric::wdlk ? rule_plies() : 0;
        auto const by_plies = [&] { return !outcomes || (limit != 0 && sweeps.round == 1); };

        auto const add = [&](Found&& t) {
                for (std::size_t k : { 0, 1 }) {
                        for (auto const& [v, n] : t.counts[k]) counts[k][v] += n;
                        std::erase_if(counts[k], [](auto const& c) { return c.second == 0; });
                        sweeps.undecided[k] += t.undecided[k];
                }
                for (auto& [n, places] : t.waiting) windows.waiting[n].append_range(places);
        };

        // all of that at rest: between two blocks of pass 0 or before a sweep
        checkpoint::Checkpoint* const saved = alone && in_place ? g_checkpoint : nullptr;
        auto const state = [&](auto& a) {
                a(sweeps, pass0, finished_part);
                solved->state(a);
                for (std::size_t k = 0; k < std::size_t(n_tables); ++k) {
                        a(done[k]);
                        a.bulk(lent[k].bytes(P));
                }
        };
        if (saved && saved->exists()) {
                Phase phase{};
                if (!saved->load([&](auto& a) { a(phase); state(a); })) {
                        std::cout << "the checkpoint is damaged: from the start" << std::endl;
                        saved->remove();
                        for (std::size_t k = 0; k < std::size_t(n_tables); ++k) std::ranges::fill(lent[k].bytes(P), std::byte{});
                        return solve_group_signed<Cells>(g, sink, policy, alone);
                }
        }
        auto const rest = [&](std::string const& where) { save_checkpoint(Phase::solving, where, state); };
        bool const logged = alone && P >= (std::uint64_t(1) << 16);     // (a small group's lines would cost more than its solving)
        rtb::PassLog plog(n_tables, logged);

        // the depths beyond the window that a block of a pass finds, by the window they wait for
        struct Deep {
                std::map<int, SolvedValues::Windows::Block> blocks;
                void write(SolvedValues::Windows& w, std::uint64_t block, std::size_t size, Found& t) const
                {
                        for (auto const& [n, b] : blocks) t.waiting[n].push_back(w.write(block, std::span(b).first(size)));
                }
        };
        auto const value = [](bool wins, int plies) { return wins ? win(plies) : loss(plies); };
        // the byte of a win or a loss now, and its place in a list if it is deep
        auto const code_of = [&]([[maybe_unused]] int stm, bool wins, int plies, std::uint64_t at, Deep& deep) -> Code {
                if constexpr (outcomes) {
                        bool const late = limit != 0 && plies % 2 == (wins && sym ? 1 : stm);           // its turn is ply `plies`, else the one after it
                        return wins ? late ? Cells::late_win : Cells::early_win : late ? Cells::late_loss : Cells::early_loss;
                }
                int const rank = R.rank(plies);
                if (window.has(rank)) return wins ? window.win(rank) : window.loss(rank);
                values::Window const then = window.at(window.waits_in(rank));
                deep.blocks.try_emplace(then.n).first->second[at] = wins ? then.win(rank) : then.loss(rank);
                return wins ? values::deep_win : values::deep_loss;
        };

        // pass 0, table by table
        auto const t0 = std::chrono::steady_clock::now();
        // an exit into a finished material: its outcome first, its depth only where it counts. (Not with the final files
        // decoded in memory: there a lookup has both in one)
        bool const staged = !g_dep && !g_inputs_in_memory;
        for (int stm = 0; stm < n_tables; ++stm) {
                Table const& t = table[std::size_t(stm)];
                std::size_t const col = std::size_t(t.k);
                auto const tp = std::chrono::steady_clock::now();
                std::vector<std::uint8_t>& finished = done[col];
                auto const pass0_block = [&](std::uint64_t lo, std::uint64_t hi) -> Found {
                        Found tally;
                        if (finished[lo / block_size] || (saved && saved->due())) return tally;
                        Deep deep;
                        auto write = t.writer();
                        std::vector<std::pair<Move, Outcome>> exits;
                        std::array<std::uint32_t, 1024> near{};         // the counts of the values below 1024
                        std::int64_t decided = 0;
                        g.for_each_position(lo, hi, t.k, [&](std::uint64_t id, Pos const& p) {
                                auto const put = [&](bool wins, int plies) {
                                        if (outcomes && limit == 0) plies = wins;
                                        ++(wins ? tally.wins : tally.losses);
                                        std::uint16_t const v = value(wins, plies);
                                        if (v < near.size()) ++near[v]; else ++tally.counts[col][v];
                                        write(id, code_of(t.stm, wins, plies, id - lo, deep));
                                        ++decided;
                                };
                                bool drawn = false;
                                int wn = INF, l = 0;
                                Outcome best = outcome::lost;   // of the moves out, if only the outcomes count
                                auto const see = [&](std::uint16_t x) {
                                        if (is_win(x)) wn = std::min(wn, plies(x));
                                        else if (is_loss(x)) l = std::max(l, plies(x));
                                        else drawn = true;
                                };
                                exits.clear();
                                auto const [any, in] = ludi_moves::for_each_exit(p, men_inside(), [&](Move const& mv) {
                                        if constexpr (outcomes) {
                                                if (wn < INF) return;
                                                Outcome const w = next_wdl(p, mv);
                                                best = std::max(best, Outcome(-w));
                                                if (w == outcome::lost) wn = 1; else drawn |= w != outcome::won;
                                                return;
                                        }
                                        // a man move inside the material leads to a group in the sink, the others to files
                                        if (!staged || (mv.captured.empty() && !is_promotion(p, mv)) || wins_at_once(p, mv)) see(move_value(p, mv));
                                        else exits.push_back({ mv, probe_file_wdl(mv.next) });
                                });
                                // the depths of the wins if there are any, of the losses only if every move loses
                                bool won = false;
                                for (auto const& [mv, w] : exits) { won |= w < 0; drawn |= w == outcome::drawn; }
                                if (won) { for (auto const& [mv, w] : exits) if (w < 0) see(move_value_of_outcome(p, mv, w)); }
                                else if (wn == INF && !drawn && !in) for (auto const& [mv, w] : exits) see(move_value_of_outcome(p, mv, w));
                                if (!any) put(GIVEAWAY, 0);                     // no move: the objective's end of the game
                                else if (wn < INF) put(true, wn);               // (with a move inside: perhaps faster)
                                else if (drawn) {
                                        Code c = in ? Cells::at_least_draw : Cells::drawn;
                                        if constexpr (outcomes) {
                                                if (best == outcome::cursed) c = Cells::at_least_cursed;
                                                if (best == outcome::blessed) c = Cells::at_least_blessed;
                                        }
                                        write(id, c);
                                        tally.draws += !in;
                                        ++decided;
                                }
                                else if (!in) put(false, outcomes ? 1 : l);     // else unknown: its exits, if any, all lose
                        });
                        for (std::size_t v = 0; v < near.size(); ++v) if (near[v] != 0) tally.counts[col][std::uint16_t(v)] = near[v];
                        tally.undecided[col] = -decided;
                        deep.write(windows, col * NB + lo / block_size, hi - lo, tally);
                        finished[lo / block_size] = 1;
                        return tally;
                };
                for (;;) {
                        Found tally = reduce_blocks<Found>(policy, P, pass0_block);
                        for (std::size_t k = 0; std::uint64_t const n : { tally.losses, tally.wins, tally.draws }) pass0[col][k++] += n;
                        add(std::move(tally));
                        auto const n = std::uint64_t(std::ranges::count(finished, std::uint8_t(1)));
                        if (n == NB) break;
                        rest(std::format("pass 0 of {}, {} of {} blocks", t.stm == 0 ? "White" : "Black", n, NB));
                }
                plog.pass0(t.stm, P, pass0[col][0], pass0[col][1], pass0[col][2], seconds_since(tp));
        }
        std::atomic_ref(g_stats.pass0).fetch_add(seconds_since(t0), std::memory_order_relaxed);
        auto const t1 = std::chrono::steady_clock::now();

        // Ply p of side stm: it acts on the losses of the depth of its own parity at p or p - 1, and the wins likewise. White
        // (the even plies) has its losses of depth p and Black its wins of depth p (giveaway, its wins in 0 first: the other
        // way round), so a loss in d of one side marks the other's wins in d + 1 for its next sweep, and a win in d its
        // candidates, checked in its next sweep for d + 1.
        // Without the parity both sides have losses and wins of every depth, and ply p acts on those of p - 1 and of p: they rest
        // on the other side's of p - 2 and p - 1, the ones of ply p - 1. So a ply is one sweep here too
        auto const losses_now = [&](int stm) { return (stm == 0) == (WIN_PARITY == 1); };
        auto const loss_depth = [&](int stm, int ply) { return !R.halved || losses_now(stm) ? ply : ply - 1; };      // the deepest of them
        auto const win_depth = [&](int stm, int ply) { return R.halved && losses_now(stm) ? ply - 1 : ply; };
        int const extra_ply = R.halved ? 0 : 1;                                // and as many depths before it
        // the sweep of side stm that acts on a win or a loss
        auto const turn = [&](int stm, bool wins, int plies) { return !by_plies() ? sweeps.ply + (sweeps.ply + stm) % 2 : !R.halved ? plies + (plies + stm) % 2 : plies + (losses_now(stm) == wins); };

        // to a later window: the finished depths to the scratch file, the last rank of this one along, the waiting list in
        double t_window = 0;
        [[maybe_unused]] auto const go_to = [&](int n) {
                if constexpr (!outcomes) {
                auto const tr = std::chrono::steady_clock::now();
                values::Window const old = window, now = window.at(n);
                auto& left = windows.leave(old.n, std::uint64_t(n_tables) * NB);
                for (int k = 0; k < n_tables; ++k)
                        for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                                SolvedValues::Windows::Block out{};
                                bool any = false;
                                Code* const cells = table[std::size_t(k)].cells;
                                for (std::uint64_t q = lo; q < hi; ++q) {
                                        Code const c = cells[q];
                                        if (!(values::is_win(c) || values::is_loss(c)) || old.finished(c)) continue;
                                        int const rank = old.rank(c);
                                        bool const live = rank > now.first();
                                        if (!live) { out[q - lo] = c; any = true; }
                                        Code const to = live ? now.win(rank) : values::fastest;
                                        cells[q] = c > 0 ? to : Code(-to);
                                }
                                std::uint64_t const block = std::uint64_t(k) * NB + lo / block_size;
                                if (any) left[block] = windows.write(block, std::span(out).first(hi - lo));
                        });
                window = now;
                if (auto const list = windows.waiting.extract(n); !list.empty()) {
                        // a position that has found a faster win since is counted there
                        auto const lay = [&](SolvedValues::Windows::Place const& p) {
                                Found tally;
                                std::size_t const k = p.block / NB;
                                std::uint64_t const lo = p.block % NB * block_size, size = std::min(block_size, P - lo);
                                SolvedValues::Windows::Block b;
                                windows.read(p, b);
                                Code* const cells = table[k].cells + lo;
                                for (std::size_t j = 0; j < size; ++j) {
                                        if (b[j] == 0) continue;
                                        if (cells[j] == (b[j] > 0 ? values::deep_win : values::deep_loss)) cells[j] = b[j];
                                        else --tally.counts[k][b[j] > 0 ? win(R.win_plies(now.rank(b[j]))) : loss(R.loss_plies(now.rank(b[j])))];
                                }
                                return tally;
                        };
                        auto const& places = list.mapped();
                        add(std::transform_reduce(policy, places.begin(), places.end(), Found{}, std::plus<>{}, lay));
                }
                t_window += seconds_since(tr);
                }
        };

        // the sweep of one side at a ply: its own table, and the other side's, which its moves and unmoves lead into. false:
        // cut short by a stop. It is then run again, for what is left of it: what it has marked it marks again, the same, or has left behind
        auto const sweep = [&](Table const& own, Table const& other, int const ply) -> bool {
                bool const loss_phase = !sym || own.stm == 0, win_phase = !sym || own.stm == 1;
                std::size_t const col = std::size_t(own.k), opp = std::size_t(other.k);
                bool const plies_count = by_plies();
                int const extra = plies_count ? extra_ply : 0;
                int const de = !plies_count ? 0 : loss_depth(own.stm, ply), dw = !plies_count ? 1 : win_depth(own.stm, ply);
                auto const count = [&](bool wins, int d) {
                        auto const at = d < 0 ? counts[col].end() : counts[col].find(value(wins, d));
                        return at == counts[col].end() ? std::int64_t(0) : at->second;
                };
                auto const count_now = [&](bool wins, int d) { return count(wins, d) + (extra != 0 ? count(wins, d - extra) : 0); };
                std::int64_t const n_loss = loss_phase ? count_now(false, de) : 0, n_win = win_phase ? count_now(true, dw) : 0;
                auto const lost_in = [&](int d) { return d < 0 ? values::candidate : window.loss(R.rank(d)); };
                auto const won_in = [&](int d) { return d < 0 ? values::candidate : window.win(R.rank(d)); };
                // what it acts on (1: of the depth before)
                Code lost, won, lost1, won1;
                if constexpr (!outcomes) { lost = lost_in(de); won = won_in(dw); lost1 = lost_in(de - extra); won1 = won_in(dw - extra); }
                else if (sweeps.round == 2) { lost = Cells::new_blessed; won = Cells::new_cursed; lost1 = won1 = values::candidate; }
                else if (!plies_count) { lost = Cells::new_loss; won = Cells::new_win; lost1 = won1 = values::candidate; }
                else { lost = Cells::late_loss; won = Cells::late_win; lost1 = ply == 0 ? values::candidate : Code(Cells::early_loss); won1 = ply == 0 ? values::candidate : Code(Cells::early_win); }
                // the wins of the other side that nothing can make faster any more, a code beyond the fastest win if there are none.
                // Of outcomes without plies to count every win, the new ones too
                int due;
                if constexpr (outcomes) due = sweeps.round == 2 ? Cells::cursed : plies_count ? Cells::last_win : Cells::new_win;
                else due = !R.halved ? (ply == 0 ? values::fastest + 1 : window.win(ply - 1)) : ply <= WIN_PARITY ? values::fastest + 1 : window.win(R.rank(ply - 1 - WIN_PARITY));
                if (dir_mode == 2 && win_phase && !sweeps.again) sweeps.dir_next[opp] = double(sweeps.undecided[opp]) < alpha * double(n_win) ? Dir::forward : Dir::retro;
                bool const mark = sweeps.dir_next[opp] == Dir::retro && n_win != 0;
                bool const check = loss_phase && sweeps.pending[col], fwd = check && sweeps.dir_next[col] == Dir::forward;
                auto const swept = [&](bool candidates) {
                        if (loss_phase) sweeps.pending[col] = false;
                        if (win_phase && n_win != 0 && (!mark || candidates)) sweeps.pending[opp] = true;
                        if (!plies_count && loss_phase) counts[col].erase(loss(0));
                        if (!plies_count && win_phase) counts[col].erase(win(1));
                        sweeps.again = false;
                        if (saved) std::ranges::fill(finished_part, std::uint8_t(0));
                };
                if (!check && !mark && n_loss == 0 && !(outcomes && n_win != 0)) { swept(false); return true; }   // the other side's next sweep looks at every unknown cell
                auto const ts = std::chrono::steady_clock::now();
                Found tally = reduce_blocks<Found>(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        Found t;
                        if (saved && finished_part[lo / block_size]) return t;
                        if (saved && saved->stopping()) { t.cut = true; return t; }
                        Deep deep;
                        std::array<std::int32_t, 256> replaced{};               // the other side's slower wins that a faster one replaced, by byte
                        std::array<std::int64_t, 2> n_marked{}, n_lost{};       // of a loss in de, and in de - 1
                        std::int64_t open = 0;
                        bool beyond = false;                                    // a loss beyond the rule: a candidate of round 2
                        [[maybe_unused]] std::int64_t late_replaced = 0;
                        // Whether a win c can be that of a capture in pass 0, so that a faster one is none of this position's: of a dtm any,
                        // of the others only the first beyond the rule, as a capture to a lost position wins in 1
                        [[maybe_unused]] auto const perhaps_by_capture = [&](Code c) {
                                if (!exits_end_count()) return c >= values::deep_win;
                                return rule_plies() != 0 && (c == values::deep_win || (c > values::deep_win && R.win_plies(window.rank(c)) == rule_plies() + 1));
                        };
                        // a loss in de - i: its predecessors have won
                        auto const mark_wins = [&](Place const& w, int i) {
                                if constexpr (outcomes) {
                                        bool const cursed = plies_count && de - i + 1 > limit;           // beyond the rule: left to round 2
                                        Code const marked = sweeps.round == 2 ? Cells::new_cursed : cursed ? Cells::at_least_cursed : !plies_count ? Cells::new_win : i == 0 ? Cells::late_win : Cells::early_win;
                                        ludi_moves::for_each_predecessor_inside(g, w.p, w.gp, men_inside(), [&](std::uint64_t u) {
                                                Code c = other.get(u);
                                                while (c >= values::candidate && c < marked) {
                                                        if constexpr (Cells::two_rounds) if ((c == Cells::at_least_cursed || c == Cells::at_least_blessed) && ludi_moves::has_capture(other.at(u))) return;
                                                        if (!other.cas(u, c, marked)) continue;
                                                        open += c == values::unknown || c == values::candidate;
                                                        if (cursed) return;
                                                        ++n_marked[std::size_t(i)];
                                                        t.wins += c < Cells::late_win;
                                                        late_replaced += c == Cells::late_win;          // (by an early one)
                                                        return;
                                                }
                                        });
                                        return;
                                }
                                Code const marked = window.win(R.rank(de - i + 1));
                                ludi_moves::for_each_predecessor_inside(g, w.p, w.gp, men_inside(), [&](std::uint64_t u) {
                                        Code c = other.get(u);
                                        while (c >= values::candidate && c < marked) {
                                                if (perhaps_by_capture(c) && ludi_moves::has_capture(other.at(u))) return;
                                                if (!other.cas(u, c, marked)) continue;
                                                ++n_marked[std::size_t(i)];
                                                if (c > values::deep_win) ++replaced[std::size_t(c)];
                                                t.wins += c < values::deep_win;
                                                open += c == values::unknown || c == values::candidate;
                                                return;
                                        }
                                });
                        };
                        auto const mark_candidates = [&](Place const& w) {
                                ludi_moves::for_each_predecessor_inside(g, w.p, w.gp, men_inside(), [&](std::uint64_t u) {
                                        Code c = other.get(u);
                                        while (c == values::unknown) if (other.cas(u, c, values::candidate)) { t.candidates = true; return; }
                                });
                        };
                        auto const check_loss = [&](std::uint64_t q, Code c) {
                                Place const w = own.position(q);
                                int slowest = values::fastest;
                                bool const all = ludi_moves::all_successors_inside(g, w.p, w.gp, men_inside(), [&](std::uint64_t u) {
                                        int const s = other.get(u);
                                        slowest = std::min(slowest, s);
                                        return s >= due;
                                });
                                if (!all) {
                                        // one table: another thread may have marked this cell won meanwhile (a move of it leads to a loss)
                                        if (c == values::candidate) while (!own.cas(q, c, values::unknown) && c == values::candidate) {}
                                        return;
                                }
                                // the moves out all lose (else pass 0 had written a win or a draw)
                                if constexpr (outcomes) {
                                        // under a K-move rule in de, or in de - 1 if no move leads to a late win of the last pass
                                        int const i = plies_count && slowest != Cells::last_win;
                                        if (plies_count && de - i > limit) { own.put(q, values::candidate); beyond = true; return; }
                                        own.put(q, sweeps.round == 2 ? Cells::blessed : Cells::loss);
                                        ++t.losses;
                                        if (plies_count) ++n_lost[std::size_t(i)];
                                        mark_wins(w, i);
                                        return;
                                }
                                ++t.losses;
                                int e = R.win_plies(window.rank(slowest)) + 1;
                                ludi_moves::for_each_quiet_exit(w.p, men_inside(), [&](Move const& mv) { e = std::max(e, plies(move_value(w.p, mv))); });
                                own.put(q, code_of(own.stm, false, e, q - lo, deep));
                                if (int const i = de - e; i >= 0 && i <= extra) { ++n_lost[std::size_t(i)]; mark_wins(w, i); } else ++t.counts[col][loss(e)];
                        };
                        auto const handle = [&](std::uint64_t q) {
                                ++t.scanned;
                                Code const c = own.get(q);
                                if (c == values::candidate || c == values::unknown) { if (check) check_loss(q, c); }
                                else if (loss_phase && (c == lost || c == lost1)) {
                                        if constexpr (outcomes) own.put(q, sweeps.round == 2 ? Cells::blessed : Cells::loss);
                                        mark_wins(own.position(q), c == lost ? 0 : 1);
                                }
                                else if (win_phase && (c == won || c == won1)) {
                                        if constexpr (outcomes) own.put(q, sweeps.round == 2 ? Cells::cursed : plies_count && c == won ? Cells::last_win : Cells::win);
                                        if (mark) mark_candidates(own.position(q));
                                }
                                else if constexpr (outcomes) if (win_phase && plies_count && c == Cells::last_win) own.put(q, Cells::win);
                        };
                        // the codes it stops at: a candidate also stands for what it need not look for
                        auto const either = [](bool any, Code c) { return any ? c : values::candidate; };
                        Code const c1 = either(n_loss != 0, lost), c2 = either(mark, won), c3 = either(n_loss != 0, lost1), c4 = either(mark, won1);
                        auto const scan = [&](auto... codes) { own.for_each_code(lo, hi, std::array<Code, sizeof...(codes)>{ codes... }, handle); };
                        if constexpr (outcomes) {
                                Code const none = loss_phase ? values::candidate : won;
                                scan(none, n_loss != 0 ? lost : none, n_loss != 0 && lost1 != values::candidate ? lost1 : none, win_phase ? won : none, win_phase && won1 != values::candidate ? won1 : none,
                                     win_phase && plies_count ? Code(Cells::last_win) : none, fwd ? values::unknown : none);
                        }
                        else if (extra != 0) {
                                if (fwd) scan(values::candidate, c1, c2, c3, c4, values::unknown);
                                else if (loss_phase) scan(values::candidate, c1, c2, c3, c4);
                                else scan(won, won1 == values::candidate ? won : won1);
                        }
                        else if (fwd) scan(values::candidate, c1, c2, values::unknown);
                        else if (!sym) scan(values::candidate, c1, c2);
                        else if (loss_phase) scan(values::candidate, c1);
                        else scan(won);
                        if (n_marked[0] + n_marked[1] != 0) {
                                for (int i : { 0, 1 })
                                        if (n_marked[std::size_t(i)] != 0) t.counts[opp][win_value(de - i + 1)] += n_marked[std::size_t(i)];
                                if (!outcomes) for (int c = values::deep_win + 1; c <= values::fastest; ++c)
                                        if (replaced[std::size_t(c)] != 0) t.counts[opp][win_value(R.win_plies(window.rank(c)))] -= replaced[std::size_t(c)];
                        }
                        if (late_replaced != 0) t.counts[opp][win_value(de + 1)] -= late_replaced;
                        t.beyond |= beyond;
                        for (int i : { 0, 1 })
                                if (n_lost[std::size_t(i)] != 0) t.counts[col][loss(de - i)] += n_lost[std::size_t(i)];
                        t.undecided[opp] -= open;
                        t.undecided[col] -= std::int64_t(t.losses);
                        deep.write(windows, col * NB + lo / block_size, hi - lo, t);
                        if (saved) finished_part[lo / block_size] = 1;
                        return t;
                });
                bool const cut = tally.cut, candidates = tally.candidates;
                sweeps.waiting[col] |= tally.beyond;
                std::uint64_t const scanned = tally.scanned, losses = tally.losses, wins = tally.wins;
                add(std::move(tally));
                if (cut) {                                      // what has been marked stays marked
                        sweeps.again = true;
                        sweeps.pending[opp] |= candidates;
                        return false;
                }
                swept(candidates);
                ++sweeps.n;
                sweeps.forward_sweeps += fwd;
                if (logged) plog.sweep(outcomes ? sweeps.n : ply + 1, own.stm, fwd, !plies_count ? "-" : R.halved || de == 0 ? std::format("{}/{}", de, de + 1) : std::format("{}-{}/{}-{}", de - 1, de, de, de + 1),
                                       scanned, losses, wins, seconds_since(ts));
                return true;
        };

        // the first ply from sweeps.ply on that has work: candidates, or a loss or a win whose turn it is; -1: none
        auto const next_ply = [&] {
                int best = std::numeric_limits<int>::max();
                for (Table const& t : table) {
                        std::size_t const k = std::size_t(t.k);
                        bool const loss_phase = !sym || t.stm == 0, win_phase = !sym || t.stm == 1;
                        if (loss_phase && sweeps.pending[k]) best = std::min(best, sweeps.ply + (sweeps.ply + t.stm) % 2);
                        for (auto at = !by_plies() ? counts[k].begin() : counts[k].lower_bound(loss(std::max(sweeps.ply - 1, 0))); at != counts[k].end(); ++at) {
                                bool const wins = is_win(at->first);
                                if (!(wins ? win_phase : loss_phase)) continue;
                                int const ply = turn(t.stm, wins, plies(at->first));
                                if (ply >= sweeps.ply) { best = std::min(best, ply); break; }
                        }
                }
                return best == std::numeric_limits<int>::max() ? -1 : best;
        };
        // round 2 of five outcomes: the cursed wins and the blessed losses, from what pass 0 and round 1 have left for it
        auto const go_to_round_2 = [&] {
                if constexpr (outcomes) {
                        sweeps.round = 2;
                        for (Counts& c : counts) c.clear();
                        for (int k = 0; k < n_tables; ++k) {
                                Table const& t = table[std::size_t(k)];
                                Found f = reduce_blocks<Found>(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                                        Found n;
                                        auto const turn_into = [&](Code from, Code to) {
                                                std::int64_t m = 0;
                                                t.for_each_code(lo, hi, std::array{ from }, [&](std::uint64_t q) { t.put(q, to); ++m; });
                                                return m;
                                        };
                                        turn_into(Cells::last_win, Cells::win);
                                        n.wins = std::uint64_t(turn_into(Cells::at_least_cursed, Cells::new_cursed));
                                        // its moves inside may all lose already; with a capture it has none
                                        t.for_each_code(lo, hi, std::array{ Code(Cells::at_least_blessed) }, [&](std::uint64_t q) {
                                                bool const captures = ludi_moves::has_capture(t.at(q));
                                                t.put(q, captures ? Code(Cells::new_blessed) : values::candidate);
                                                n.losses += captures;
                                                n.candidates |= !captures;
                                        });
                                        t.for_each_code(lo, hi, std::array{ values::unknown, values::candidate }, [&](std::uint64_t) { ++n.undecided[0]; });
                                        return n;
                                });
                                if (f.wins != 0) counts[std::size_t(k)][win(1)] = std::int64_t(f.wins);
                                if (f.losses != 0) counts[std::size_t(k)][loss(0)] = std::int64_t(f.losses);
                                sweeps.undecided[std::size_t(k)] = f.undecided[0];
                                sweeps.pending[std::size_t(k)] |= f.candidates || sweeps.waiting[std::size_t(k)];
                        }
                }
        };
        for (int ply; (ply = next_ply()) >= 0 || (Cells::two_rounds && sweeps.round == 1);) {
                if (Cells::two_rounds && sweeps.round == 1 && (ply < 0 || (limit != 0 && ply > limit + 1))) { go_to_round_2(); continue; }
                sweeps.ply = ply;
                if (saved && saved->due()) rest(std::format("before sweep {}", ply + 1));
                int const stm = ply % 2;
                // the window that has every depth of this sweep, the wins it marks too: by way of the waiting lists before it
                if (int const top = R.rank(loss_depth(stm, ply) + 1); !outcomes && !window.has(top)) {
                        int const low = std::min(R.rank(loss_depth(stm, ply) - extra_ply), R.rank(win_depth(stm, ply) - extra_ply)), to = (low - 1) / window.step;
                        while (window.n < to) go_to(windows.waiting.empty() ? to : std::min(to, windows.waiting.begin()->first));
                        continue;                                       // the lists may have shown that there is nothing to do
                }
                if (sweep(table[std::size_t(stm)], table[std::size_t(1 - stm)], ply)) sweeps.ply = ply + 1;
                else rest(std::format("in sweep {}", ply + 1));
        }
        double const t_sweeps = seconds_since(t1);
        int longest = -1;
        if (!outcomes) for (Counts const& c : counts) if (!c.empty()) longest = std::max(longest, plies(c.rbegin()->first));
        plog.done(sweeps.n + 1, 0, longest, P * std::uint64_t(n_tables), seconds_since(t0));
        std::atomic_ref(g_stats.rounds).fetch_add(seconds_since(t1), std::memory_order_relaxed);
        if (logged && outcomes) std::cout << "engine (" << Cells::bits << " bits, " << (sym ? "one table" : "two tables") << "): " << sweeps.n << " passes, " << sweeps.forward_sweeps << " forward, " << duration(t_sweeps) << std::endl;
        else if (logged)
                std::cout << "engine steps (signed bytes, " << (n_tables == 1 ? "one table" : "two tables") << ", table " << thousands(P * std::uint64_t(n_tables)) << " bytes): sweeps " << duration(t_sweeps) << " (" << sweeps.n << " sweeps, "
                          << sweeps.forward_sweeps << " forward), " << window.n + 1 << (window.n == 0 ? " window" : " windows") << " (" << duration(t_window) << "), snapshots " << thousands(windows.bytes()) << " bytes" << std::endl;

        // the values: the sink reads them from the cells it has lent, or takes them block by block
        if (in_place) {
                if constexpr (!outcomes) dynamic_cast<ByteSink&>(sink).solved(std::move(solved));
                return;
        }
        for (int k = 0; k < n_tables; ++k)
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        std::array<std::uint16_t, block_size> v;
                        auto const out = std::span(v).first(hi - lo);
                        if constexpr (outcomes) for (std::uint64_t q = lo; q < hi; ++q) out[q - lo] = wdl::value(Cells::outcome(lent[std::size_t(k)].get(q)));
                        else {
                                solved->depths(k, NB, table[std::size_t(k)].cells, lo, out);
                                std::ranges::transform(out, out.begin(), [](std::uint16_t d) { return from_depth(d); });
                        }
                        sink.put_block(k, g, lo, out);
                });
}

template<class ExecutionPolicy>
void solve_group(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy, bool alone = true)
{
        if (dynamic_cast<wdl::SinkOf<wdl::ThreeOutcomes>*>(&sink)) solve_group_signed<wdl::Cells<wdl::ThreeOutcomes>>(g, sink, policy, alone);
        else if (dynamic_cast<wdl::SinkOf<wdl::FiveOutcomes>*>(&sink)) solve_group_signed<wdl::Cells<wdl::FiveOutcomes>>(g, sink, policy, alone);
        else if (g_eng.signed_bytes()) solve_group_signed<ByteCells>(g, sink, policy, alone);
        else if (g_eng.bits == 3) solve_group_engine<eng::Bits3>(g, sink, policy, g_eng, alone);
        else if (g_eng.bits == 4) solve_group_engine<eng::Nibbles>(g, sink, policy, g_eng, alone);
        else solve_group_engine<eng::Bytes>(g, sink, policy, g_eng, alone);
}

// ---------------------------------------------------------------- one material

std::uint64_t g_mem_mb = 0;                                     // the job's memory claim in MB (0: none)

bool g_group_files = true;                                      // the depth sink: group files (false: the material in RAM)
bool g_byte_sink = true;                                        // the material in RAM: the 8-bit sink (false: the 16-bit array)
bool g_sink_auto = true;                                        // choose the sink by the memory claim

// the memory a build of c needs. Rung 0 keeps the material's 16-bit values in RAM (the array sink, both sides to
// move), rung 1 only the current group's (the group sink); both hold the largest group's bit planes and level lists,
// and in scan mode also its value array
// the probe files a build of c maps (the .dtm of every material it can reach): their pages count in the resident set as
// they are touched. An upper bound before they exist: a quarter byte per position (RePair stores 8-piece dtm tables
// in well under that)
std::uint64_t input_bytes(Material c)
{
        std::uint64_t inputs = 0;               // the dependency files compress less (no don't-cares): half a byte per position
        for (Material const s : successors_of(c)) inputs += std::uint64_t(sides(s)) * mat_index(s).size / (g_dep && !exits_end_count() ? 2 : 4);
        return inputs;
}

MemoryNeed memory_need(Material c)
{
        MemoryNeed m;
        MatIndex const& mi = mat_index(c);
        auto const groups = groups_of(c);
        m.slots = mi.size;
        for (auto const& g : groups) m.add(g);
        // a one-sided material: one side's positions; one table in the engine when it is solved whole (see solve_group_engine)
        bool const one = one_sided(c), one_table = one && g_byte_sink && (g_metric != Metric::dtc || g_eng.signed_bytes()) && g_eng.bits == 8 && std::ranges::all_of(groups, own_mirror_image);
        if (one) m.positions = m.slots;
        std::uint64_t const T = (one_table ? 1 : 2) * m.max_group;
        // 10 bit planes (has a move inside, every exit loses, exits lost by now, won, lost, four frontiers, candidates); the level
        // lists with pass 0's per-block entries while they are merged (8 + 4 bytes per entry, at most one per position
        // and side to move counted); the scan mode's value array; the groups' own memory (MemoryNeed::meta)
        // the engine: the table (bits per cell) and its snapshots (compressed; an eighth of a byte per cell allowed)
        // The table is the bytes sink's planes when they are lent (ByteSink::lend: the material one group, byte cells),
        // then counted once, in sink_bytes
        bool const whole = groups.size() == 1 && groups[0].all && groups[0].P == mi.size;
        bool const lent = g_byte_sink && g_eng.bits == 8 && g_eng.ordered && whole && (!one || one_table);
        bool const outcomes = only_outcomes();          // the engine's table is the sink, and there is nothing else
        std::uint64_t const engine = outcomes ? (whole ? 0 : 2 * wdl::bytes_of(m.max_group)) : (lent ? 0 : (T * std::uint64_t(g_eng.bits) + 7) / 8) + T / 8;
        // the probe files at the end, at least a sub-table at a time (rpvf::pair_wide): RePair's tables (96 MB) and a table of
        // 64 MB per thread, its sequence (a byte per position), the don't-care bits, the pages of the sub-table (at
        // most a byte per position). The dependency file's sub-tables come first, the same, without don't-care bits
        m.table = ((96 + 64 * std::uint64_t(std::max(1u, std::thread::hardware_concurrency()))) << 20) + 2 * mi.size;
        std::uint64_t const writing = m.table + std::uint64_t(sides(c)) * mi.size / 8;
        // the memory-mapped files count in the resident set as their pages are touched: the inputs (the probe files of
        // the materials the moves lead into) and, at rung 1, the group-order files of the material itself (read by the
        // lookups into earlier groups and by the final pass)
        std::uint64_t const inputs = input_bytes(c);
        std::uint64_t const sink_bytes = outcomes ? std::uint64_t(sides(c)) * wdl::bytes_of(mi.size) : (g_byte_sink ? 2 * mi.size : 4 * mi.size) / (one && g_byte_sink ? 2 : 1);   // the sides it holds
        m.spare = writing > engine ? writing - engine : 0;
        m.rung0 = FIXED_BYTES + m.meta(false) + inputs + sink_bytes + std::max(engine, writing);
        m.rung1 = FIXED_BYTES + m.meta(true) + inputs + 2 * T + 2 * m.positions + std::max(engine, writing);
        return m;
}

// the bytes the inputs of a build may take in memory: what writing the files needs more than the engine, and what the claim
// (without one, three quarters of the machine's memory) leaves
std::uint64_t input_room(MemoryNeed const& need)
{
        std::uint64_t const claim = g_mem_mb != 0 ? g_mem_mb << 20 : physical_bytes() / 4 * 3, used = g_group_files ? need.rung1 : need.rung0;
        return need.spare + (claim > used ? claim - used : 0);
}

std::uint64_t g_slice = 0;                                      // the most positions of a slice and side to move, about (0: no slices)

// The same for a build in slices: the largest slice's values and what compressing it takes, the solver's tables of a configuration per
// thread, and the grammars and indexes of the files. What later slices ask for has the memory left over, or a scratch file
std::uint64_t slices_largest(slices::Slices const& cut)
{
        std::uint64_t largest = 0;
        for (std::uint64_t n = 0; n < cut.number(); ++n) largest = std::max(largest, cut.size(n));
        return largest;
}
std::uint64_t slices_need(Material c, slices::Slices const& cut)
{
        std::uint64_t const largest = slices_largest(cut);
        std::uint64_t const values = only_outcomes() ? 2 * wdl::bytes_of(largest) : 2 * largest;
        std::uint64_t const tables = 2 * std::uint64_t(g_threads) * mat_index(c).kings(), indexes = 2 * std::uint64_t(sides(c)) * mat_index(c).size / 500;
        std::uint64_t const writing = ((96 + 64 * std::uint64_t(std::max(1u, std::thread::hardware_concurrency()))) << 20) + 2 * largest + largest / 4;
        return FIXED_BYTES + values + std::max(tables + 2 * largest, writing) + indexes;       // (2 x: unpacked chunks of earlier slices)
}

// Before anything is solved: whether the machine has the memory a build needs, its inputs aside, which are mapped files that the system
// may drop. If not, how it could be done
bool fits(Material c, std::uint64_t need, bool sliced)
{
        std::uint64_t const memory = physical_bytes();
        if (need <= memory) return true;
        std::cerr << probe_name(c) << " does not fit in memory: it needs about " << thousands(to_mb(need)) << " MB, and this machine has " << thousands(to_mb(memory)) << " MB. ";
        std::uint64_t const room = memory / 2 > FIXED_BYTES ? (memory / 2 - FIXED_BYTES) / 5 : 0;
        if (mat_index(c).kings() > room) std::cerr << "One placement of its men alone takes too much, so slices do not help";
        else if (sliced && g_slice <= room) std::cerr << "The indexes of its files alone take too much";
        else std::cerr << "Build it in " << (sliced ? "smaller " : "") << "slices: slice=" << room / 1'000'000 * 1'000'000;
        std::cerr << std::endl;
        return false;
}

bool g_write_stats = true;                                      // a stats file per material (the build option nostats: none)

// The stats of a range of slots of one side to move: the wins and the losses by plies, the draws, and the longest win
// and loss at their first slot. The stats of two ranges combine with + in any order and grouping (the counts add, and
// a longest is the one with more plies, the one at the smaller slot on a tie), so a parallel reduction over the blocks
// gives exactly what one pass in slot order gives.
struct Longest {
        int plies = -1;                                         // -1: none
        std::uint64_t slot = 0;
        friend Longest longer(Longest const& a, Longest const& b)
        {
                if (a.plies != b.plies) return a.plies > b.plies ? a : b;
                return a.slot <= b.slot ? a : b;
        }
};
struct SideStats {
        std::vector<std::uint64_t> win, loss;                   // by plies
        std::uint64_t draws = 0;
        Longest longest_win, longest_loss;
        void add(std::uint64_t slot, std::uint16_t v)
        {
                if (v == 0) { ++draws; return; }                // a draw; else even is a win, odd a loss
                auto& count = is_win(v) ? win : loss;
                auto& longest = is_win(v) ? longest_win : longest_loss;
                auto const n = std::size_t(plies(v));
                if (count.size() <= n) count.resize(n + 1, 0);
                ++count[n];
                if (!LONE_KING_RULE || !is_late(plies(v))) longest = longer(longest, Longest{ plies(v), slot });
        }
        friend SideStats operator+(SideStats a, SideStats const& b)
        {
                auto const sum = [](std::vector<std::uint64_t>& x, std::vector<std::uint64_t> const& y) {
                        if (x.size() < y.size()) x.resize(y.size(), 0);
                        for (std::size_t n = 0; n < y.size(); ++n) x[n] += y[n];
                };
                sum(a.win, b.win);
                sum(a.loss, b.loss);
                a.draws += b.draws;
                a.longest_win = longer(a.longest_win, b.longest_win);
                a.longest_loss = longer(a.longest_loss, b.longest_loss);
                return a;
        }
};

std::string stats_path(std::string const& dir, Material c) { return dir + "/log/gen" + store_suffix() + "/" + probe_name(c) + ".stats"; }

// The stats file, log/gen/<name>.stats: per side to move, the legal positions won and lost in every number of plies (exact),
// the draws, and the longest win and loss with a position (as rtbgen --stats). st: per stored side to move; in a one-sided
// material Black to move has the mirror images
void write_stats_file(std::string const& dir, Material c, MatIndex const& mi, std::array<SideStats, 2> const& st)
{
        std::string const path = stats_path(dir, c);
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        std::ofstream f(path);
        f << "# " << probe_name(c) << " " << metric_name() << ": legal positions per side to move; plies exact\n";
        for (int side : { 0, 1 }) {
                bool const mirrored = side == 1 && one_sided(c);
                SideStats const& S = st[mirrored ? 0 : std::size_t(side)];
                char const* const tm = side == 0 ? "wtm" : "btm";
                std::uint64_t const nw = std::reduce(S.win.begin(), S.win.end(), std::uint64_t(0));
                std::uint64_t const nl = std::reduce(S.loss.begin(), S.loss.end(), std::uint64_t(0));
                f << tm << "\twins\t" << nw << "\n" << tm << "\tdraws\t" << S.draws << "\n" << tm << "\tlosses\t" << nl << "\n";
                auto const name = [](std::uint16_t v) {         // (of a K-move rule the plies tell)
                        return std::format("\t{}\t{}\t", LONE_KING_RULE ? outcome_name(wdl_of(v)) : is_win(v) ? "win" : "loss", shown_plies(plies(v)));
                };
                for (std::size_t n = 0; n < S.win.size(); ++n) if (S.win[n]) f << tm << name(win(int(n))) << S.win[n] << "\n";
                for (std::size_t n = 0; n < S.loss.size(); ++n) if (S.loss[n]) f << tm << name(loss(int(n))) << S.loss[n] << "\n";
                auto const position = [&](Longest const& l) {
                        Pos p;
                        mi.pos(l.slot, mirrored ? 0 : side, p);
                        return fen_of(mirrored ? mirror(p) : p);
                };
                if (S.longest_win.plies >= 0) f << tm << "\tlongest win\t" << S.longest_win.plies << "\t" << position(S.longest_win) << "\n";
                if (S.longest_loss.plies >= 0) f << tm << "\tlongest loss\t" << S.longest_loss.plies << "\t" << position(S.longest_loss) << "\n";
        }
}

// from the values of every slot, after the fact (command stats). values(side, lo, out): those of the slots lo, lo + 1, ...
template<class Values, class ExecutionPolicy>
void write_stats(std::string const& dir, Material c, MatIndex const& mi, Values const& values, ExecutionPolicy const& policy)
{
        std::array<SideStats, 2> st;
        for (int side = 0; side < sides(c); ++side)
                st[std::size_t(side)] = reduce_blocks<SideStats>(policy, mi.size, [&](std::uint64_t lo, std::uint64_t hi) {
                        SideStats s;
                        std::array<std::uint16_t, block_size> v;
                        auto const block = std::span(v).first(hi - lo);
                        values(side, lo, block);
                        for (std::uint64_t j = 0; j < block.size(); ++j) s.add(lo + j, block[j]);
                        return s;
                });
        write_stats_file(dir, c, mi, st);
}

// at the end of a gen, from what it has counted: only the first positions with the longest win and loss are still to be found
template<class Depths, class ExecutionPolicy>
void write_counts(std::string const& dir, Material c, MatIndex const& mi, std::array<Counts, 2> const& counts, Depths const& depths, ExecutionPolicy const& policy)
{
        struct Slots {
                std::uint64_t win = ~std::uint64_t(0), loss = win;
                Slots operator+(Slots const& o) const { return { std::min(win, o.win), std::min(loss, o.loss) }; }
        };
        std::array<SideStats, 2> st;
        for (int side = 0; side < sides(c); ++side) {
                SideStats& s = st[std::size_t(side)];
                s.draws = mi.size;
                for (auto const& [value, n] : counts[std::size_t(side)]) {
                        auto& v = is_win(value) ? s.win : s.loss;
                        v.resize(std::size_t(plies(value)) + 1, 0);
                        v.back() = std::uint64_t(n);
                        s.draws -= std::uint64_t(n);
                        if (!LONE_KING_RULE || !is_late(plies(value))) (is_win(value) ? s.longest_win : s.longest_loss).plies = plies(value);
                }
                Slots const first = reduce_blocks<Slots>(policy, mi.size, [&](std::uint64_t lo, std::uint64_t hi) {
                        std::array<std::uint16_t, block_size> v;
                        auto const block = std::span(v).first(hi - lo);
                        depths(side, lo, block);
                        auto const find = [&](int n_plies, auto const& value) {
                                if (n_plies < 0) return ~std::uint64_t(0);
                                auto const at = std::ranges::find(block, std::uint16_t(to_depth(value(n_plies))));
                                return at == block.end() ? ~std::uint64_t(0) : lo + std::uint64_t(at - block.begin());
                        };
                        return Slots{ find(s.longest_win.plies, win), find(s.longest_loss.plies, loss) };
                });
                s.longest_win.slot = first.win;
                s.longest_loss.slot = first.loss;
        }
        write_stats_file(dir, c, mi, st);
}

// the files of a material (below): their sub-tables, a RePair grammar per file and side to move, one at a time (each
// on the run's threads), then the files packed from them at once
struct SubTables {
        std::array<std::vector<sl::Packed>, 3> t;               // the dependency file, the .dtm, the .wdl: per side to move (empty: not built)
        bool together = false;                                  // built side by side, each on all the threads too; else one at a time
        int kept = -1;                                          // the only side of the .dtm built (-1: both)
        std::array<Counts, 2> depths;                           // of the dependency file: the positions per depth
        std::uint64_t left_out = 0;                             // the capture positions the .dtm and .wdl leave out (both sides)
};
struct FileBytes { std::array<std::uint64_t, 3> bytes{}; };    // the dependency file, the .dtm, the .wdl
void write_log_head();
// The values of a material reach the writers as blocks of depth indices: depths(s, lo, out) writes those of the slots lo,
// lo + 1, ... with side s to move to out
inline constexpr std::size_t DEPTHS = 4096;                     // the files hold depth indices of 12 bits
using DepthCounts = std::vector<std::uint64_t>;                 // positions per depth index

template<class Depths, class ExecutionPolicy>
DepthCounts depth_counts(slices::Part const& part, int side, Depths const& depths, ExecutionPolicy const& policy)
{
        std::uint64_t const size = part.size();
        DepthCounts total(DEPTHS);
        std::mutex adding;
        for_blocks<(std::uint64_t(1) << 20)>(policy, size, [&](std::uint64_t lo, std::uint64_t hi) {
                std::array<std::uint32_t, DEPTHS> n{};
                std::array<std::uint16_t, block_size> d;
                for (std::uint64_t a = lo; a < hi; a += block_size) {
                        std::span const out = std::span(d).first(std::min(block_size, hi - a));
                        depths(side, a, out);
                        if (std::ranges::max(out) >= DEPTHS) { std::cerr << part.material().name() << ": a depth beyond 12 bits" << std::endl; std::exit(1); }
                        for (std::uint16_t const x : out) ++n[x];
                }
                std::scoped_lock const lock(adding);
                std::ranges::transform(total, n, total.begin(), std::plus());
        });
        return total;
}
template<class Depths, class ExecutionPolicy>
void dep_sub_tables(slices::Part const& part, Depths const& depths, ExecutionPolicy const& policy, SubTables& out);
int kept_side(SubTables const& st);
template<class Depths, class ExecutionPolicy>
void probe_sub_tables(slices::Part const& part, Depths const& depths, ExecutionPolicy const& policy, SubTables& out);
FileBytes write_files(std::string const& dir, Material c, SubTables const& st);
void open_inputs(std::string const& dir, Material c);
template<class ExecutionPolicy>
void flatten_inputs(Material c, ExecutionPolicy const& policy);

// the peak resident set from now on (Linux only: elsewhere the peak stays the peak since the start)
void reset_peak_rss() { reset_peak_resident(); }

// the resident set now, in bytes
std::uint64_t rss_bytes() { return resident_bytes(); }

std::string probe_tag(int kind);                                 // what a file of that kind says it holds (below)
bool open_depth_files(std::string const& dir, Material m, std::string* why);

std::uint64_t sub_table_bytes(sl::Packed const& p);

// The longest win and loss of a slice: into stats, per side to move, the first in the order of the material's index of those with the most plies
// (Black to move in a one-sided material: its mirror images)
template<class Depths, class ExecutionPolicy>
void longest_of_slice(slices::Part const& part, bool one, std::array<Counts, 2> const& counts, Depths const& depths, ExecutionPolicy const& policy, std::array<SideStats, 2>& stats)
{
        for (int s = 0; s < part.sides(); ++s)
                for (bool const wins : { true, false }) {
                        SideStats& S = stats[one ? 0 : std::size_t(s)];
                        Longest& longest = wins ? S.longest_win : S.longest_loss;
                        int most = -1;
                        for (std::uint16_t const v : counts[std::size_t(s)] | std::views::keys) if (is_win(v) == wins && (!LONE_KING_RULE || !is_late(plies(v)))) most = std::max(most, plies(v));
                        if (most < 0 || most < longest.plies) continue;
                        std::uint16_t const d = std::uint16_t(to_depth(wins ? win(most) : loss(most)));
                        struct First {
                                std::uint64_t slot = ~std::uint64_t(0);
                                First operator+(First const& o) const { return { std::min(slot, o.slot) }; }
                        };
                        First const first = reduce_blocks<First>(policy, part.size(), [&](std::uint64_t lo, std::uint64_t hi) {
                                std::array<std::uint16_t, block_size> v;
                                auto const block = std::span(v).first(hi - lo);
                                depths(s, lo, block);
                                First f;
                                if (std::ranges::contains(block, d))
                                        part.for_each_position(lo, hi, s, [&](std::uint64_t i, Pos const& p) { if (block[i - lo] == d) f = f + First{ part.mi->index(one && s == 1 ? mirror(p) : p) }; });
                                return f;
                        });
                        longest = longer(longest, Longest{ most, first.slot });
                }
}

// The groups `todo`, solved by solve(k, policy, alone). A man move lowers the total tempo by a row, so the groups of one total do not
// lead into each other: they are solved side by side, each on one thread, or else in turn, each on all threads (when they
// are too few to keep the threads busy and large enough to be split, or their tables together too large: no room)
// pause(): between them, when none is being solved
template<class ExecutionPolicy, class Solve, class Pause>
void solve_waves(std::vector<Group> const& groups, std::vector<std::size_t>& todo, ExecutionPolicy const& policy, bool room, Solve const& solve, Pause const& pause)
{
        auto const total = [&](std::size_t k) { return groups[k].distance; };
        std::ranges::stable_sort(todo, {}, total);
        for (auto const wave : todo | std::views::chunk_by([&](std::size_t a, std::size_t b) { return total(a) == total(b); })) {
                std::uint64_t const threads = std::uint64_t(g_threads);
                bool const many = wave.size() >= 4 * threads || groups[wave.front()].P < threads * block_size;
                if (is_parallel_policy<ExecutionPolicy> && room && many && wave.size() > 1)
                        std::for_each(policy, wave.begin(), wave.end(), [&](std::size_t k) { solve(k, std::execution::seq, false); });
                else for (std::size_t const k : wave) { solve(k, policy, true); pause(); }
                pause();
        }
}

slices::Slices const& slices_of(Material m, std::pair<std::uint64_t, std::uint64_t> const& buckets);    // (below)

// the positions per depth of a part, both sides to move, as its files are about to hold them
template<class Depths, class ExecutionPolicy>
std::array<Counts, 2> counts_of(slices::Part const& part, Depths const& depths, ExecutionPolicy const& policy)
{
        std::array<Counts, 2> counts;
        for (int s = 0; s < part.sides(); ++s) {
                DepthCounts const n = depth_counts(part, s, depths, policy);
                for (std::size_t d = 1; d < n.size(); ++d) if (n[d] != 0) counts[std::size_t(s)][from_depth(int(d))] = std::int64_t(n[d]);
        }
        return counts;
}

// Without dependency files and with exits that need only an outcome: EGDB_FLAT=1 decodes every input into memory first; else each
// exit is looked up in the mapped .wdl files, a position with a capture as the best of its captures
bool flat_inputs() { static bool const flat = [] { char const* const e = std::getenv("EGDB_FLAT"); return e && *e == '1'; }(); return flat; }

template<class ExecutionPolicy>
bool build_slices(std::string const& dir, Material c, std::pair<std::uint64_t, std::uint64_t> const& buckets, ExecutionPolicy const& policy);

// gen of material c: its values in memory (the 8-bit sink; group files at rung 1), the materials its moves lead into
// read from their .dtm files, then its two probe files from the values in memory. No files besides the probe files
// (and the group files of rung 1, removed at the end)
template<class ExecutionPolicy>
bool build_material(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        if (g_slice != 0 && (g_dep || exits_end_count()) && !in_limited_ending(c))
                if (auto const buckets = slices::buckets(mi, g_slice); buckets.first * buckets.second > 1) return build_slices(dir, c, buckets, policy);
        auto groups = groups_of(c);
        if (MemoryNeed const need = memory_need(c); !fits(c, (g_group_files && !g_sink_auto ? need.rung1 : std::min(need.rung0, g_sink_auto ? need.rung1 : need.rung0)) - input_bytes(c), false)) return false;
        if (g_mem_mb != 0 || g_sink_auto) {             // the claim against the estimates, and the sink
                MemoryNeed const need = memory_need(c);
                std::uint64_t const r0 = to_mb(need.rung0), r1 = to_mb(need.rung1);
                if (g_sink_auto) g_group_files = !(g_mem_mb == 0 || r0 <= g_mem_mb);
                std::uint64_t const used = g_group_files ? r1 : r0;
                std::cout << "memory: claim " << thousands(g_mem_mb) << " MB, rung 0 (" << (g_byte_sink ? "bytes" : "array") << ") " << thousands(r0) << " MB, rung 1 (group files) " << thousands(r1)
                          << " MB: " << (g_group_files ? "group files" : g_byte_sink ? "bytes" : "array");
                if (g_mem_mb != 0 && used > g_mem_mb) std::cout << " (over the claim: needs a lower rung, not implemented yet)";
                std::cout << std::endl;
        }
        bool const by_dtm = g_metric == Metric::wdl && in_limited_ending(c);     // its moves are counted: the outcomes of its dtm
        if (by_dtm) {
                g_metric = Metric::dtm;
                bool const dep = std::exchange(g_dep, false);
                std::string why;
                open_inputs(dir, c);
                if (!open_depth_files(dir, c, &why)) { std::cerr << why << "; the wdl of this ending is made from its dtm, build that first" << std::endl; return false; }
                g_metric = Metric::wdl;
                g_dep = dep;
        }
        else open_inputs(dir, c);
        g_current = c;
        g_frozen = true;
        auto const ti = std::chrono::steady_clock::now();
        std::uint64_t const spare = input_room(memory_need(c)), tables = 2 * (groups.empty() ? 0 : std::ranges::max(groups, {}, &Group::P).P),
                            side_by_side = std::uint64_t(g_threads - 1) * tables;     // the engine's tables of a group per thread
        bool const room = side_by_side <= spare;
        if (by_dtm) {} else if (g_dep) g_inputs.open(c); else if (!exits_end_count() || flat_inputs()) flatten_inputs(c, policy);
        double const t_inputs = seconds_since(ti);
        std::unique_ptr<DepthSink<std::uint16_t>> sink;
        if (only_outcomes()) sink = wdl::make_sink(whole_of(c));
        else if (g_group_files) {
                std::string const gdir = dir + "/groups";
                std::filesystem::create_directories(gdir + "/" + c.tree());   // GroupSink's files (removed when it goes)
                sink = std::make_unique<GroupSink<std::uint16_t>>(gdir, c, mi, groups);
        }
        else if (g_byte_sink) sink = std::make_unique<ByteSink>(whole_of(c));
        else sink = std::make_unique<ArraySink<std::uint16_t>>(mi);
        g_sink = sink.get();
        g_stats = {};
        // the checkpoint, and where an earlier build of c stopped (see g_checkpoint)
        std::optional<checkpoint::Checkpoint> saved;
        bool const whole = groups.size() == 1 && groups[0].all && g_eng.bits == 8 && g_eng.ordered && !g_group_files && g_byte_sink;
        auto const values_of_sink = [&](auto& a) {
                if (auto* const s = dynamic_cast<ByteSink*>(sink.get())) s->state(a);
                else dynamic_cast<wdl::Sink&>(*sink).state(a);
        };
        Phase phase = Phase::solving;
        if (whole) {
                auto const number = [](char const* name, double otherwise) { char const* const e = std::getenv(name); return e && *e ? std::atof(e) : otherwise; };
                saved.emplace(dir + "/checkpoint" + store_suffix() + "/" + probe_name(c) + ".ckpt",
                              std::format("tbgen 5 {} {} {} {} parity {} exits {} direct {} window {} sides {}", g_eng.signed_bytes() ? "signed" : "generic", probe_tag(DEP), probe_name(c), metric_name(), g_eng.parity, g_eng.exit_depths, g_esc,
                                          number("EGDB_RTB_WINDOW", 0), sides(c)),
                              std::chrono::milliseconds(std::int64_t(60'000 * number("EGDB_CHECKPOINT", 60))), std::int64_t(number("EGDB_CHECKPOINT_POLLS", 0)));
                g_checkpoint = &*saved;
                if (saved->exists()) {
                        if (saved->load([&](auto& a) { a(phase); if (phase == Phase::solved) values_of_sink(a); }))
                                std::cout << "resumed from " << saved->path() << (phase == Phase::solved ? ": solved, to be written" : "") << std::endl;
                        else {
                                std::cout << saved->path() << " is damaged, or of another build: from the start" << std::endl;
                                saved->remove();
                                phase = Phase::solving;
                        }
                }
        }
        if (by_dtm) {
                saved.reset();
                g_checkpoint = nullptr;
                for (Group& g : groups) {
                        g.load();
                        for (int s = 0; s < sides(c); ++s)
                                for_blocks(policy, g.P, [&](std::uint64_t lo, std::uint64_t hi) { g.for_each_position(lo, hi, s, [&](std::uint64_t q, Pos const& p) { sink->put(s, q, p, wdl::value(probe_file_wdl(p))); }); });
                }
                phase = Phase::solved;
        }
        auto const t0 = std::chrono::steady_clock::now();
        std::uint64_t positions = 0;
        if (one_sided(c)) pair_twins(groups);
        auto const solve = [&](std::size_t k, auto const& how, bool alone) {
                Group& g = groups[k];
                g.load();                                       // its list of configurations, if it has one
                sink->begin_group(k, g);
                solve_group(g, *sink, how, alone);
                sink->end_group();
                if (!sink->keeps_groups()) g.release();
        };
        for (Group const& g : groups) positions += std::uint64_t(sides(c)) * g.P;
        std::vector<std::size_t> todo;                          // the groups to solve: the others' values come with their twins'
        for (std::size_t k = 0; k < groups.size(); ++k) if (!solved_with_twin(groups[k], k)) todo.push_back(k);
        std::size_t const solved = todo.size();
        if (phase == Phase::solved) {}
        else if (sink->keeps_groups())                          // in group order, the twins too
                for (std::size_t k = 0; k < groups.size(); ++k) {
                        if (!solved_with_twin(groups[k], k)) { solve(k, policy, true); continue; }
                        groups[k].load();
                        sink->twin_group(k, groups[k]);
                }
        else solve_waves(groups, todo, policy, room, solve, [] {});
        g_inputs.close();
        double const t_solve = t_inputs + seconds_since(t0);
        std::uint64_t const peak_solve = peak_rss_mb();
        auto* const bytes_sink = dynamic_cast<ByteSink*>(sink.get());
        if (bytes_sink && bytes_sink->beyond()) { std::cerr << "a depth beyond the last escape token" << std::endl; return false; }
        if (bytes_sink && bytes_sink->tokens()) std::cout << "escape tokens: " << bytes_sink->tokens() << " positions beyond the direct range" << std::endl;
        // solved: a stop from here on saves the values, while the files are being written
        if (saved) {
                auto const save_solved = [&] { save_checkpoint(Phase::solved, "solved", values_of_sink); };
                if (saved->due()) save_solved();
                saved->on_stop(save_solved);
        }
        // the counts (positions per depth index and side to move): the wins, the losses, the longest
        auto const* const cells = dynamic_cast<wdl::Sink const*>(sink.get());
        bool const limit = in_limited_ending(c);                // its values as they are kept, from here on
        auto const depths = [&](int s, std::uint64_t lo, std::span<std::uint16_t> out) {
                if (bytes_sink) bytes_sink->depths(s, lo, out);
                else if (cells) cells->depths(s, lo, out);
                else for (std::uint16_t& d : out) d = std::uint16_t(to_depth(sink->at(s, lo++)));
                if (limit) std::ranges::transform(out, out.begin(), [](std::uint16_t d) { return std::uint16_t(to_depth(limited(from_depth(d)))); });
        };
        std::array<std::uint64_t, 2> wins{}, losses{};
        std::uint64_t late = 0;                                 // the cursed wins and blessed losses among them, as stored
        std::array<Counts, 2> counts;
        int longest = 0;
        for (int side = 0; side < sides(c); ++side) {
                Counts& found = counts[std::size_t(side)];
                if (bytes_sink && bytes_sink->solved()) {
                        if (limit) for (auto const& [value, n] : bytes_sink->solved()->counts[std::size_t(side)]) found[limited(value)] += n;
                        else found = bytes_sink->solved()->counts[std::size_t(side)];
                }
                else {
                        DepthCounts const n = depth_counts(whole_of(c), side, depths, policy);
                        for (std::size_t d = 1; d < DEPTHS; ++d) if (n[d] != 0) found.emplace_hint(found.end(), from_depth(int(d)), std::int64_t(n[d]));
                }
                for (auto const& [value, n] : found) {
                        (is_win(value) ? wins : losses)[std::size_t(side)] += std::uint64_t(n);
                        if (is_late(plies(value))) late += std::uint64_t(n);
                }
                for (int const n : found | std::views::keys | std::views::transform(plies)) if (!LONE_KING_RULE || !is_late(n)) longest = std::max(longest, n);
        }
        if (LONE_KING_RULE && 2 * longest > FAR) { std::cerr << "a win or a loss in " << longest << " plies, too near those counted from " << FAR << " on" << std::endl; return false; }
        if (g_write_stats) write_counts(dir, c, mi, counts, depths, policy);
        // the probe files, from the values in memory (as rtbgen compresses its tables before it exits): the dependency
        // file (for the gens and vers that read c, and c's own ver), then the sub-tables of the .dtm, White then Black to
        // move, then the .wdl's, each grammar on the run's threads in a byte per position; then the files. The sub-tables
        // of the dependency file are built side by side, and then those of the probe files, where the claim has room for three:
        // one alone does not keep every thread busy. A line each in the log, as each sub-table is done
        auto const tw = std::chrono::steady_clock::now();
        reset_peak_rss();
        SubTables st;
        MemoryNeed const need = memory_need(c);
        st.together = is_parallel_policy<ExecutionPolicy> && (exits_end_count() ? 3 : 2) * need.table <= input_room(need);
        std::printf("%s writing: the sub-tables %s on %d threads (resident %s MB)\n", rtb::date_time().c_str(), st.together ? "side by side" : "one at a time", g_threads,
                    thousands(rss_bytes() >> 20).c_str());
        write_log_head();
        // every position is read here, so the depths can be held against those the engine counted: a table gone bad in
        // memory, or a snapshot on the disk, does not become a file
        if (g_dep) dep_sub_tables(whole_of(c), depths, policy, st);
        else st.depths = counts_of(whole_of(c), depths, policy);
        if (st.depths != counts) { std::cerr << probe_name(c) << ": the depths differ from those counted while solving" << std::endl; return false; }
        probe_sub_tables(whole_of(c), depths, policy, st);
        if (exits_end_count() && (g_dep || !flat_inputs())) st.kept = kept_side(st);
        FileBytes const fb = write_files(dir, c, st);
        if (saved) { saved->finished(); saved->remove(); g_checkpoint = nullptr; }
        double const t_write = seconds_since(tw);
        std::uint64_t const peak_write = peak_rss_mb();
        g_sink = nullptr;
        g_frozen = false;
        g_stats.write = t_write;
        double const sec = seconds_since(t0);
        if (one_sided(c)) { wins[1] = wins[0]; losses[1] = losses[0]; }    // Black to move: the mirror images
        std::cout << "material " << probe_name(c) << " " << metric_name() << (g_group_files ? " group files" : g_byte_sink ? " bytes" : " array") << ": "
                  << thousands(groups.size()) << " groups" << (solved != groups.size() ? " (" + thousands(solved) + " solved, the others with their twins)" : std::string()) << ", " << thousands(positions) << " positions, " << thousands(mi.size) << " slots, wins " << thousands(wins[0]) << " / "
                  << thousands(wins[1]) << ", losses " << thousands(losses[0]) << " / " << thousands(losses[1]) << " (White / Black to move), longest " << longest
                  << " plies" << (rule_plies() != 0 ? std::format(", {} cursed or blessed ({})", thousands(late), LONE_KING_RULE ? std::format("past the {} moves of {} kings against one", LONE_KING.max_moves / 2, LONE_KING.num_pieces) : std::format("more than {} plies", rule_plies())) : std::string()) << ", peak RSS " << thousands(std::max(peak_solve, peak_write)) << " MB, " << duration(sec) << std::endl;
        std::cout << "probe files " << (only_outcomes() ? std::string() : probe_path(dir, c, DEPTH) + " " + thousands(fb.bytes[1]) + " bytes, ") << probe_path(dir, c, WDL) << " " << thousands(fb.bytes[2]) << " bytes ("
                  << thousands(st.left_out) << " capture positions left out): solve " << duration(t_solve) << ", peak RSS " << thousands(peak_solve) << " MB; probe files " << duration(t_write) << ", peak RSS "
                  << thousands(peak_write) << " MB" << std::endl;
        print_stats(c, positions, groups.size(), sec);
        return true;
}

std::vector<Material> open_store(std::string const& dir, int n);                // the probe files (below)
Outcome probe_file_wdl(Pos const& p0);

// ---------------------------------------------------------------- checks

// The materials of a run are named by its pieces: `12` is every material of at most 12 pieces, `6v6` every material
// of at most 6 pieces against at most 6 (either colour: the set is closed under the colour mirror, and under captures
// and promotions). A game that starts with 6 men a side never leaves 6v6.
int g_side_a = 1 << 20, g_side_b = 1 << 20;                     // the limits of WvB, the larger first

int parse_pieces(std::string const& s)
{
        std::size_t const v = s.find('v');
        if (v == std::string::npos) return std::stoi(s);
        int const a = std::stoi(s.substr(0, v)), b = std::stoi(s.substr(v + 1));
        g_side_a = std::max(a, b); g_side_b = std::min(a, b);
        return a + b;
}

bool in_run(Material c) { return std::max(c.wp(), c.bp()) <= g_side_a && std::min(c.wp(), c.bp()) <= g_side_b; }

std::vector<Material> stored_materials_up_to(int n)
{
        std::vector<Material> out;
        for (Material const c : materials_up_to(n))
                if (stored(c) && in_run(c) && in_objective(c)) out.push_back(c);
        return out;
}

// plan: the jobs of a run to n pieces and their memory needs, and a summary as a comment. Piped or captured (the
// Snakefile, src/egdb_layout.py) it is a tab-separated table; on a terminal the same columns aligned, numbers
// right-aligned with thousands separators
void print_plan(std::vector<Material> const& mats)
{
        std::map<Material, std::vector<Material>> reads, readers;
        std::set<Material> const in(mats.begin(), mats.end());
        for (Material const c : mats)
                for (Material const m : successors_of(c))
                        if (in.contains(m)) { reads[c].push_back(m); readers[m].push_back(c); }
        constexpr std::size_t K = 9;
        std::array<std::string, K> const head{ "material", "per_side", "positions", "groups", "max_group", "rung0_mb", "rung1_mb", "reads", "read_by" };
        std::vector<std::pair<std::string, std::array<std::uint64_t, K - 1>>> rows;
        std::uint64_t total = 0, n_one = 0;
        for (Material const c : mats) {
                MemoryNeed const m = memory_need(c);
                rows.push_back({ probe_name(c), { m.slots, m.positions, m.groups, m.max_group, to_mb(m.rung0), to_mb(m.rung1), reads[c].size(), readers[c].size() } });
                total += std::uint64_t(sides(c)) * mat_index(c).size;
                n_one += one_sided(c);
        }
        bool const tty = stdout_is_terminal();
        auto const num = [&](std::uint64_t n) { return tty ? thousands(n) : std::to_string(n); };
        if (!tty) {
                std::cout << '#' << head[0];
                for (std::size_t k = 1; k < K; ++k) std::cout << '\t' << head[k];
                std::cout << '\n';
                for (auto const& [name, v] : rows) {
                        std::cout << name;
                        for (auto const x : v) std::cout << '\t' << x;
                        std::cout << '\n';
                }
        } else {
                std::array<std::size_t, K> w;
                for (std::size_t k = 0; k < K; ++k) w[k] = head[k].size();
                for (auto const& [name, v] : rows) {
                        w[0] = std::max(w[0], name.size());
                        for (std::size_t k = 1; k < K; ++k) w[k] = std::max(w[k], num(v[k - 1]).size());
                }
                std::cout << std::format("{:<{}}", head[0], w[0]);
                for (std::size_t k = 1; k < K; ++k) std::cout << std::format("  {:>{}}", head[k], w[k]);
                std::cout << '\n';
                for (auto const& [name, v] : rows) {
                        std::cout << std::format("{:<{}}", name, w[0]);
                        for (std::size_t k = 1; k < K; ++k) std::cout << std::format("  {:>{}}", num(v[k - 1]), w[k]);
                        std::cout << '\n';
                }
        }
        std::cout << "# jobs: " << mats.size() << " materials, " << num(total) << " positions (" << n_one << " materials are their own mirror image: White to move only)" << std::endl;
}

// every value equals its recomputation from the successors, and the wdl files the sign of the value
bool check_all(std::string const& dir, int n)
{
        g_dir = dir;
        std::vector<Material> const store = open_store(dir, n);
        g_current = Material{ -1, -1, -1, -1 };
        g_frozen = true;
        bool ok = true;
        std::uint64_t total = 0;
        for (Material const c : store) {
                std::uint64_t checked = 0, bad_s = 0, bad_w = 0;
                std::array<std::uint64_t, 2> quiet_draws{};             // per side to move: draws in which neither side can capture
                int longest = 0;                              // the plies of the longest win
                for (auto const& g : loaded_groups_of(c))
                        for (std::uint64_t i = 0; i < g.P; ++i)
                                for (int s : { 0, 1 }) {
                                        Pos const p = g.pos(i, s);
                                        std::uint16_t const got = probe(p);
                                        std::uint16_t const sv = value_from_successors(p);
                                        if (sv != got && bad_s++ < 3) std::cerr << "S " << fen_of(p) << " stored " << got << " from successors " << sv << std::endl;
                                        if (probe_file_wdl(p) != wdl_of(got) && bad_w++ < 3) std::cerr << "W " << fen_of(p) << std::endl;
                                        if (got == 0 && quiet_for_both(p)) ++quiet_draws[std::size_t(s)];
                                        if (is_win(got)) longest = std::max(longest, plies(got));
                                        ++checked;
                                }
                total += checked;
                std::cout << "check " << probe_name(c) << " " << metric_name() << ": " << checked << " positions, " << bad_s
                          << " differences from the successors, " << bad_w << " in the ." << file_kind(WDL) << " file; draws with no capture for either side " << quiet_draws[0]
                          << " / " << quiet_draws[1] << " (White / Black to move), longest win " << longest << " plies" << std::endl;
                ok = ok && bad_s == 0 && bad_w == 0;
        }
        std::cout << total << " positions; " << (ok ? "all materials check out" : "DIFFERENCES") << std::endl;
        return ok;
}

// thompson86 (one-sided, every material): d<m|c|z>W-wtm = the plies of a White-to-move win, d<m|c|z>L-btm = 1 + the
// plies of a Black-to-move loss; here both from the two-sided values, a material's mirror read as its mirror image
bool compare_thompson86(std::string const& dir, std::string const& dir86, int n)
{
        g_dir = dir;
        open_store(dir, n);
        g_current = Material{ -1, -1, -1, -1 };
        g_frozen = true;
        std::uint64_t checked = 0, bad = 0;
        for (Material const c : materials_up_to(n)) {
                MatIndex const& mi = mat_index(c);
                std::string const base = c.path(dir86) + "-d" + metric_name()[2];
                auto const open = [&](std::string const& path) {
                        auto f = MappedFile::open(path);
                        if (!f) { std::cerr << f.error() << std::endl; std::exit(1); }
                        if (f->size() != mi.size) { std::cerr << "wrong size " << path << std::endl; std::exit(1); }
                        return std::move(*f);
                };
                MappedFile const fw = open(base + "W-wtm"), fl = open(base + "L-btm");
                std::uint8_t const* const w = fw.data();
                std::uint8_t const* const l = fl.data();
                for (auto const& g : loaded_groups_of(c))
                        for (std::uint64_t i = 0; i < g.P; ++i) {
                                Pos const pw = g.pos(i, 0), pb = g.pos(i, 1);
                                std::uint16_t const vw = probe(pw), vb = probe(pb);
                                bool const dtm = g_metric == Metric::dtm;              // thompson86's bytes (dtm in moves)
                                int const ew = !is_win(vw) ? 0 : dtm ? (plies(vw) + 1) / 2 : plies(vw);
                                int const el = !is_loss(vb) ? 0 : dtm ? plies(vb) / 2 + 1 : plies(vb) + 1;
                                auto const slot = [&](Pos const& p) { return mi.men_index(p.m[0], p.m[1]) * mi.kings() + mi.king_index(p); };        // thompson86 has one order
                                std::uint64_t const kw = slot(pw), kb = slot(pb);
                                if (w[kw] != ew && bad++ < 3) std::cerr << "w " << fen_of(pw) << " thompson86 " << int(w[kw]) << " tbgen " << vw << std::endl;
                                if (l[kb] != el && bad++ < 3) std::cerr << "l " << fen_of(pb) << " thompson86 " << int(l[kb]) << " tbgen " << vb << std::endl;
                                checked += 2;
                        }
        }
        std::cout << "thompson86: " << checked << " positions, " << bad << " differences" << std::endl;
        return bad == 0;
}

// a value in words
std::string show_value(std::uint16_t v)
{
        if (v == 0) return "draw";
        return std::string(outcome_name(wdl_of(v))) + " in " + std::to_string(shown_plies(plies(v))) + " plies";
}

// ---------------------------------------------------------------- the probe files (layout A)
//
// Two probe files per material, written once by gen from the values in memory and read by the search, by the gens of
// the materials that lead into it, and by ver:
//   dtm/<name>.dtm   the dtm of each side to move (one sub-table for a material that is its own colour mirror): the depth
//                    index, 0 a draw, else 1 + the plies (even: a win, odd: a loss; the class is in the parity); Huffman
//                    codes on the pages
//   wdl/<name>.wdl   the outcome of each side to move, the same sub-tables, from the same values; fixed 12-bit codes
// Left out (don't-cares, filled with the value before them, so that runs extend): the positions where the side to move
// has a capture. Nothing else. The lookup: a position whose side to move has a capture is the best of its captures (into
// smaller materials, recursively); any other position is one read.
// Each file is in the format of syzygy_layouts/ (a header, a directory, the sub-tables as a RePair grammar over 4 KiB
// pages, CRC32C of the front part and of every page). The header's 32 spare bytes hold the tag "<rules> <board>
// <metric>", e.g. "international 6x6 dtm", which every reader checks. The last page is written whole (zeros after its data), and after
// it come 8 bytes, the XXH64 (seed 0) of every byte before them, little-endian (computed page by page; the same as
// xxhsum -H64 of the file without its last 8 bytes).

// the rules and the objective as the files' tag names them (the tag has at most 31 characters: with an objective other
// than the standard one, international is shortened to intl, e.g. "intl-breakthrough 6x6 dtm")
// the rules by the variant's name; of the giveaway and the breakthrough by those of the game they are played with, and then
// the objective, as in the stores built before
std::string_view base_rules()
{
        return GAME_NAME == "giveaway" || GAME_NAME == "breakthrough" ? "international" : GAME_NAME == "suicide" || GAME_NAME == "kingscourt" ? "checkers" : GAME_NAME;
}
std::string rules_name()
{
        if (OBJECTIVE == Objective::standard) return std::string(base_rules());
        return std::string(base_rules() == "international" ? "intl" : base_rules()) + "-" + objective_name();
}
// (dep, dt3 and wd2: the side to move last in both tables, and the .dtm in half codes; the files tagged full, dtm and wdl had
// both tables in the order of Black to move)
// (of a dtz store dtzK, wdlK and depwK, e.g. wdl25 for international draughts, and wdl0 without a rule: a file of another
// K is refused. So of Frisian draughts F(K,R): two kings have K moves to win against one, and the same king R moves in a row;
// "-": no limit)
std::string probe_tag(int kind)
{
        static constexpr std::array dtm{ "dep", "dt3", "wd2" };
        std::string const what = man_moves_end_count() ? std::format("{}{}", kind == DEPTH ? "dtz" : kind == WDL ? "wdl" : "depw", RULE_MOVES)
                                 : g_metric == Metric::dtc ? kind == DEP ? "depwc" : file_kind(kind) : g_metric == Metric::wdl && kind == DEP ? "depw" : std::string(dtm[std::size_t(kind)]);
        return rules_name() + " " + board_name() + " " + what + (LONE_KING.max_moves == 0 && MAX_STREAK == 0 ? "" : std::format(" F({},{})", LONE_KING_RULE ? std::to_string(LONE_KING.max_moves / 2) : "-", MAX_STREAK != 0 ? std::to_string(MAX_STREAK) : "-"));
}

// XXH64, seed 0, of n bytes, fed a page at a time
std::uint64_t xxh64_pages(std::uint8_t const* p, std::size_t n)
{
        boost::hash2::xxhash_64 h;
        for (std::size_t off = 0; off < n; off += 4096) h.update(p + off, std::min<std::size_t>(4096, n - off));
        return h.result();
}

// of a whole probe file but its last 8 bytes; of one with its front part last, whose header is known last: the header after the rest
std::uint64_t probe_file_hash(std::span<std::uint8_t const> bytes)
{
        if (std::memcmp(bytes.data(), sl::PACK_MAGIC_LAST, 8) != 0) return xxh64_pages(bytes.data(), bytes.size());
        boost::hash2::xxhash_64 h;
        for (std::size_t off = sizeof(sl::PackHeader); off < bytes.size(); off += 4096) h.update(bytes.data() + off, std::min<std::size_t>(4096, bytes.size() - off));
        h.update(bytes.data(), sizeof(sl::PackHeader));
        return h.result();
}

void set_tag(sl::PackHeader& h, int kind)
{
        std::string const tag = probe_tag(kind);
        if (tag.size() >= sizeof h.unused) { std::cerr << "the tag " << tag << " does not fit the header" << std::endl; std::exit(1); }
        std::memset(h.unused, 0, sizeof h.unused);
        std::memcpy(h.unused, tag.data(), tag.size());
}

// the bytes of a probe file (syzygy_layouts' format): the tag in the header, the XXH64 after the end
void seal_probe_file(std::vector<std::uint8_t>& bytes, int kind)
{
        sl::PackHeader h;
        std::memcpy(&h, bytes.data(), sizeof h);
        set_tag(h, kind);
        bytes.resize(xstd::align_up(bytes.size(), std::size_t(4096)), 0);   // the last page whole: its CRC covers the zeros after its data
        h.file_bytes = bytes.size() + 8;
        std::memcpy(bytes.data(), &h, sizeof h);
        std::uint64_t const x = xxh64_pages(bytes.data(), bytes.size());
        std::uint8_t le[8];
        for (int k = 0; k < 8; ++k) le[k] = std::uint8_t(x >> (8 * k));
        bytes.insert(bytes.end(), le, le + 8);
}

std::uint32_t const g_pg_maxlen = std::getenv("EGDB_PG_MAXLEN") ? std::uint32_t(std::atoll(std::getenv("EGDB_PG_MAXLEN"))) : 4096;

// EGDB_REPAIR=ref: the grammars built as before pair_wide, by compress_wide_source on one thread (16 bits a position):
// the same files, for comparisons
bool const g_repair_ref = std::getenv("EGDB_REPAIR") && std::string(std::getenv("EGDB_REPAIR")) == "ref";

// A sub-table from its terminals (source: the terminal of each position of a range) and the value of each terminal:
// its RePair grammar (rpvf::pair_wide, on the run's threads, a byte per position), and for huff its canonical Huffman
// code (12-bit codes otherwise). A single value: a constant sub-table, no grammar.
sl::Packed pg_build(rpvf::RangeSource const& source, std::uint64_t positions, std::vector<std::uint16_t> const& value, bool huff, std::string const& name,
                    rpvf::PairStats& st)
{
        sl::Source S;
        S.name = name; S.k = 0; S.tb_size = positions; S.block_bytes = 64;
        if (value.size() <= 1) { S.is_const = true; S.const_value = value.empty() ? 0 : value[0]; return sl::build<sl::LC0>(S, "const"); }
        unsigned const terminals = unsigned(value.size());
        std::uint32_t const min_count = huff ? 4 : 3;
        rpvf::WideGrammar gr;
        if (g_repair_ref) {
                rpvf::Source16 const src16 = [&](rpvf::Feed16 const& feed) {
                        std::vector<std::uint16_t> w(std::size_t(1) << 16);
                        for (std::uint64_t lo = 0; lo < positions; lo += w.size()) {
                                std::uint64_t const hi = std::min<std::uint64_t>(positions, lo + w.size());
                                source(lo, hi, w.data());
                                feed(w.data(), hi - lo);
                        }
                };
                std::array<std::uint16_t, 256> const unused{};
                std::vector<std::uint8_t> const g = rpvf::compress_wide_source(src16, positions, terminals, unused, ~std::uint64_t(0), "", g_pg_maxlen, min_count, 4095, &gr.seq);
                rpvf::Wide const w = rpvf::open_wide(g.data());
                gr.terminals = terminals;
                gr.left.assign(w.left, w.left + w.nsym); gr.right.assign(w.right, w.right + w.nsym);
                gr.length.assign(w.length, w.length + w.nsym); gr.uniform.assign(w.uniform, w.uniform + w.nsym);
        } else gr = rpvf::pair_wide(source, positions, terminals, g_pg_maxlen, min_count, 4095, g_threads, &st);
        std::vector<std::uint16_t>& fin = gr.seq;
        rpvf::Wide const w = gr.view();
        // the symbols as they will be numbered: as they are, or by code length, the longest first, then those without a code
        std::vector<unsigned> order(w.nsym);
        for (unsigned s = 0; s < w.nsym; ++s) order[s] = s;
        if (huff) {
                rpvf::Canon const C = rpvf::canonical(w, fin);
                std::stable_sort(order.begin(), order.end(), [&](unsigned a, unsigned b) { return (C.len[a] ? C.len[a] : -1) > (C.len[b] ? C.len[b] : -1); });
                std::array<std::uint64_t, 40> count{}, first{};
                S.h.min_len = C.min_len; S.h.max_len = C.max_len;
                for (unsigned s = 0; s < w.nsym; ++s) if (C.len[s]) ++count[std::size_t(C.len[s])];
                std::uint16_t at = 0;
                for (int l = C.max_len; l >= C.min_len; --l) { S.h.offset[l] = at; at = std::uint16_t(at + count[std::size_t(l)]); }
                for (int l = C.max_len; l > C.min_len; --l) first[std::size_t(l - 1)] = (first[std::size_t(l)] + count[std::size_t(l)]) >> 1;
                for (int l = C.min_len; l <= C.max_len; ++l) S.h.base[l] = first[std::size_t(l)] << (64 - l);
        }
        std::vector<std::uint16_t> renum(w.nsym), left(w.nsym), right(w.nsym), val(w.nsym, 0xffff);
        for (unsigned k = 0; k < w.nsym; ++k) renum[order[k]] = std::uint16_t(k);
        for (unsigned s = 0; s < w.nsym; ++s) {
                unsigned const k = renum[s];
                if (w.length[s] == 1) { left[k] = right[k] = std::uint16_t(k); val[k] = value[s]; }
                else { left[k] = renum[w.left[s]]; right[k] = renum[w.right[s]]; }
        }
        std::vector<std::uint8_t> const pat = sl::sympat_of12(left, right, val);
        S.g = sl::grammar_from_sympat(pat.data(), w.nsym);
        for (std::uint16_t& x : fin) x = renum[x];                    // in place: no second copy of the sequence
        S.seq = std::move(fin);
        return huff ? sl::build<sl::LB64>(S, "h") : sl::build<sl::LC0>(S, "12");
}

void write_bytes(std::string const& path, std::vector<std::uint8_t> const& bytes)
{
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        sl::write_file(path + ".part", bytes.data(), bytes.size());
        if (!checkpoint::Checkpoint::publish(path + ".part", path)) { std::cerr << path << ": write failed" << std::endl; std::exit(1); }   // on the disk: the jobs that read it, and a run after a power cut, count on it
}

// The write log: a line per sub-table as its grammar is built (the file, the side to move, the slots, the capture
// positions left out, the values that occur, the sub-table's bytes, bits per slot and slots per byte, the time), then a line
// for the files (the same of both sides: the capture positions count, so the dependency file, .dtm and .wdl compare)
// positions per byte: two decimals below 100, else whole with thousands separators (a constant sub-table: millions)
std::string per_byte(std::uint64_t positions, std::uint64_t bytes)
{
        double const r = double(positions) / double(std::max<std::uint64_t>(bytes, 1));
        return r < 100 ? std::format("{:.2f}", r) : thousands(std::uint64_t(r + 0.5));
}
void write_log_head()
{
        std::printf("%-19s %5s %4s %15s %15s %6s %15s %8s %9s %10s %13s\n", "date       time", "file", "stm", "slots", "left out", "values", "bytes", "bits/pos", "pos/byte", "s", "pos/s");
        std::fflush(stdout);
}

std::uint64_t sub_table_bytes(sl::Packed const& p) { return p.dat.size() + p.gra.size() + p.huf.size() + 8 * (p.pri.size() + p.top.size()); }

// a sub-table of kind k (SubTables::t) for side s from its terminals (source) and their values; logged. Huffman codes make
// the .dtm small; the .wdl and the dependency file have fixed 12-bit codes, which are read faster: a gen spends most of its time
// reading dependency files
void sub_table(slices::Part const& part, int k, int s, rpvf::RangeSource const& source, std::uint64_t left_out, std::vector<std::uint16_t> const& value, SubTables& out)
{
        std::uint64_t const size = part.size();
        auto const t = std::chrono::steady_clock::now();
        rpvf::PairStats st;
        sl::Packed& p = out.t[std::size_t(k)][std::size_t(s)];          // its slot (sub_tables_of: one per side to move)
        p = pg_build(source, size, value, k == 1, probe_name(part.material()), st);
        double const sec = seconds_since(t);
        std::uint64_t const bytes = sub_table_bytes(p);
        std::printf("%s %5s %4s %15s %15s %6zu %15s %8.3f %9s %10.3f %13s\n", rtb::date_time().c_str(), file_kind(k), s ? "B" : "W", thousands(size).c_str(),
                    thousands(left_out).c_str(), value.size(), thousands(bytes).c_str(), 8.0 * double(bytes) / double(std::max<std::uint64_t>(size, 1)),
                    per_byte(size, bytes).c_str(), sec,
                    thousands(std::uint64_t(double(size) / std::max(sec, 1e-6))).c_str());
        std::fflush(stdout);
}

// the sub-tables of file k for both sides to move: build(s) for side s, in turn. Their slots are made first, so that
// each build fills its own
template<class Build>
void sub_tables_of(Material c, int k, SubTables& out, Build const& build)
{
        int const ns = sides(c);
        out.t[std::size_t(k)].resize(std::size_t(ns));
        for (int s = 0; s < ns; ++s) build(s);
}

// The sub-tables of the probe files of material c from its values (depths);
// the .dtm's (White then Black to move), then the .wdl's. No checks: ver checks the probe files.
// f(at, d) for the depth indices d of the slots at, at + 1, ... of [lo, hi), a block at a time
template<class Depths, class F>
void for_each_chunk(Depths const& depths, int side, std::uint64_t lo, std::uint64_t hi, F const& f)
{
        std::array<std::uint16_t, block_size> d;
        for (; lo < hi; lo += block_size) {
                std::span const out = std::span(d).first(std::min(block_size, hi - lo));
                depths(side, lo, out);
                f(lo, std::span<std::uint16_t const>(out));
        }
}

// The sub-tables of the final files (captures = false) or of the dependency file (true: the capture positions are stored too).
// The .dtm leaves out the draws, for the .wdl has them; the dependency file is one table of depths with the draws in it, or of a
// dtz one of outcomes
template<class Depths, class ExecutionPolicy>
void sub_tables_from(slices::Part const& part, Depths const& depths, ExecutionPolicy const& policy, bool captures, SubTables& out)
{
        std::uint64_t const size = part.size();
        int const ns = part.sides();
        // the capture positions, a bit per slot; the depth indices and outcomes that occur
        std::array<std::vector<std::uint64_t>, 2> dc;
        static auto const outcome = [] {                        // win, draw or loss, of a depth index
                std::array<std::uint8_t, DEPTHS> a;
                for (std::size_t d = 0; d < DEPTHS; ++d) a[d] = std::uint8_t(outcome_code(wdl_of(from_depth(int(d)))));
                return a;
        }();
        // the stored positions per depth index, the capture positions left out
        struct Held {
                std::array<std::uint64_t, DEPTHS> depths{};
                std::uint64_t left = 0;
                Held operator+(Held const& o) const
                {
                        Held sum{ .left = left + o.left };
                        std::ranges::transform(depths, o.depths, sum.depths.begin(), std::plus<>{});
                        return sum;
                }
        };
        std::array<Held, 2> held;
        // the depth index of the last stored slot before a block and of the first one after it, of the .dtm (its draws are
        // don't-cares too) and of the .wdl; without one on that side, that of the nearest on the other
        constexpr std::uint16_t none = 0xffff;
        std::uint64_t const n_blocks = (size + block_size - 1) / block_size;
        std::array<std::array<std::vector<std::uint16_t>, 2>, 2> before, after;
        for (int s = 0; s < ns; ++s) {
                if (!captures) dc[std::size_t(s)].assign((size + 63) / 64, 0);
                std::array<std::vector<std::uint16_t>, 2> head, tail;   // the first and the last stored depth index of a block
                for (int k : { 0, 1 }) { head[std::size_t(k)].assign(n_blocks, none); tail[std::size_t(k)].assign(n_blocks, none); }
                held[std::size_t(s)] = reduce_blocks<Held>(policy, size, [&](std::uint64_t a, std::uint64_t b) {     // blocks of whole words
                        Held block_held;
                        std::array<std::uint16_t, 2> h{ none, none }, t{ none, none };
                        std::array<std::uint16_t, block_size> block;
                        depths(s, a, std::span(block).first(b - a));
                        auto const stored_slot = [&](std::uint64_t i) {
                                std::size_t const d = block[i - a];
                                if (d >= DEPTHS) { std::cerr << probe_name(part.material()) << ": a depth beyond 12 bits" << std::endl; std::exit(1); }
                                ++block_held.depths[d];
                                for (int k = d == 0; k < 2; ++k) {
                                        if (h[std::size_t(k)] == none) h[std::size_t(k)] = std::uint16_t(d);
                                        t[std::size_t(k)] = std::uint16_t(d);
                                }
                        };
                        if (captures) for (std::uint64_t i = a; i < b; ++i) stored_slot(i);
                        else part.for_each_position(a, b, s, [&](std::uint64_t i, Pos const& p) {
                                if (ludi_moves::has_capture(p)) { dc[std::size_t(s)][i >> 6] |= std::uint64_t(1) << (i & 63); ++block_held.left; }
                                else stored_slot(i);
                        });
                        for (std::size_t k : { 0, 1 }) { head[k][a / block_size] = h[k]; tail[k][a / block_size] = t[k]; }
                        return block_held;
                });
                for (std::size_t k : { 0, 1 }) {
                        auto const stored = [](std::uint16_t d) { return d != none; };
                        auto const first = std::ranges::find_if(head[k], stored);
                        auto const last = std::ranges::find_last_if(tail[k], stored);
                        auto& b = before[std::size_t(s)][k];
                        auto& a = after[std::size_t(s)][k];
                        b.resize(n_blocks);
                        a.resize(n_blocks);
                        auto const nearest = [](std::uint16_t so_far, std::uint16_t d) { return d == none ? so_far : d; };
                        std::exclusive_scan(tail[k].begin(), tail[k].end(), b.begin(), first == head[k].end() ? std::uint16_t(0) : *first, nearest);
                        std::exclusive_scan(head[k].rbegin(), head[k].rend(), a.rbegin(), last.empty() ? std::uint16_t(0) : last.front(), nearest);
                }
        }
        if (!captures) out.left_out = held[0].left + held[1].left;
        else for (std::size_t s : { 0, 1 })
                for (std::size_t d = 1; d < DEPTHS; ++d) if (held[s].depths[d] != 0) out.depths[s].emplace_hint(out.depths[s].end(), from_depth(int(d)), std::int64_t(held[s].depths[d]));
        // the terminals of a side: the values that occur, the most common first (of the dependency file the depth indices, or of a dtz the outcomes, of the .dtm their
        // halves, of the .wdl the outcomes), and per depth index its terminal
        struct Terminals {
                std::vector<std::uint16_t> value;
                std::array<std::uint16_t, DEPTHS> of{};
        };
        auto const terminals = [&](std::size_t from, auto const& value_of) {
                std::array<Terminals, 2> sides;
                std::ranges::transform(held, sides.begin(), [&](Held const& h) {
                        std::map<std::uint16_t, std::uint64_t> positions;
                        for (std::size_t d = from; d < DEPTHS; ++d) if (h.depths[d] != 0) positions[value_of(int(d))] += h.depths[d];
                        Terminals t;
                        std::ranges::copy(positions | std::views::keys, std::back_inserter(t.value));
                        std::ranges::stable_sort(t.value, std::ranges::greater{}, [&](std::uint16_t v) { return positions.at(v); });
                        for (std::size_t d = from; d < DEPTHS; ++d)
                                if (h.depths[d] != 0) t.of[d] = std::uint16_t(std::ranges::find(t.value, value_of(int(d))) - t.value.begin());
                        if (t.value.empty()) t.value.push_back(0);      // no win and no loss: a constant
                        return t;
                });
                return sides;
        };
        auto const wdl = terminals(0, [&](int d) { return std::uint16_t(outcome[std::size_t(d)]); });
        auto const dtm = !captures ? terminals(1, [](int d) { return std::uint16_t(depth_code(d)); }) : exits_end_count() ? wdl : terminals(0, [](int d) { return std::uint16_t(d); });
        // a source of the terminals of side s, without the draws (k = 0) or with them (k = 1); a don't-care gets the more
        // common one, so the lesser terminal, of those of the stored slots next to it on either side
        auto const source = [&](int s, std::size_t k, std::array<Terminals, 2> const& sides) {
                return [&, s, k, &t = sides[std::size_t(s)]](std::uint64_t lo, std::uint64_t hi, auto* out_) {
                        std::uint64_t const* const bits = dc[std::size_t(s)].data();
                        std::array<std::uint16_t, block_size> d;
                        std::array<std::uint16_t, block_size> left, right;
                        for (std::uint64_t b = lo / block_size; b * block_size < hi; ++b) {
                                std::uint64_t const at = b * block_size;
                                std::size_t const n = std::size_t(std::min<std::uint64_t>(block_size, size - at));
                                depths(s, at, std::span(d).first(n));
                                auto const left_out = [&](std::size_t i) { return (!captures && bits[(at + i) >> 6] >> ((at + i) & 63) & 1) || (k == 0 && d[i] == 0); };
                                std::uint16_t near = t.of[before[std::size_t(s)][k][b]];
                                for (std::size_t i = 0; i < n; ++i) left[i] = near = left_out(i) ? near : t.of[d[i]];
                                near = t.of[after[std::size_t(s)][k][b]];
                                for (std::size_t i = n; i-- > 0;) right[i] = near = left_out(i) ? near : t.of[d[i]];
                                std::size_t const first = std::size_t(std::max(lo, at) - at), last = std::size_t(std::min(hi, at + n) - at);
                                std::transform(left.begin() + std::ptrdiff_t(first), left.begin() + std::ptrdiff_t(last), right.begin() + std::ptrdiff_t(first), out_ + (at + first - lo),
                                               [](std::uint16_t x, std::uint16_t y) { return std::remove_reference_t<decltype(*out_)>(std::min(x, y)); });
                        }
                };
        };
        std::vector<std::pair<int, int>> tables;                // (kind, side to move)
        for (int k = captures ? 0 : only_outcomes() ? WDL : DEPTH; k < (captures ? 1 : 3); ++k) {
                out.t[std::size_t(k)].resize(std::size_t(ns));
                for (int s = 0; s < ns; ++s) if (k != 1 || out.kept < 0 || s == out.kept) tables.emplace_back(k, s);
        }
        auto const build = [&](std::pair<int, int> const& t) {
                auto const [k, s] = t;
                Held const& h = held[std::size_t(s)];
                if (k == 0) sub_table(part, k, s, source(s, 1, dtm), 0, dtm[std::size_t(s)].value, out);
                else if (k == 1) sub_table(part, k, s, source(s, 0, dtm), h.left + h.depths[0], dtm[std::size_t(s)].value, out);
                else sub_table(part, k, s, source(s, 1, wdl), h.left, wdl[std::size_t(s)].value, out);
        };
        // more than 256 values: a word per position while it is paired, not a byte, so no longer room for three at a time
        bool const words = std::ranges::any_of(dtm, [](Terminals const& t) { return t.value.size() > 256; });
        if (out.together && !words) std::for_each(policy, tables.begin(), tables.end(), build);
        else std::ranges::for_each(tables, build);
}

template<class Depths, class ExecutionPolicy>
void probe_sub_tables(slices::Part const& part, Depths const& depths, ExecutionPolicy const& policy, SubTables& out)
{
        sub_tables_from(part, depths, policy, false, out);
}

// The dependency file of material c, dep/<name>.dep: the depth index of every slot, the capture positions and the draws too,
// both sides to move, for the gens and the vers that read c. The final .dtm then needs one side: the one whose depths
// are the smaller here. Of a dtz it holds the outcomes, which do not tell the smaller side: kept_side does
template<class Depths, class ExecutionPolicy>
void dep_sub_tables(slices::Part const& part, Depths const& depths, ExecutionPolicy const& policy, SubTables& out)
{
        sub_tables_from(part, depths, policy, true, out);
        if (!exits_end_count() && out.t[0].size() == 2) out.kept = sub_table_bytes(out.t[0][1]) < sub_table_bytes(out.t[0][0]);
}

// the side to move that a .dtz with both keeps: the one whose sub-table is the smaller (as the command drop)
int kept_side(SubTables const& st) { return st.t[1].size() == 2 ? int(sub_table_bytes(st.t[1][1]) < sub_table_bytes(st.t[1][0])) : -1; }

// the files of material c from their sub-tables (those built): each the sub-tables concatenated (syzygy_layouts' pack),
// the tag in the header, the XXH64 after the end (seal_probe_file); written to <path>.part, then renamed. A line in the log
FileBytes write_files(std::string const& dir, Material c, SubTables const& st)
{
        auto const t = std::chrono::steady_clock::now();
        FileBytes out;
        std::string what;
        for (int k = 0; k < 3; ++k) {
                auto const& tk = st.t[std::size_t(k)];
                if (tk.empty()) continue;
                std::vector<sl::PackItem> items;
                for (std::size_t s = 0; s < tk.size(); ++s)
                        if (k != 1 || st.kept < 0 || int(s) == st.kept) items.push_back({ std::uint32_t(k == 2 ? 0 : 1), std::uint32_t(s), &tk[s] });
                std::vector<std::uint8_t> bytes = sl::pack(items);
                seal_probe_file(bytes, k);
                write_bytes(probe_path(dir, c, k), bytes);
                out.bytes[std::size_t(k)] = bytes.size();
                what += std::string(what.empty() ? "" : ", ") + file_kind(k) + "/" + probe_name(c) + "." + file_kind(k) + " " + thousands(bytes.size()) + " bytes ("
                        + std::format("{:.3f}", 8.0 * double(bytes.size()) / double(std::max<std::uint64_t>(tk.size() * mat_index(c).size, 1))) + " bits/pos, "
                        + per_byte(tk.size() * mat_index(c).size, bytes.size()) + " pos/byte)";
        }
        std::printf("%s files: %s (the sub-tables concatenated, tagged, XXH64 at the end), %s\n", rtb::date_time().c_str(), what.c_str(), duration(seconds_since(t)).c_str());
        std::fflush(stdout);
        return out;
}

// A probe file written while its sub-tables are made, the front part last (syzygy_layouts/package.hpp): the pages of a sub-table go
// to <path>.part and leave the memory; its grammar and its index, some thousandths of it, stay until finish()
class GrowingFile
{
        std::string path_;
        int kind_;
        std::FILE* f_ = nullptr;
        std::uint64_t at_ = 0;                                  // bytes written
        boost::hash2::xxhash_64 hash_;
        std::deque<std::pair<std::uint32_t, sl::Packed>> tables_;       // by side (SideTables' numbers)
        std::vector<sl::PackEntry> entries_;

        void write(std::uint8_t const* p, std::size_t n)
        {
                std::size_t const from = at_ == 0 ? sizeof(sl::PackHeader) : 0; // the header: hashed last
                for (std::size_t off = from; off < n; off += 4096) hash_.update(p + off, std::min<std::size_t>(4096, n - off));
                put(p, n);
                at_ += n;
        }
        void put(std::uint8_t const* p, std::size_t n) { if (std::fwrite(p, 1, n, f_) != n) failed(); }
        [[noreturn]] void failed() const { std::cerr << path_ << ": write failed" << std::endl; std::exit(1); }

public:
        GrowingFile(std::string path, int kind) : path_(std::move(path)), kind_(kind) {}
        GrowingFile(GrowingFile const&) = delete;
        GrowingFile& operator=(GrowingFile const&) = delete;
        ~GrowingFile() { if (f_) { std::fclose(f_); std::error_code ec; std::filesystem::remove(path_ + ".part", ec); } }

        void add(std::uint32_t side, sl::Packed&& table)
        {
                if (!f_) {
                        std::filesystem::create_directories(std::filesystem::path(path_).parent_path());
                        f_ = std::fopen((path_ + ".part").c_str(), "wb");
                        if (!f_) failed();
                        std::vector<std::uint8_t> const first(4096, 0);
                        write(first.data(), first.size());
                }
                sl::Packed& p = tables_.emplace_back(side, std::move(table)).second;
                sl::PackEntry& e = entries_.emplace_back(sl::entry_of({ std::uint32_t(kind_ == WDL ? 0 : 1), side, &p }));
                if (p.is_const || p.pri.size() <= 1) return;
                e.off[sl::SEC_DAT] = at_; e.len[sl::SEC_DAT] = sl::dat_bytes(p);
                std::fill(p.dat.begin() + std::ptrdiff_t(sl::dat_bytes(p)), p.dat.end(), std::uint8_t(0));
                p.dat.resize(xstd::align_up(std::size_t(sl::dat_bytes(p)), std::size_t(4096)), 0);
                write(p.dat.data(), p.dat.size());
                p.dat = {};
        }
        bool begun() const { return f_ != nullptr; }
        // the whole file on the disk under its name; its size
        std::uint64_t finish()
        {
                std::vector<std::size_t> order(tables_.size());
                std::ranges::iota(order, std::size_t(0));
                std::ranges::sort(order, {}, [&](std::size_t i) { return std::pair(tables_[i].first % 2, tables_[i].first); });
                std::vector<sl::PackItem> items;
                std::vector<sl::PackEntry> dir;
                for (std::size_t const i : order) {
                        items.push_back({ entries_[i].kind, tables_[i].first, &tables_[i].second });
                        dir.push_back(entries_[i]);
                }
                sl::PackHeader h{};
                std::vector<std::uint8_t> const last = sl::last_part(at_, items, std::move(dir), h);
                write(last.data(), last.size());
                set_tag(h, kind_);
                h.file_bytes = at_ + sl::LAST_TRAILER;
                hash_.update(&h, sizeof h);
                std::uint64_t const x = hash_.result();
                std::array<std::uint8_t, sl::LAST_TRAILER> le;
                for (std::size_t k = 0; k < le.size(); ++k) le[k] = std::uint8_t(x >> (8 * k));
                put(le.data(), le.size());
                std::rewind(f_);
                put(reinterpret_cast<std::uint8_t const*>(&h), sizeof h);
                if (std::fclose(std::exchange(f_, nullptr)) != 0 || !checkpoint::Checkpoint::publish(path_ + ".part", path_)) failed();
                return h.file_bytes;
        }
};

// The files of a material in slices. The .dtm keeps one side to move, the one that takes less: which one is decided when both
// together take DECIDE bytes, so no page of the other is written
class SliceFiles
{
        static constexpr std::uint64_t DECIDE = std::uint64_t(64) << 20;
        Material c_;
        slices::Slices const& cut_;
        bool choose_;
        int kept_ = -1;
        std::array<std::uint64_t, 2> bytes_{};                  // of the .dtm, while undecided
        std::vector<std::pair<std::uint32_t, sl::Packed>> waiting_;
        std::array<std::optional<GrowingFile>, 3> files_;

        void decide()
        {
                kept_ = int(bytes_[1] < bytes_[0]);
                for (auto& [side, table] : waiting_) if (int(side % 2) == kept_) files_[1]->add(side, std::move(table));
                waiting_.clear();
        }

public:
        SliceFiles(std::string const& dir, Material c, slices::Slices const& cut) : c_(c), cut_(cut), choose_(!one_sided(c) && !only_outcomes())
        {
                for (int k = 0; k < 3; ++k) files_[std::size_t(k)].emplace(probe_path(dir, c, k), k);
        }
        void add(std::uint64_t slice, SubTables&& st)
        {
                for (std::size_t k = 0; k < 3; ++k)
                        for (std::size_t s = 0; s < st.t[k].size(); ++s) {
                                // Black to move in a slice of a one-sided material: White to move in the slice of its mirror images
                                auto const side = std::uint32_t(one_sided(c_) && s == 1 ? 2 * cut_.mirrored(slice) : 2 * slice + s);
                                if (k != 1 || !choose_ || kept_ == int(s)) files_[k]->add(side, std::move(st.t[k][s]));
                                else if (kept_ < 0) { bytes_[s] += sub_table_bytes(st.t[k][s]); waiting_.emplace_back(side, std::move(st.t[k][s])); }
                        }
                if (choose_ && kept_ < 0 && bytes_[0] + bytes_[1] >= DECIDE) decide();
        }
        FileBytes finish()
        {
                if (choose_ && kept_ < 0) decide();
                FileBytes out;
                for (std::size_t k = 0; k < 3; ++k) if (files_[k]->begun()) out.bytes[k] = files_[k]->finish();
                return out;
        }
};

// ---- a material in slices

// The slices that are done, for the man moves from the later ones into them. They are kept in memory in chunks, lightly compressed,
// with the plies where a man move does not end the count and as outcomes where it does. The first lookup in a chunk
// unpacks it, and it stays so until there is no more room: the man moves of a configuration lead into a few others only, so its
// lookups are reads of plain memory. The slice being solved has its values in its own sink
class SolvedSlices final : public DepthSink<std::uint16_t>
{
        static constexpr std::uint64_t CHUNK = 8 * block_size;  // positions
        struct Kept {
                std::uint64_t size = 0;
                bool wide = false;                              // two bytes a position
                std::vector<std::vector<char>> packed;
                std::vector<std::pair<std::uint64_t, std::size_t>> on_disk;     // or, moved to the scratch file, where they are and their bytes
                mutable std::atomic<std::uint64_t> used = 0;    // the last slice that asked for it
                std::vector<std::atomic<std::uint8_t*>> raw;    // the unpacked ones

                std::uint64_t bytes(std::uint64_t k) const { return (std::min(size, (k + 1) * CHUNK) - k * CHUNK) << int(wide); }
        };
        slices::Slices const& cut_;
        bool one_, depths_;
        std::array<std::vector<Kept>, 2> kept_;                 // per side to move and slice
        DepthSink<std::uint16_t> const* current_ = nullptr;
        std::uint64_t slice_ = 0, room_ = 0, packed_room_ = 0;
        std::vector<std::uint64_t> last_;                       // per slice: the last one, as they are solved, that asks for it
        std::optional<PositionalFile> scratch_;
        std::uint64_t packed_ = 0, most_packed_ = 0, scratch_bytes_ = 0;
        std::uint64_t const build_ = [] { static std::uint64_t builds = 0; return ++builds; }();
        mutable std::atomic<std::uint64_t> unpacked_ = 0, times_ = 0;

        // where the positions with the men of p begin. The man moves of a configuration lead into a few others, each asked for by every
        // placement of the kings: a thread remembers the last ones
        slices::Slot first(Pos const& p) const
        {
                struct Seen {
                        std::uint64_t build = 0;
                        std::array<bitboard, 2> men{};
                        int stm = 0;
                        slices::Slot at{};
                };
                thread_local std::array<Seen, 64> seen;
                std::uint64_t h = std::uint64_t(p.stm);
                for (bitboard const& men : p.m) for (int b = 0; b < BLOCKS; ++b) h = (h ^ block_bits(men, b)) * 0x9E3779B97F4A7C15u;
                Seen& s = seen[h >> 58];
                if (s.build != build_ || s.stm != p.stm || s.men[0] != p.m[0] || s.men[1] != p.m[1]) s = { build_, { p.m[0], p.m[1] }, p.stm, cut_.first(p) };
                return s.at;
        }

        std::uint8_t const* unpack(Kept const& kept, std::uint64_t k) const
        {
                std::uint64_t const n = kept.bytes(k);
                auto mine = std::make_unique_for_overwrite<std::uint8_t[]>(n);
                thread_local std::vector<char> read;
                std::span<char const> packed;
                if (kept.on_disk.empty()) packed = kept.packed[k];
                else {
                        auto const [at, bytes] = kept.on_disk[k];
                        read.resize(bytes);
                        if (!scratch_->read_at(read.data(), bytes, at)) { std::cerr << "cannot read the scratch file of the slices" << std::endl; std::exit(1); }
                        packed = read;
                }
                kept.used.store(slice_, std::memory_order_relaxed);
                if (zdecompress(mine.get(), n, packed.data(), packed.size()) != n) { std::cerr << "zstd: a chunk of a slice does not unpack" << std::endl; std::abort(); }
                times_.fetch_add(1, std::memory_order_relaxed);
                std::uint8_t* found = nullptr;                  // two threads may unpack the same: the first one's stays
                if (!const_cast<std::atomic<std::uint8_t*>&>(kept.raw[k]).compare_exchange_strong(found, mine.get(), std::memory_order_acq_rel, std::memory_order_acquire)) return found;
                unpacked_.fetch_add(n, std::memory_order_relaxed);
                return mine.release();
        }
        void forget()
        {
                for (auto& side : kept_) for (Kept& kept : side) for (auto& raw : kept.raw) delete[] raw.exchange(nullptr, std::memory_order_relaxed);
                unpacked_ = 0;
        }

        static std::uint64_t bytes_of(Kept const& kept)
        {
                std::uint64_t n = 0;
                for (auto const& p : kept.packed) n += p.size();
                return n;
        }
        void drop(Kept& kept)
        {
                packed_ -= bytes_of(kept);
                kept.packed = {};
        }
        // the packed chunks of a slice to the scratch file (in EGDB_SCRATCH, else the store)
        void move_out(Kept& kept)
        {
                if (!scratch_) {
                        auto f = PositionalFile::scratch(std::getenv("EGDB_SCRATCH") ? std::string(std::getenv("EGDB_SCRATCH")) : g_dir, "slices");
                        if (!f) { std::cerr << f.error() << std::endl; std::exit(1); }
                        scratch_.emplace(std::move(*f));
                }
                for (auto const& p : kept.packed) {
                        if (!scratch_->write_at(p.data(), p.size(), scratch_bytes_)) { std::cerr << "cannot write the scratch file of the slices" << std::endl; std::exit(1); }
                        kept.on_disk.emplace_back(scratch_bytes_, p.size());
                        scratch_bytes_ += p.size();
                }
                drop(kept);
        }
        // when slice_ is solved: what no later slice asks for goes; of the rest what was not asked for longest is moved out, while it is too much
        void make_room()
        {
                for (auto& side : kept_)
                        for (std::uint64_t n = 0; n < side.size(); ++n)
                                if (last_[n] <= slice_ && !(side[n].packed.empty() && side[n].on_disk.empty())) {
                                        for (auto& raw : side[n].raw) if (auto const* const p = raw.exchange(nullptr, std::memory_order_relaxed)) { unpacked_ -= side[n].bytes(std::uint64_t(&raw - side[n].raw.data())); delete[] p; }
                                        drop(side[n]);
                                        side[n].on_disk = {};
                                        side[n].size = 0;       // asked for again: an error
                                }
                while (packed_ > packed_room_) {
                        Kept* oldest = nullptr;
                        for (auto& side : kept_) for (Kept& kept : side) if (!kept.packed.empty() && (!oldest || kept.used < oldest->used)) oldest = &kept;
                        move_out(*oldest);
                }
                most_packed_ = std::max(most_packed_, packed_);
        }

public:
        // room: the bytes the unpacked chunks may take before they are let go; packed_room: the packed ones before they go to a scratch file
        SolvedSlices(slices::Slices const& cut, bool one, std::uint64_t room, std::uint64_t packed_room)
                : cut_(cut), one_(one), depths_(!(only_outcomes() || man_moves_end_count())), room_(room), packed_room_(packed_room), last_(cut.last_users())
        {
                for (int s = 0; s < (one ? 1 : 2); ++s) kept_[std::size_t(s)] = std::vector<Kept>(cut.number());
                if (!one) return;                               // a slice is solved with its mirror image, when the first of the two is, and either asks
                auto const direct = last_;
                auto const solved = [&](std::uint64_t n) { return std::min(n, cut.mirrored(n)); };
                // (a user's number bounds when it is solved, if not tightly)
                for (std::uint64_t n = 0; n < last_.size(); ++n) last_[n] = std::max({ solved(n), direct[n], direct[cut.mirrored(n)] });
        }
        SolvedSlices(SolvedSlices const&) = delete;
        SolvedSlices& operator=(SolvedSlices const&) = delete;
        ~SolvedSlices() { forget(); }

        std::uint64_t times() const { return times_; }
        std::uint64_t most_packed() const { return most_packed_; }
        std::uint64_t scratch_bytes() const { return scratch_bytes_; }
        void solving(std::uint64_t slice, DepthSink<std::uint16_t> const& sink) { slice_ = slice; current_ = &sink; }
        // no lookup is under way: let go of the unpacked chunks if they take too much
        void tidy() { if (unpacked_ > room_) forget(); }

        // The slice is done: its depths, by side to move and cell. most: the largest of them
        template<class Depths, class ExecutionPolicy>
        void keep(slices::Part const& part, Depths const& depths, int most, ExecutionPolicy const& policy)
        {
                for (int s = 0; s < part.sides(); ++s) {
                        // Black to move in a one-sided material: White to move in the slice of the mirror images
                        Kept& kept = one_ && s == 1 ? kept_[0][cut_.mirrored(slice_)] : kept_[std::size_t(s)][slice_];
                        kept.size = part.size();
                        kept.wide = depths_ && most > 255;
                        std::uint64_t const chunks = (kept.size + CHUNK - 1) / CHUNK;
                        kept.packed.resize(chunks);
                        kept.raw = std::vector<std::atomic<std::uint8_t*>>(chunks);
                        auto const numbers = std::views::iota(std::uint64_t(0), chunks);
                        std::for_each(policy, numbers.begin(), numbers.end(), [&](std::uint64_t k) {
                                thread_local std::vector<std::uint16_t> codes;
                                thread_local std::vector<char> to;
                                std::uint64_t const n = kept.bytes(k) >> int(kept.wide);
                                codes.resize(n);
                                for (std::uint64_t at = 0; at < n; at += block_size) {
                                        std::uint64_t const lo = k * CHUNK + at;
                                        std::span const out = std::span(codes).subspan(at, std::min(block_size, n - at));
                                        if (one_ && s == 1) cut_.for_each_held(slice_, lo, lo + out.size(), [&](std::uint64_t i, std::uint64_t held) { depths(s, held, out.subspan(i - lo, 1)); });
                                        else depths(s, lo, out);
                                }
                                if (!depths_) for (std::uint16_t& d : codes) d = std::uint16_t(wdl_of(from_depth(d)) + 2);
                                auto* const bytes = reinterpret_cast<std::uint8_t*>(codes.data());
                                if (!kept.wide) for (std::uint64_t i = 0; i < n; ++i) bytes[i] = std::uint8_t(codes[i]);
                                to.resize(ZSTD_compressBound(kept.bytes(k)));
                                std::size_t const r = zcompress(to.data(), to.size(), bytes, kept.bytes(k), 1);
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                kept.packed[k].assign(to.begin(), to.begin() + std::ptrdiff_t(r));
                        });
                        kept.used = slice_;
                        packed_ += bytes_of(kept);
                }
                current_ = nullptr;
                make_room();
        }
        void begin_group(std::size_t, Group const&) override {}
        void end_group() override {}
        void put(int, std::uint64_t, Pos const&, std::uint16_t) override { std::abort(); }
        std::uint16_t at(int, std::uint64_t) const override { std::abort(); }
        std::uint16_t read(int side, Pos const& p) const override
        {
                if (one_ && side == 1) return read(0, mirror(p));
                slices::Slot at = first(p);
                if (current_ && one_ && at.slice != slice_ && at.slice == cut_.mirrored(slice_)) return current_->at(1, at.index + cut_.held_king_index(mirror(p)));    // the mirror image, with Black to move
                at.index += cut_.held_king_index(p);
                if (current_ && at.slice == slice_) return current_->at(side, at.index);
                Kept const& kept = kept_[std::size_t(side)][at.slice];
                if (kept.size == 0) { std::cerr << "a slice asked for before it is solved: " << fen_of(p) << std::endl; std::abort(); }
                std::uint64_t const k = at.index / CHUNK, i = at.index % CHUNK;
                std::uint8_t const* raw = kept.raw[k].load(std::memory_order_acquire);
                if (!raw) raw = unpack(kept, k);
                if (!depths_) return wdl::value(Outcome(int(raw[i]) - 2));
                return from_depth(kept.wide ? reinterpret_cast<std::uint16_t const*>(raw)[i] : raw[i]);
        }
};

// gen of a material in slices (src/slices.hpp), by configuration of the men: each is solved, compressed and forgotten before
// the next, so what it takes in memory is a slice and the files. The values are those of a build of the whole
template<class ExecutionPolicy>
bool build_slices(std::string const& dir, Material c, std::pair<std::uint64_t, std::uint64_t> const& buckets, ExecutionPolicy const& policy)
{
        auto const t0 = std::chrono::steady_clock::now();
        MatIndex const& mi = mat_index(c);
        bool const one = one_sided(c);
        slices::Slices const& cut = slices_of(c, buckets);
        if (!fits(c, slices_need(c, cut), true)) return false;
        std::cout << "slices: " << thousands(cut.number()) << ", " << buckets.first << " of White's men x " << buckets.second << " of Black's" << std::endl;
        g_dir = dir;
        open_inputs(dir, c);
        g_current = c;
        g_frozen = true;
        if (g_dep) g_inputs.open(c);
        g_stats = {};
        Granularity const granularity = std::exchange(g_granularity, Granularity::configuration);      // a man move leaves its group
        std::uint64_t const room = 2 * slices_largest(cut);
        std::uint64_t const need = slices_need(c, cut), claim = g_mem_mb != 0 ? g_mem_mb << 20 : physical_bytes() / 4 * 3;
        SolvedSlices done(cut, one, room, claim > need ? claim - need : 0);
        g_sink = &done;
        SliceFiles files(dir, c, cut);
        std::array<SideStats, 2> stats;
        std::array<Counts, 2> counts;
        double t_solve = 0, t_count = 0, t_dep = 0, t_final = 0, t_kept = 0, t_write = 0;
        std::uint64_t largest = 0, left_out = 0;
        reset_peak_rss();
        write_log_head();
        for (std::uint64_t n = 0; n < cut.number(); ++n) {
                if (one && cut.mirrored(n) < n) continue;               // solved with its mirror image
                auto const t = std::chrono::steady_clock::now();
                slices::Part const part{ .mi = &mi, .one = one && cut.mirrored(n) == n, .slices = &cut, .slice = n };
                std::uint64_t const size = part.size();
                largest = std::max(largest, size);
                std::unique_ptr<DepthSink<std::uint16_t>> sink;
                if (only_outcomes()) sink = wdl::make_sink(part);
                else sink = std::make_unique<ByteSink>(part);
                done.solving(n, *sink);
                std::vector<Group> groups(cut.configurations(n));
                for (std::uint64_t u = 0; u < groups.size(); ++u) {
                        Group& g = groups[u];
                        Pos p;
                        g.mi = &mi; g.K = g.P = mi.kings(); g.count = 1; g.only = cut.men(n, u);
                        mi.place(g.only, 0, 1, p);
                        g.white = white_tempo(p.m[0]);
                        g.distance = g.white + black_tempo(p.m[1]);
                }
                std::ranges::sort(groups, {}, &Group::only);            // the men index: a build order
                if (part.one) pair_twins(groups);
                std::vector<std::size_t> todo;
                for (std::size_t k = 0; k < groups.size(); ++k) if (!solved_with_twin(groups[k], k)) todo.push_back(k);
                solve_waves(groups, todo, policy, 2 * std::uint64_t(g_threads - 1) * mi.kings() <= size, [&](std::size_t k, auto const& how, bool alone) {
                        Group& g = groups[k];
                        g.load();
                        sink->begin_group(k, g);
                        solve_group(g, *sink, how, alone);
                        sink->end_group();
                        g.release();
                }, [&] { done.tidy(); });
                t_solve += seconds_since(t);
                auto lap = std::chrono::steady_clock::now();
                auto const timed = [&](double& sum) { sum += seconds_since(lap); lap = std::chrono::steady_clock::now(); };
                auto* const bytes = dynamic_cast<ByteSink*>(sink.get());
                auto const* const cells = dynamic_cast<wdl::Sink const*>(sink.get());
                if (bytes && bytes->beyond()) { std::cerr << "a depth beyond the last escape token" << std::endl; return false; }
                auto const depths = [&](int s, std::uint64_t lo, std::span<std::uint16_t> out) { if (bytes) bytes->depths(s, lo, out); else cells->depths(s, lo, out); };
                auto const held = [&](int s, std::uint64_t lo, std::span<std::uint16_t> out) { if (bytes) bytes->held_depths(s, lo, out); else cells->held_depths(s, lo, out); };
                SubTables st;
                std::array<Counts, 2> found;
                for (int s = 0; s < part.sides(); ++s) {
                        DepthCounts const per_depth = depth_counts(part, s, held, policy);
                        for (std::size_t d = 1; d < DEPTHS; ++d) if (per_depth[d] != 0) found[std::size_t(s)].emplace_hint(found[std::size_t(s)].end(), from_depth(int(d)), std::int64_t(per_depth[d]));
                        for (auto const& [value, m] : found[std::size_t(s)]) counts[one ? 0 : std::size_t(s)][value] += m;
                }
                timed(t_count);
                int most = 0;
                for (auto const& side : found) if (!side.empty()) for (std::uint16_t const v : side | std::views::keys) most = std::max(most, to_depth(v));
                done.keep(part, held, most, policy);
                if (bytes) bytes->to_file_order(policy);
                timed(t_kept);
                if (g_dep) dep_sub_tables(part, depths, policy, st);
                else st.depths = counts_of(part, depths, policy);
                timed(t_dep);
                if (st.depths != found) { std::cerr << probe_name(c) << ": the depths of a slice differ from those counted" << std::endl; return false; }
                st.kept = -1;                                           // the files choose the side to keep
                probe_sub_tables(part, depths, policy, st);
                left_out += st.left_out;
                timed(t_final);
                if (g_write_stats) longest_of_slice(part, one, found, depths, policy, stats);
                timed(t_count);
                files.add(n, std::move(st));
                timed(t_write);
        }
        g_inputs.close();
        g_sink = nullptr;
        g_frozen = false;
        g_granularity = granularity;
        if (g_write_stats) {
                for (int s = 0; s < sides(c); ++s) {
                        SideStats& S = stats[std::size_t(s)];
                        S.draws = mi.size;
                        for (auto const& [value, n] : counts[std::size_t(s)]) {
                                auto& v = is_win(value) ? S.win : S.loss;
                                v.resize(std::size_t(plies(value)) + 1, 0);
                                v.back() = std::uint64_t(n);
                                S.draws -= std::uint64_t(n);
                        }
                }
                write_stats_file(dir, c, mi, stats);
        }
        auto const tw = std::chrono::steady_clock::now();
        FileBytes const fb = files.finish();
        t_write += seconds_since(tw);
        std::uint64_t const positions = 2 * mi.size;
        double const sec = seconds_since(t0);
        std::cout << "material " << probe_name(c) << " " << metric_name() << " in slices: " << thousands(mi.men) << " configurations, " << thousands(positions) << " positions, the largest slice " << thousands(largest)
                  << " a side, peak RSS " << thousands(peak_rss_mb()) << " MB, " << duration(sec) << std::endl;
        std::cout << "probe files " << (only_outcomes() ? std::string() : probe_path(dir, c, DEPTH) + " " + thousands(fb.bytes[1]) + " bytes, ") << probe_path(dir, c, WDL) << " " << thousands(fb.bytes[2]) << " bytes ("
                  << thousands(left_out) << " capture positions left out): solve " << duration(t_solve) << ", counts " << duration(t_count) << ", dependency tables " << duration(t_dep) << ", probe files " << duration(t_final)
                  << ", writing " << duration(t_write) << ", kept for later slices " << duration(t_kept) << " (" << thousands(done.most_packed()) << " bytes at most, " << thousands(done.scratch_bytes()) << " to a scratch file, " << thousands(done.times()) << " times a chunk unpacked)" << std::endl;
        print_stats(c, positions, mi.men, sec);
        return true;
}

// ---- reading the probe files

// A finished material in memory (flatten_inputs): the depth index of every slot, a byte each, or two where a depth is
// beyond a byte (escape values in the file). The file leaves out the capture positions (their value is the best of their
// captures, recursively); here such a slot gets its value the first time it is looked up, and a bit says it has one, so
// that every capture position is resolved once. Concurrent lookups write the same value (relaxed stores, the bit with
// release after the value)
struct FlatTable {
        std::vector<std::uint8_t> v8;
        std::vector<std::uint16_t> v16;
        std::vector<std::uint64_t> known;                       // a bit per slot: a capture position's value is in place
        int at(std::uint64_t i) const { return v16.empty() ? v8[i] : v16[i]; }
        void put(std::uint64_t i, int d) { if (v16.empty()) v8[i] = std::uint8_t(d); else v16[i] = std::uint16_t(d); }
        std::uint64_t bytes() const { return v8.size() + 2 * v16.size() + 8 * known.size(); }
        bool memo_get(std::uint64_t i, int& d) const
        {
                if (!(std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(known[i >> 6])).load(std::memory_order_acquire) >> (i & 63) & 1)) return false;
                d = v16.empty() ? int(std::atomic_ref<std::uint8_t>(const_cast<std::uint8_t&>(v8[i])).load(std::memory_order_relaxed))
                                : int(std::atomic_ref<std::uint16_t>(const_cast<std::uint16_t&>(v16[i])).load(std::memory_order_relaxed));
                return true;
        }
        void mark_known(std::uint64_t i) { std::atomic_ref<std::uint64_t>(known[i >> 6]).fetch_or(std::uint64_t(1) << (i & 63), std::memory_order_release); }
        void memo_put(std::uint64_t i, int d)
        {
                if (v16.empty()) {
                        if (d > 254) return;                    // beyond a byte: not kept, resolved again next time
                        std::atomic_ref<std::uint8_t>(v8[i]).store(std::uint8_t(d), std::memory_order_relaxed);
                }
                else std::atomic_ref<std::uint16_t>(v16[i]).store(std::uint16_t(d), std::memory_order_relaxed);
                std::atomic_ref<std::uint64_t>(known[i >> 6]).fetch_or(std::uint64_t(1) << (i & 63), std::memory_order_release);
        }
};
struct ProbeFile { sl::Package K; std::array<SideTables, 2> side, wdl; mutable std::array<FlatTable, 2> flat; bool in_memory = false; };
std::map<std::pair<Material, int>, ProbeFile> g_files;          // (material, 0: .dtm, 1: .wdl); opened before the passes, then only read
struct DepFile { sl::Package K; std::array<SideTables, 2> side; };
std::map<Material, DepFile> g_dep_files;                      // the same, the dependency files

// the slices of a material, once per way to cut it
slices::Slices const& slices_of(Material m, std::pair<std::uint64_t, std::uint64_t> const& buckets)
{
        static std::map<std::tuple<Material, std::uint64_t, std::uint64_t>, slices::Slices> made;
        return made.try_emplace({ m, buckets.first, buckets.second }, m, buckets.first, buckets.second).first->second;
}

// what a sub-table is ready to be read with
void make_ready(sl::Package& K)
{
        for (sl::Table& t : K.tables) { t.len = t.g.len.data(); t.left = t.g.left.data(); t.right = t.g.right.data(); t.val = t.g.val.data(); t.val12 = t.g.val12.data(); }
}

// the sub-tables of a package of material m by side to move. An entry's side is 2 x its slice + the side to move. False: not
// those of this material, or not a whole side of them
bool by_side(sl::Package const& K, Material m, std::uint32_t kind, std::array<SideTables, 2>& side)
{
        MatIndex const& mi = mat_index(m);
        std::uint64_t n = 0;
        for (sl::PackEntry const& e : K.dir) n = std::max<std::uint64_t>(n, e.side / 2 + 1);
        auto const buckets = slices::buckets_of(mi, n);
        if (buckets.first == 0) return false;
        slices::Slices const* const cut = n == 1 ? nullptr : &slices_of(m, buckets);
        std::array<std::vector<sl::Table const*>, 2> tables;
        for (std::size_t i = 0; i < K.dir.size(); ++i) {
                sl::PackEntry const& e = K.dir[i];
                std::uint64_t const slice = e.side / 2;
                auto& t = tables[e.side % 2];
                if (e.kind != kind || int(e.side % 2) >= sides(m) || (!e.is_const && e.positions != (cut ? cut->size(slice) : mi.size))) return false;
                t.resize(n);
                if (std::exchange(t[slice], &K.tables[i])) return false;
        }
        for (int s : { 0, 1 }) {
                auto& t = tables[std::size_t(s)];
                if (std::ranges::contains(t, nullptr)) return false;
                side[std::size_t(s)] = { std::move(t), &mi, cut, s };
        }
        return true;
}

// a mapped package's tag against that of its kind, and its tables made ready to read
bool ready_package(sl::Package& K, std::string const& path, int kind, std::string* why)
{
        sl::PackHeader h;
        std::memcpy(&h, K.base, sizeof h);
        std::string const tag(reinterpret_cast<char const*>(h.unused), ::strnlen(reinterpret_cast<char const*>(h.unused), sizeof h.unused));
        if (tag != probe_tag(kind)) { *why = path + ": a file for \"" + tag + "\", not \"" + probe_tag(kind) + "\""; return false; }
        make_ready(K);
        return true;
}

bool open_dep_file(std::string const& dir, Material m, std::string* why)
{
        if (g_dep_files.contains(m)) return true;
        std::string const path = probe_path(dir, m, DEP);
        if (!std::filesystem::exists(path)) { *why = "missing " + path; return false; }
        DepFile& f = g_dep_files[m];
        auto const fail = [&](std::string const& w) { *why = w; g_dep_files.erase(m); return false; };
        if (!sl::open_package(path, f.K, why) || !ready_package(f.K, path, DEP, why)) return fail(*why);
        if (!by_side(f.K, m, 1, f.side)) return fail(path + ": an unexpected sub-table");
        for (std::size_t s = 0; s < std::size_t(sides(m)); ++s) if (!f.side[s]) return fail(path + ": a sub-table is missing");
        return true;
}

// open one probe file of a stored material (once): its tag, its sub-tables, their sizes
bool open_probe_file(std::string const& dir, Material m, int kind, std::string* why)
{
        int const k = kind == WDL ? 1 : 0;
        if (g_files.contains({ m, k })) return true;
        std::string const path = probe_path(dir, m, kind);
        if (g_frozen) { std::cerr << "not opened before the passes: " << path << std::endl; std::abort(); }
        if (!std::filesystem::exists(path)) { *why = "missing " + path; return false; }
        ProbeFile& f = g_files[{ m, k }];
        auto const fail = [&](std::string const& w) { *why = w; g_files.erase({ m, k }); return false; };
        if (!sl::open_package(path, f.K, why) || !ready_package(f.K, path, kind, why)) return fail(*why);
        if (!by_side(f.K, m, k == 1 ? 0 : 1, f.side)) return fail(path + ": an unexpected sub-table");
        int present = 0;
        for (int s = 0; s < sides(m); ++s) present += bool(f.side[std::size_t(s)]);
        if (present < (k == 1 ? sides(m) : 1)) return fail(path + ": a side is missing");       // the .dtm: one may be dropped
        return true;
}

// the .dtm of a material, with its .wdl: the .dtm leaves out the draws, and after the command drop one side to move
bool open_depth_files(std::string const& dir, Material m, std::string* why)
{
        if (!open_probe_file(dir, m, DEPTH, why) || !open_probe_file(dir, m, WDL, why)) return false;
        g_files.find({ m, 0 })->second.wdl = g_files.find({ m, 1 })->second.side;
        return true;
}

// the .dtm files of every material a build or a ver of c can reach: the materials its moves lead into, and theirs (a
// capture position is resolved through its captures). Also fills the index memo, so that the passes only read
void open_inputs(std::string const& dir, Material c)
{
        mat_index(c);
        mat_index(mirror_of(c));
        if (g_dep) {                                           // the dependency files of the materials one move leads into, nothing else
                for (Material const m : successors_of(c)) {
                        mat_index(m);
                        mat_index(mirror_of(m));
                        std::string why;
                        if (!open_dep_file(dir, m, &why)) { std::cerr << why << std::endl; std::exit(1); }
                        for (auto const& file : g_dep_files.at(m).K.files) file.prefetch(0, file.size());      // what is not in memory
                }
                return;
        }
        g_exits_in_final = exits_end_count() && !flat_inputs();
        std::vector<Material> todo = successors_of(c);
        std::set<Material> done;
        while (!todo.empty()) {
                Material const m = todo.back();
                todo.pop_back();
                if (!done.insert(m).second) continue;
                mat_index(m);
                mat_index(mirror_of(m));
                std::string why;
                bool const outcomes = g_exits_in_final;
                if (!(outcomes ? open_probe_file(dir, m, WDL, &why) : open_depth_files(dir, m, &why))) { std::cerr << why << std::endl; std::exit(1); }
                if (outcomes) for (auto const& file : g_files.at({ m, 1 }).K.files) file.prefetch(0, file.size());
                for (Material const n : successors_of(m)) todo.push_back(n);
        }
}

SideTables const& probe_table(Material m, int kind, int stm)
{
        auto it = g_files.find({ m, kind });
        if (it == g_files.end()) { std::cerr << "not opened before the passes: " << probe_name(m) << ' ' << file_kind(kind ? WDL : DEPTH) << std::endl; std::abort(); }
        return it->second.side[std::size_t(stm)];
}

Outcome probe_file_wdl(Pos const& p0);

// The value of a position of outcome w (from the .wdl files) in the finished materials, read from their files: nothing
// more to read for a draw; with a capture, or with its side to move dropped from the .dtm, its moves, of a win only
// those into a loss; else one read of the .dtm
std::uint16_t value_of_outcome(Pos const& p0, Outcome w);

// the outcome of the position a move leads to, from the .wdl files
Outcome next_file_wdl(Pos const& p, Move const& mv) { return wins_at_once(p, mv) ? outcome::lost : probe_file_wdl(mv.next); }

// the value of a move into outcome w for the side making it
std::uint16_t move_value_of_outcome(Pos const& p, Move const& mv, Outcome w)
{
        if (w == outcome::drawn) return 0;
        if (wins_at_once(p, mv) || goal_move(p, mv)) return goal_value(w);
        return moved(p, mv, value_of_outcome(mv.next, w));
}

std::uint16_t value_from_moves(Pos const& p0, Outcome w)
{
        std::uint16_t best = no_move_value();
        bool first = true;
        ludi_moves::for_each_move(p0, [&](Move const& mv) {
                // of a loss every move leads into a win; with a K-move rule it matters whether that is a cursed one
                Outcome const next = w > 0 || rule_plies() != 0 ? next_file_wdl(p0, mv) : outcome::won;
                if (w > 0 && next >= 0) return true;
                std::uint16_t const x = move_value_of_outcome(p0, mv, next);
                best = first ? x : better(best, x);
                first = false;
                return true;
        });
        return best;
}

std::uint16_t value_of_outcome(Pos const& p0, Outcome w)
{
        if (w == outcome::drawn) return 0;
        if ((p0.m[p0.stm] | p0.k[p0.stm]).empty()) return no_move_value();
        if (ludi_moves::has_capture(p0)) return value_from_moves(p0, w);
        Pos const p = build_pos(p0);
        Material const m = material_of(p);
        auto const it = g_files.find({ m, 0 });
        if (it == g_files.end()) { std::cerr << "not opened before the passes: " << probe_name(m) << ' ' << file_kind(DEPTH) << std::endl; std::abort(); }
        SideTables const& T = it->second.side[std::size_t(p.stm)];
        return T ? from_depth(depth_of_code(T.code(p), w)) : value_from_moves(p0, w);
}

// the value of a position of a finished material from its .dtm and .wdl files: the best of its captures if the side to
// move has one, else a draw by the .wdl or a read of the .dtm. p: p0 as stored (build_pos), in material m
std::uint16_t probe_file_value(Pos const& p0, Pos const& p, Material m)
{
        auto it = g_files.find({ m, 0 });
        if (it == g_files.end()) { std::cerr << "not opened before the passes: " << probe_name(m) << ' ' << file_kind(DEPTH) << std::endl; std::abort(); }
        ProbeFile const& f = it->second;
        if (f.in_memory) {
                FlatTable& F = f.flat[std::size_t(p.stm)];
                std::uint64_t const i = mat_index(m).index(p);
                int d;
                if (F.memo_get(i, d)) return from_depth(d);     // known: no capture, or resolved before
                if (!ludi_moves::has_capture(p0)) { F.mark_known(i); return from_depth(F.at(i)); }
                std::uint16_t const v = value_from_successors(p0);
                F.memo_put(i, to_depth(v));
                return v;
        }
        return value_of_outcome(p0, probe_file_wdl(p0));
}

// The inputs of a build of c: its successors' dependency files (open_inputs)
void Inputs::open(Material c)
{
        radix_ = std::size_t(c.pieces()) + 1;
        table_.assign(radix_ * radix_ * radix_ * radix_, {});
        for (Material const m : successors_of(c)) {
                DepFile const& f = g_dep_files.at(m);
                Input in{ .index = &mat_index(m), .one = one_sided(m) };
                if (f.side[0].slices) in.sliced = &f.side;
                else for (int s = 0; s < sides(m); ++s) in.side[std::size_t(s)] = f.side[std::size_t(s)].table[0];
                table_[key(m)] = in;
                if (Material const w = mirror_of(m); !stored(w)) { in.mirrored = true; table_[key(w)] = in; }
        }
}

// every value of a sub-table without values beyond a byte: its pages side by side, each to its own place
template<class ExecutionPolicy>
bool decode_bytes(sl::Table const& T, std::uint64_t size, std::vector<std::uint8_t>& out, ExecutionPolicy const& policy, std::string* why)
{
        if (T.is_const) { out.assign(size, std::uint8_t(T.const_value)); return true; }
        if (T.positions != size) { *why = "a sub-table of the wrong size"; return false; }
        sl::Decoder const decode(T);
        std::vector<std::uint32_t> pages(T.num_pages);
        std::iota(pages.begin(), pages.end(), 0u);
        out.resize(size);
        bool const ok = !pages.empty() && decode.begin(0) == 0 && decode.begin(T.num_pages) == size &&
                        std::ranges::all_of(pages, [&](std::uint32_t b) { return decode.begin(b) <= decode.begin(b + 1); }) &&
                        std::all_of(policy, pages.begin(), pages.end(), [&](std::uint32_t b) { std::string w; return decode.page(b, out.data() + decode.begin(b), &w); });
        if (!ok && sl::decode_all(T, out, why)) *why = "its pages do not hold its positions";      // again in turn, for what is wrong
        return ok;
}

// whether a sub-table of depth codes may have a depth beyond a byte (254: the memo of a flat table needs the last)
bool beyond_byte(sl::Table const& T)
{
        auto const beyond = [](int code) { return std::max(depth_of_code(code, outcome::won), depth_of_code(code, outcome::cursed)) > 254; };
        if (T.is_const) return beyond(int(T.const_value));
        return std::ranges::any_of(T.g.val12, [&](std::uint16_t v) { return v != 0xffff && beyond(v); });
}

// every depth code of a sub-table: a byte each, or two if one's depth is beyond a byte
template<class ExecutionPolicy>
bool decode_depth_table(sl::Table const& T, std::uint64_t size, FlatTable& F, ExecutionPolicy const& policy, std::string* why)
{
        if (!beyond_byte(T)) return decode_bytes(T, size, F.v8, policy, why);
        if (!T.is_const && T.positions != size) { *why = "a sub-table of the wrong size"; return false; }
        F.v16.assign(size, std::uint16_t(T.is_const ? T.const_value : 0));
        if (!T.is_const) for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                for (std::uint64_t i = a; i < b; ++i) F.v16[i] = std::uint16_t(T.fn(T, i));      // one at a time
        });
        return true;
}

// The same of a whole side to move, in the order of the material's index: put(i, x) for what decode(table, positions, block, x)
// made of a slice's sub-table
template<class T, class ExecutionPolicy, class Decode, class Put>
bool decode_slices(SideTables const& side, ExecutionPolicy const& policy, Decode const& decode, Put const& put)
{
        for (std::uint64_t n = 0; n < side.table.size(); ++n) {
                T block;
                std::uint64_t const size = side.slices->size(n);
                if (!decode(*side.table[n], size, block)) return false;
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        side.slices->for_each_position(n, a, b, side.stm, [&](std::uint64_t i, Pos const& p) { put(side.index->index(p), block, i); });
                });
        }
        return true;
}
template<class ExecutionPolicy>
bool decode_bytes(SideTables const& side, std::uint64_t size, std::vector<std::uint8_t>& out, ExecutionPolicy const& policy, std::string* why)
{
        if (!side.slices) return decode_bytes(*side.table[0], size, out, policy, why);
        using Block = std::vector<std::uint8_t>;
        out.resize(size);
        return decode_slices<Block>(side, policy, [&](sl::Table const& T, std::uint64_t n, Block& b) { return decode_bytes(T, n, b, policy, why); },
                                    [&](std::uint64_t to, Block const& b, std::uint64_t i) { out[to] = b[i]; });
}
template<class ExecutionPolicy>
bool decode_depth_table(SideTables const& side, std::uint64_t size, FlatTable& F, ExecutionPolicy const& policy, std::string* why)
{
        if (!side.slices) return decode_depth_table(*side.table[0], size, F, policy, why);
        if (std::ranges::any_of(side.table, [](sl::Table const* T) { return beyond_byte(*T); })) F.v16.resize(size); else F.v8.resize(size);
        return decode_slices<FlatTable>(side, policy, [&](sl::Table const& T, std::uint64_t n, FlatTable& b) { return decode_depth_table(T, n, b, policy, why); },
                                        [&](std::uint64_t to, FlatTable const& b, std::uint64_t i) { F.put(to, b.at(i)); });
}

// the depth index of every slot of side s of a finished material from its .dtm and .wdl files, 0 at the draws (a capture
// position: any value)
template<class ExecutionPolicy>
bool decode_depths(Material m, int s, FlatTable& F, ExecutionPolicy const& policy, std::string* why)
{
        std::uint64_t const size = mat_index(m).size;
        ProbeFile const& f = g_files.find({ m, 0 })->second;
        std::vector<std::uint8_t> w;
        if (!decode_bytes(f.wdl[std::size_t(s)], size, w, policy, why)) return false;
        if (SideTables const& T = f.side[std::size_t(s)]) {
                if (!decode_depth_table(T, size, F, policy, why)) return false;
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {        // the depth of a code and an outcome
                        for (std::uint64_t i = a; i < b; ++i) { Outcome const o = outcome_of_code(w[i]); F.put(i, o == outcome::drawn ? 0 : depth_of_code(F.at(i), o)); }
                });
                return true;
        }
        F.v16.assign(size, 0);                                  // the side dropped: each position from its moves
        for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                for (std::uint64_t i = a; i < b; ++i) {
                        Outcome const o = outcome_of_code(w[i]);
                        if (o == outcome::drawn) continue;
                        Pos p;
                        mat_index(m).pos(i, s, p);
                        if (!ludi_moves::has_capture(p)) F.v16[i] = std::uint16_t(to_depth(value_from_moves(p, o)));
                }
        });
        if (std::ranges::max(F.v16) <= 254) { F.v8.assign(F.v16.begin(), F.v16.end()); F.v16 = {}; }
        return true;
}

// The .dtm files opened by open_inputs (all but c's own), decoded into memory (for the command dep, which resolves every
// capture position of a finished material through them; EGDB_FLAT=0: not; EGDB_FLAT_MB=n:
// at most n MB, the materials with the fewest pieces first; the others are read from their files). All the sub-tables
// are decoded side by side; the capture positions get their values as they are looked up (FlatTable)
template<class ExecutionPolicy>
void flatten_inputs(Material c, ExecutionPolicy const& policy)
{
        if (char const* e = std::getenv("EGDB_FLAT"); e && *e == '0') return;
        auto const t0 = std::chrono::steady_clock::now();
        std::uint64_t const budget = std::getenv("EGDB_FLAT_MB") ? std::stoull(std::getenv("EGDB_FLAT_MB")) << 20 : ~std::uint64_t(0);
        std::vector<Material> ms;
        for (auto const& [k, f] : g_files) if (k.second == 0 && k.first != c && !f.in_memory) ms.push_back(k.first);
        std::ranges::stable_sort(ms, {}, [](Material m) { return m.pieces(); });
        std::uint64_t total = 0;
        std::size_t n = 0;
        for (; n < ms.size(); ++n) {
                std::uint64_t const sz = mat_index(ms[n]).size;  // a byte per slot (two only beyond a byte) and a bit (known)
                std::uint64_t const b = std::uint64_t(sides(ms[n])) * (sz + (sz + 63) / 64 * 8);
                if (total + b > budget) break;
                total += b;
        }
        std::size_t const opened = ms.size();
        ms.resize(n);
        std::vector<std::pair<Material, int>> subs;
        for (Material const m : ms) for (int s = 0; s < sides(m); ++s) subs.emplace_back(m, s);
        std::atomic<bool> failed{ false };
        std::for_each(policy, subs.begin(), subs.end(), [&](std::pair<Material, int> const& ms_) {
                auto const [m, s] = ms_;
                ProbeFile& f = g_files.find({ m, 0 })->second;
                std::string why;
                if (!decode_depths(m, s, f.flat[std::size_t(s)], policy, &why)) { std::cerr << probe_name(m) << ": " << why << std::endl; failed = true; }
        });
        if (failed) std::exit(1);
        double const t_decode = seconds_since(t0);
        for (Material const m : ms) {
                ProbeFile& f = g_files.find({ m, 0 })->second;
                for (int s = 0; s < sides(m); ++s) f.flat[std::size_t(s)].known.assign((mat_index(m).size + 63) / 64, 0);
                f.in_memory = true;
        }
        g_inputs_in_memory = ms.size() == opened;
        std::uint64_t bytes = 0;
        for (Material const m : ms) for (auto const& F : g_files.find({ m, 0 })->second.flat) bytes += F.bytes();
        std::cout << "inputs in memory: " << ms.size() << " of " << opened << " materials, " << thousands(bytes >> 20) << " MB, decoded in " << duration(t_decode) << std::endl;
}

// win, draw or loss from the .wdl files (the search's lookup): the best of the captures, or one read
Outcome probe_file_wdl(Pos const& p0)
{
        if ((p0.m[p0.stm] | p0.k[p0.stm]).empty()) return wdl_of(no_move_value());
        if (ludi_moves::has_capture(p0)) {
                Outcome best = outcome::lost;
                ludi_moves::for_each_move(p0, [&](Move const& mv) {
                        best = std::max(best, Outcome(-next_file_wdl(p0, mv)));
                        return best != outcome::won;
                });
                return best;
        }
        Pos const p = build_pos(p0);
        Material const m = material_of(p);
        return outcome_of_code(probe_table(m, 1, p.stm).code(p));
}

// what a check of a block's positions finds, added up over the blocks (reduce_blocks)
struct Tally {
        std::uint64_t compared = 0, skipped = 0, depths = 0, outcomes = 0;      // positions compared and not; depths and outcomes that differ
        Tally operator+(Tally const& o) const { return { compared + o.compared, skipped + o.skipped, depths + o.depths, outcomes + o.outcomes }; }
};

// tbver <dir> wp bp wm bm (the program tbver, Ronald's rtbver): ver of a material's probe files. Its values are
// rebuilt from its .dtm file alone, as the search sees them (a position whose side to move has a capture: the best of
// its captures, into the other materials, read from their .dtm files), and then every position of both sides is checked:
// its value equals the best of its moves, and where the .wdl stores an outcome it is the outcome of that value. A
// material's ver needs only finished probe files; the Snakefile runs it after the vers of the materials its moves lead
// into. EGDB_TBVER_FAULT=k changes one stored depth (the first win or loss from slot k on, by two plies) before the check,
// to test it.
template<class ExecutionPolicy>
bool tbver_material(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        auto const t0 = std::chrono::steady_clock::now();
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        std::uint64_t const size = mi.size;
        int const ns = sides(c);
        open_inputs(dir, c);
        std::string why;
        if (!open_depth_files(dir, c, &why)) { std::cerr << why << std::endl; return false; }
        // the depths and outcomes of both sides, before c's values are looked up in the sink: a side dropped from the .dtm
        // is found from its moves, through the files
        std::array<FlatTable, 2> depths;
        std::array<std::vector<std::uint8_t>, 2> outcomes;
        for (int s = 0; s < ns; ++s)
                if (!decode_depths(c, s, depths[std::size_t(s)], policy, &why) || !decode_bytes(probe_table(c, 1, s), size, outcomes[std::size_t(s)], policy, &why)) {
                        std::cerr << probe_name(c) << ": " << why << std::endl; return false;
                }
        g_current = c;
        g_frozen = true;
        ByteSink sink(whole_of(c));
        g_sink = &sink;
        Tally stored_slots, against_moves;                      // stored positions against the .wdl; every position against its moves
        std::array<std::vector<std::uint64_t>, 2> cap;                 // the capture positions, a bit per slot
        for (int s = 0; s < ns; ++s) {
                FlatTable& d = depths[std::size_t(s)];
                std::vector<std::uint8_t> const& w = outcomes[std::size_t(s)];
                if (char const* f = std::getenv("EGDB_TBVER_FAULT"); f && s == 0)       // a test of the check: one stored depth two plies longer
                        for (std::uint64_t k = 0; k < size; ++k) {
                                std::uint64_t const i = (std::stoull(f) + k) % size;
                                Pos p;
                                mi.pos(i, s, p);
                                if (ludi_moves::has_capture(p) || d.at(i) == 0) continue;
                                d.put(i, d.at(i) + 2);
                                std::cerr << "tbver: EGDB_TBVER_FAULT: the stored depth of slot " << i << " of side " << s << " changed" << std::endl;
                                break;
                        }
                cap[std::size_t(s)].assign((size + 63) / 64, 0);
                stored_slots = stored_slots + reduce_blocks<Tally>(policy, size, [&](std::uint64_t a, std::uint64_t b) {     // blocks of whole words
                        Tally t;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                if (ludi_moves::has_capture(p)) { cap[std::size_t(s)][i >> 6] |= std::uint64_t(1) << (i & 63); ++t.skipped; continue; }
                                std::uint16_t const v = from_depth(d.at(i));
                                sink.put_slot(s, i, v);
                                ++t.compared;
                                if (outcome_of_code(w[i]) != wdl_of(v) && t.outcomes++ < 3) std::cerr << "W " << fen_of(p) << " ." << file_kind(WDL) << ' ' << int(w[i]) << " ." << file_kind(DEPTH) << ' ' << show_value(v) << std::endl;
                        }
                        return t;
                });
        }
        // the capture positions: their moves lead into the other materials only
        for (int s = 0; s < ns; ++s)
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        for (std::uint64_t i = a; i < b; ++i) {
                                if (!(cap[std::size_t(s)][i >> 6] >> (i & 63) & 1)) continue;
                                Pos p;
                                mi.pos(i, s, p);
                                sink.put_slot(s, i, value_from_successors(p));
                        }
                });
        // the check: every position of both sides to move against its moves
        for (int s : { 0, 1 })
                against_moves = against_moves + reduce_blocks<Tally>(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        Tally t;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                std::uint16_t const v = probe(p), sv = value_from_successors(p);
                                if (v != sv && t.depths++ < 3) std::cerr << "S " << fen_of(p) << " ." << file_kind(DEPTH) << ' ' << show_value(v) << " from its moves " << show_value(sv) << std::endl;
                                ++t.compared;
                        }
                        return t;
                });
        g_frozen = false;
        g_sink = nullptr;
        bool const ok = against_moves.depths == 0 && stored_slots.outcomes == 0 && !sink.beyond();
        std::cout << "tbver " << probe_name(c) << ' ' << metric_name() << ": " << thousands(against_moves.compared) << " positions checked against their moves (stored " << thousands(stored_slots.compared) << ", captures "
                  << thousands(stored_slots.skipped) << (ns == 1 ? ", one side: the other its mirror image" : "") << "), " << thousands(against_moves.depths) << " differ from their moves, "
                  << thousands(stored_slots.outcomes) << " stored outcomes differ from the ." << file_kind(WDL) << ", " << duration(seconds_since(t0)) << ", peak RSS " << thousands(peak_rss_mb()) << " MB"
                  << (ok ? ", ok" : ", DIFFERENCES") << std::endl;
        return ok;
}

// check <dir> <name>: the integrity of a material's two probe files, without its values (a database project's ctest):
// each file's size against its header, the XXH64 at the end against its bytes, the tag (rules, objective, board, kind),
// and the package's structure as a probe opens it. The files are read from the disk, not from the system's cache (where that
// can be asked for). check <dir>: every file of the store. 0 both sound, 1 damaged or only one there, 77 neither (not built yet)
int check_material(std::string const& dir, std::string const& name)
{
        int np = 0, wp = 0, bp = 0, wm = 0, bm = 0;
        if (std::sscanf(name.c_str(), "%d-%d-%d-%d-%d", &np, &wp, &bp, &wm, &bm) != 5 || np != wp + bp || wm > wp || bm > bp || wm < 0 || bm < 0) {
                std::cerr << "check: not a material name (np-wp-bp-wm-bm): " << name << std::endl;
                return 2;
        }
        Material const m{ wm, wp - wm, bm, bp - bm };
        if (!stored(m) || probe_name(m) != name) { std::cerr << "check: " << name << " is not a stored material of this board" << std::endl; return 2; }
        bool const has_dtm = std::filesystem::exists(probe_path(dir, m, DEPTH)), has_wdl = std::filesystem::exists(probe_path(dir, m, WDL));
        if (!has_dtm && !has_wdl) { std::cout << "check " << name << ": not built" << std::endl; return 77; }
        bool ok = true;
        for (int const kind : { DEPTH, WDL }) {
                std::string const path = probe_path(dir, m, kind);
                drop_from_cache(path);
                std::ifstream in(path, std::ios::binary | std::ios::ate);
                if (!in) { std::cout << "check " << name << ": " << path << " missing" << std::endl; ok = false; continue; }
                std::vector<std::uint8_t> bytes(std::size_t(in.tellg()));
                in.seekg(0);
                if (!in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()))) { std::cout << "check " << name << ": cannot read " << path << std::endl; ok = false; continue; }
                sl::PackHeader h{};
                if (bytes.size() < sizeof h + 8) { std::cout << "check " << name << ": " << path << " too short" << std::endl; ok = false; continue; }
                std::memcpy(&h, bytes.data(), sizeof h);
                std::uint64_t trailer = 0;
                for (int k = 0; k < 8; ++k) trailer |= std::uint64_t(bytes[bytes.size() - 8 + std::size_t(k)]) << (8 * k);
                std::uint64_t const x = probe_file_hash(std::span(bytes).first(bytes.size() - 8));
                std::string why;
                if (h.file_bytes != bytes.size()) why = std::format("{} bytes, the header says {}", bytes.size(), h.file_bytes);
                else if (x != trailer) why = std::format("XXH64 {:016x}, the file ends with {:016x}", x, trailer);
                else if (!open_probe_file(dir, m, kind, &why)) {}
                else why.clear();
                if (!why.empty()) { std::cout << "check " << name << ": " << path << ": " << why << std::endl; ok = false; continue; }
                std::cout << "check " << name << ": " << file_kind(kind) << " ok, " << thousands(bytes.size()) << " bytes, XXH64 " << std::format("{:016x}", x) << std::endl;
        }
        return ok ? 0 : 1;
}

int check_store(std::string const& dir)
{
        std::set<std::string> names;
        for (std::string const kind : { file_kind(DEPTH), file_kind(WDL) })
                if (std::filesystem::is_directory(dir + "/" + kind))
                        for (auto const& e : std::filesystem::directory_iterator(dir + "/" + kind))
                                if (e.path().extension() == "." + kind) names.insert(e.path().stem().string());
        auto const bad = std::ranges::count_if(names, [&](std::string const& n) { return check_material(dir, n) != 0; });
        std::cout << "check: " << names.size() << " materials, " << bad << " not sound" << std::endl;
        return names.empty() ? 77 : bad == 0 ? 0 : 1;
}

// whether every page of c's input files has the CRC written in it: a page that went bad after its material's ver gives c's
// gen and ver the same wrong values. After c's gen, so that a page that went bad during it counts too
template<class ExecutionPolicy>
bool sound_inputs(Material c, ExecutionPolicy const& policy)
{
        return std::ranges::all_of(successors_of(c), [&](Material const m) {
                DepFile const& f = g_dep_files.at(m);
                return std::ranges::all_of(f.K.tables, [&](sl::Table const& T) {
                        if (T.is_const) return true;
                        sl::Decoder const decode(T);
                        std::vector<std::uint32_t> pages(T.num_pages);
                        std::iota(pages.begin(), pages.end(), 0u);
                        bool const ok = std::all_of(policy, pages.begin(), pages.end(), [&](std::uint32_t b) { return decode.sound(b); });
                        if (!ok) std::cerr << probe_path(g_dir, m, DEP) << ": page CRC" << std::endl;
                        return ok;
                });
        });
}

// ver of material c of a dtm with the dependency files (the default; EGDB_DEP=0: tbver_material). (1) The successor check: c's values read from its dependency file
// (dep/<name>.dep, every position), and every position stored, the capture positions too, against its
// moves: into c from those values, into the other materials from their dependency files (one read each, verified by their own
// vers). (2) The final files: at every position without a capture, the .dtm holds the dependency file's depth index and the
// .wdl its outcome (a comparison, no moves: the search resolves a capture position through its captures, into smaller
// materials whose final files equal their dependency files in the same way, so by induction it finds the dependency file's value).
// EGDB_TBVER_FAULT=k changes one depth of the dependency file (the first win or loss from slot k on, by two plies; with
// EGDB_TBVER_FAULT_CAPTURE=1 at a capture position) before the checks, to test them.
template<class ExecutionPolicy>
bool tbver_dep_material(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        auto const t0 = std::chrono::steady_clock::now();
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        std::uint64_t const size = mi.size;
        int const ns = sides(c);
        open_inputs(dir, c);                                    // g_dep: the dependency files of the materials one move leads into
        std::string why;
        if (!open_dep_file(dir, c, &why) || !open_depth_files(dir, c, &why)) { std::cerr << why << std::endl; return false; }
        if (!sound_inputs(c, policy)) return false;
        g_current = c;
        g_frozen = true;
        ByteSink sink(whole_of(c));
        g_sink = &sink;
        g_inputs.open(c);
        Tally against_moves, files;                             // every position against its moves; the final files against the dependency file
        // c's values from its dependency file, into the sink
        for (int s = 0; s < ns; ++s) {
                FlatTable f;
                if (!decode_depth_table(g_dep_files.at(c).side[std::size_t(s)], size, f, policy, &why)) { std::cerr << probe_name(c) << " dep: " << why << std::endl; return false; }
                if (char const* e = std::getenv("EGDB_TBVER_FAULT"); e && s == 0) {
                        bool const at_capture = std::getenv("EGDB_TBVER_FAULT_CAPTURE") && *std::getenv("EGDB_TBVER_FAULT_CAPTURE") == '1';
                        for (std::uint64_t k = 0; k < size; ++k) {
                                std::uint64_t const i = (std::stoull(e) + k) % size;
                                Pos p;
                                mi.pos(i, s, p);
                                if (ludi_moves::has_capture(p) != at_capture || f.at(i) == 0) continue;
                                f.put(i, f.at(i) + 2);
                                std::cerr << "tbver: EGDB_TBVER_FAULT: the dependency file's depth of slot " << i << " of side " << s << (at_capture ? " (a capture position)" : "") << " changed" << std::endl;
                                break;
                        }
                }
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        for (std::uint64_t i = a; i < b; ++i) sink.put_slot(s, i, from_depth(f.at(i)));
                });
        }
        auto const t1 = std::chrono::steady_clock::now();
        // (1) every position stored against its moves. (EGDB_TBVER_BOTH=1, a test of the mirror image: of a one-sided material
        // the other side to move too, the same values)
        for (int s = 0; s < (std::getenv("EGDB_TBVER_BOTH") ? 2 : ns); ++s)
                against_moves = against_moves + reduce_blocks<Tally>(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        Tally t;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                std::uint16_t const v = probe(p), sv = value_from_successors(p);
                                if (v != sv && t.depths++ < 3) std::cerr << "S " << fen_of(p) << " dep " << show_value(v) << " from its moves " << show_value(sv) << std::endl;
                                ++t.compared;
                        }
                        return t;
                });
        double const t_succ = seconds_since(t1);
        auto const t2 = std::chrono::steady_clock::now();
        // (2) the final files against the dependency file, the positions without a capture; of the .dtm the side it has (the depths
        // of the other are found from the moves, which (1) checked)
        for (int s = 0; s < ns; ++s) {
                FlatTable d;
                std::vector<std::uint8_t> w;
                bool const has = bool(g_files.find({ c, 0 })->second.side[std::size_t(s)]);
                if ((has && !decode_depths(c, s, d, policy, &why)) || !decode_bytes(probe_table(c, 1, s), size, w, policy, &why)) {
                        std::cerr << probe_name(c) << ": " << why << std::endl; return false;
                }
                files = files + reduce_blocks<Tally>(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        Tally t;
                        std::array<std::uint16_t, block_size> dep;
                        sink.depths(s, a, std::span(dep).first(b - a));
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                if (ludi_moves::has_capture(p)) continue;
                                std::uint16_t const f = dep[i - a], v = from_depth(f);
                                if (has && d.at(i) != f && t.depths++ < 3) std::cerr << "D " << fen_of(p) << " ." << file_kind(DEPTH) << ' ' << d.at(i) << " dep " << f << std::endl;
                                if (outcome_of_code(w[i]) != wdl_of(v) && t.outcomes++ < 3) std::cerr << "W " << fen_of(p) << " ." << file_kind(WDL) << ' ' << int(w[i]) << " dep " << show_value(v) << std::endl;
                                ++t.compared;
                        }
                        return t;
                });
        }
        double const t_cmp = seconds_since(t2);
        g_frozen = false;
        g_sink = nullptr;
        bool const ok = against_moves.depths == 0 && files.depths == 0 && files.outcomes == 0 && !sink.beyond();
        std::cout << "tbver " << probe_name(c) << ' ' << metric_name() << " (dependency files): " << thousands(against_moves.compared) << " positions checked against their moves ("
                  << duration(t_succ) << "), " << against_moves.depths << " differ; " << thousands(files.compared) << " positions of the ." << file_kind(DEPTH) << " and ." << file_kind(WDL) << " compared with the dependency file ("
                  << duration(t_cmp) << "), " << files.depths << " ." << file_kind(DEPTH) << " and " << files.outcomes << " ." << file_kind(WDL) << " differ; " << duration(seconds_since(t0)) << ", peak RSS "
                  << peak_rss_mb() << " MB" << (ok ? ", ok" : ", DIFFERENCES") << std::endl;
        return ok;
}

// ver of material c of a dtz or a dtc with the dependency files, which hold outcomes only: the depths come from the .dtz. (1) c's values: of a
// side to move that the .dtz has, its depths, and the capture positions from their moves, into other materials; then, of a side it
// lacks, every position from its moves. (2) The .wdlk at every position without a capture, and the dependency file at every
// position, against their outcomes. (3) The depths of the .dtz against the moves. So the moves of every position are made once.
// EGDB_TBVER_FAULT=k changes one depth of the .dtz (of the first win or loss from slot k on, by a ply), or with
// EGDB_TBVER_FAULT_CAPTURE=1 one outcome of the dependency file at a capture position, before the checks, to test them.
template<class ExecutionPolicy>
bool tbver_outcomes_material(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        auto const t0 = std::chrono::steady_clock::now();
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        std::uint64_t const size = mi.size;
        int const ns = sides(c);
        open_inputs(dir, c);
        std::string why;
        if (!open_dep_file(dir, c, &why) || !open_depth_files(dir, c, &why)) { std::cerr << why << std::endl; return false; }
        if (!sound_inputs(c, policy)) return false;
        g_current = c;
        g_frozen = true;
        ByteSink sink(whole_of(c));
        g_sink = &sink;
        g_inputs.open(c);
        auto const& dtz = g_files.find({ c, 0 })->second.side;
        std::vector<int> has, lacks;
        for (int s = 0; s < ns; ++s) (dtz[std::size_t(s)] ? has : lacks).push_back(s);
        char const* const fault = std::getenv("EGDB_TBVER_FAULT");
        bool const at_capture = std::getenv("EGDB_TBVER_FAULT_CAPTURE") && *std::getenv("EGDB_TBVER_FAULT_CAPTURE") == '1';
        auto const inject = [&](int s, FlatTable& d, std::vector<std::uint8_t>& dep) {
                for (std::uint64_t k = 0; k < size; ++k) {
                        std::uint64_t const i = (std::stoull(fault) + k) % size;
                        Pos p;
                        mi.pos(i, s, p);
                        if (ludi_moves::has_capture(p) != at_capture || (!at_capture && d.at(i) == 0)) continue;
                        if (at_capture) dep[i] = std::uint8_t((dep[i] + 1) % 5); else d.put(i, d.at(i) + 2);
                        std::cerr << "tbver: EGDB_TBVER_FAULT: " << (at_capture ? "the dependency file's outcome" : "the depth") << " of slot " << i << " of side " << s << " changed" << std::endl;
                        return;
                }
        };
        // (1) and (2), a side to move
        Tally files, against_moves;                             // depths: of the .dtz; outcomes: of the .wdlk; skipped: outcomes of the dependency file
        auto const side = [&](int s, bool stored_depths) {
                FlatTable d;
                std::vector<std::uint8_t> w, dep;
                if ((stored_depths && !decode_depths(c, s, d, policy, &why)) || !decode_bytes(probe_table(c, 1, s), size, w, policy, &why) ||
                    !decode_bytes(g_dep_files.at(c).side[std::size_t(s)], size, dep, policy, &why)) { std::cerr << probe_name(c) << ": " << why << std::endl; return false; }
                if (fault && s == has.front()) inject(s, d, dep);
                files = files + reduce_blocks<Tally>(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        Tally t;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                bool const capture = ludi_moves::has_capture(p);
                                std::uint16_t const v = stored_depths && !capture ? from_depth(d.at(i)) : value_from_successors(p);
                                sink.put_slot(s, i, v);
                                Outcome const o = wdl_of(v);
                                if (outcome_of_code(dep[i]) != o && t.skipped++ < 3) std::cerr << "D " << fen_of(p) << " dep " << int(dep[i]) << ' ' << show_value(v) << std::endl;
                                if (!capture && outcome_of_code(w[i]) != o && t.outcomes++ < 3) std::cerr << "W " << fen_of(p) << " ." << file_kind(WDL) << ' ' << int(w[i]) << ' ' << show_value(v) << std::endl;
                                ++t.compared;
                        }
                        return t;
                });
                return true;
        };
        if (!std::ranges::all_of(has, [&](int s) { return side(s, true); }) || !std::ranges::all_of(lacks, [&](int s) { return side(s, false); })) return false;
        // (3)
        for (int const s : has)
                against_moves = against_moves + reduce_blocks<Tally>(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        Tally t;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                if (ludi_moves::has_capture(p)) continue;
                                std::uint16_t const v = sink.at(s, i), sv = value_from_successors(p);
                                if (v != sv && t.depths++ < 3) std::cerr << "S " << fen_of(p) << " ." << file_kind(DEPTH) << ' ' << show_value(v) << " from its moves " << show_value(sv) << std::endl;
                                ++t.compared;
                        }
                        return t;
                });
        g_frozen = false;
        g_sink = nullptr;
        bool const ok = against_moves.depths == 0 && files.outcomes == 0 && files.skipped == 0 && !sink.beyond();
        std::cout << "tbver " << probe_name(c) << ' ' << metric_name() << " (dependency files): " << thousands(files.compared) << " positions; " << thousands(against_moves.compared) << " depths of the ." << file_kind(DEPTH)
                  << " checked against their moves, " << against_moves.depths << " differ; outcomes that differ: " << files.outcomes << " of the ." << file_kind(WDL) << ", " << files.skipped << " of the dependency file; "
                  << duration(seconds_since(t0)) << ", peak RSS " << peak_rss_mb() << " MB" << (ok ? ", ok" : ", DIFFERENCES") << std::endl;
        return ok;
}

// every stored material whose .dtm and .wdl files exist in the store (for queries and whole-store checks)
std::vector<Material> open_store(std::string const& dir, int n)
{
        std::vector<Material> out;
        for (Material const m : stored_materials_up_to(n)) {
                if (!std::filesystem::exists(probe_path(dir, m, DEPTH))) continue;
                mat_index(m);
                mat_index(mirror_of(m));
                std::string why;
                if (!open_depth_files(dir, m, &why)) { std::cerr << why << std::endl; std::exit(1); }
                out.push_back(m);
        }
        return out;
}

// probe <dir> [FEN...]: the value of each position from the probe files, and of each of its moves
bool probe_positions(std::string const& dir, std::vector<std::string> fens)
{
        g_dir = dir;
        if (fens.empty()) fens.push_back(start_fen());
        open_store(dir, 64);
        g_frozen = true;
        for (std::string const& fen : fens) {
                Pos p;
                if (!parse_fen(fen, p)) { std::cerr << "bad FEN " << fen << std::endl; return false; }
                std::cout << fen << '\t' << metric_name() << ' ' << show_value(probe(p)) << "\twdl " << outcome_code(probe_file_wdl(p)) << std::endl;
                for (auto const& mv : ludi_moves::moves(p))
                        std::cout << "  " << fen_of(mv.next) << "\t" << show_value(move_value(p, mv)) << " (for the side to move)" << std::endl;
        }
        return true;
}

// the line of best play from p, whose value is v: the fastest win against the slowest loss, the first of equal moves
std::string best_line(Pos p, std::uint16_t v)
{
        std::string line;
        while (v != 0 && plies(v) > 0) {
                Pos const from = p;
                for (auto const& mv : ludi_moves::moves(p)) {
                        if (move_value(p, mv) != v) continue;
                        line += (line.empty() ? "" : " ") + notation(mv);
                        if (goal_move(p, mv)) return line;
                        p = mv.next;
                        break;
                }
                if (fen_of(p) == fen_of(from)) return line + " ?";      // no move of that value: the store is not sound
                v = probe(p);
        }
        return line;
}

// serve <dir> [white black]: the values of a store on request, a line on stdin each, for the sites and other programs. With
// two numbers of kings it starts with "LONGEST FEN": a position with White to move and the longest win of that endgame, in
// which neither side can capture if there is one. Then "ready", and for each request an answer that ends with "end":
//   geom      "geom W H PARITY", "sq PDN COLUMN RANK" for each square, "lake COLUMN RANK" for each square removed
//   pos FEN   "val V", then "move ALGEBRAIC NUMERIC V FEN" for each move, the best first
//   val FEN   "val V"
//   moves FEN "move ALGEBRAIC NUMERIC FEN" for each move
// V: Wn, Ln (n plies) or D, for the side to move or the one that makes the move; columns and ranks count from 0 at a1
bool serve(std::string const& dir, std::optional<std::pair<int, int>> kings)
{
        g_dir = dir;
        open_store(dir, 64);
        g_current = Material{ -1, -1, -1, -1 };
        g_frozen = true;
        auto const in_store = [](Pos const& p) {                        // or the side to move has nothing left, and has lost
                return (p.m[p.stm] | p.k[p.stm]).empty() || g_files.contains({ canonical(material_of(p)), 0 });
        };
        auto const show = [](std::uint16_t v) { return v == 0 || (LONE_KING_RULE && is_late(plies(v))) ? std::string("D") : (is_win(v) ? "W" : "L") + std::to_string(plies(v)); };
        auto const column = [](int i) { return GEO.pdn_col[std::size_t(i)]; };
        auto const rank = [](int i) { return BOARD_H - 1 - GEO.pdn_row[std::size_t(i)]; };
        auto const algebraic = [&](Move const& mv) {
                auto const name = [&](int sq) {
                        int const i = pdn_number(sq) - 1;
                        return std::string(1, char('a' + column(i))) + std::to_string(rank(i) + 1);
                };
                return name(mv.from) + (mv.captured.empty() ? "-" : "x") + name(mv.to);
        };
        // equal moves in a fixed order, that of the published lines: by the square they leave, then up and right, up and left,
        // down and right, down and left, the nearest square first; captures by the squares they leave and reach
        auto const order = [&](Move const& mv) {
                int const from = pdn_number(mv.from) - 1, to = pdn_number(mv.to) - 1;
                if (!mv.captured.empty()) return std::tuple(from, to, 0);
                int const direction = (rank(to) < rank(from) ? 2 : 0) + (column(to) < column(from) ? 1 : 0);
                return std::tuple(from, direction, std::abs(rank(to) - rank(from)));
        };
        if (kings) {
                Material const asked{ 0, kings->first, 0, kings->second };
                Material const c = canonical(asked);
                int const side = c == asked ? 0 : 1;                    // White as asked is Black as stored, or not
                int longest = 0;
                // the longest, then one without captures, then the first by White's and then Black's squares, the last ones first
                auto const squares = [](Pos const& p) {
                        std::vector<int> v;
                        for (int const s : { 0, 1 }) {
                                auto const first = v.size();
                                for (std::size_t const sq : p.k[s]) v.push_back(int(sq));
                                std::ranges::reverse(v.begin() + std::ptrdiff_t(first), v.end());
                        }
                        return v;
                };
                bool quiet = false;
                Pos best{};
                std::vector<int> best_squares;
                for (auto const& g : loaded_groups_of(c))
                        for (std::uint64_t i = 0; i < g.P; ++i) {
                                Pos const p = g.pos(i, side);
                                std::uint16_t const v = probe(p);
                                if (!is_win(v) || plies(v) < longest || (LONE_KING_RULE && is_late(plies(v)))) continue;
                                bool const q = quiet_for_both(p);
                                if (plies(v) == longest && q < quiet) continue;
                                Pos const asked_for = side == 0 ? p : mirror(p);
                                auto const now = squares(asked_for);
                                if (plies(v) == longest && q == quiet && now >= best_squares) continue;
                                longest = plies(v);
                                quiet = q;
                                best = asked_for;
                                best_squares = now;
                        }
                if (longest > 0) std::cout << "LONGEST " << fen_of(best) << '\n';
        }
        std::cout << "ready" << std::endl;
        for (std::string line; std::getline(std::cin, line);) {
                auto const space = line.find(' ');
                std::string const cmd = line.substr(0, space), arg = space == std::string::npos ? "" : line.substr(space + 1);
                Pos p;
                if (cmd == "geom") {
                        std::cout << "geom " << BOARD_W << ' ' << BOARD_H << ' ' << (dark(BOARD_H - 1, 0) ? 1 : 0) << '\n';
                        for (int i = 0; i < PDN_SIZE; ++i) {
                                bool const there = GEO.dense[std::size_t(i)] >= 0;
                                std::cout << (there ? "sq " + std::to_string(i + 1) : std::string("lake")) << ' ' << column(i) << ' ' << rank(i) << '\n';
                        }
                } else if (cmd != "pos" && cmd != "val" && cmd != "moves") {
                        std::cout << "error unknown command\n";
                } else if (!parse_fen(arg, p)) {
                        std::cout << "error bad FEN\n";
                } else if (cmd != "moves" && !in_store(p)) {
                        std::cout << "error not in database\n";
                } else {
                        if (cmd != "moves") std::cout << "val " << show(probe(p)) << '\n';
                        auto ms = ludi_moves::moves(p);
                        std::ranges::stable_sort(ms, {}, order);
                        if (cmd == "moves")
                                for (auto const& mv : ms) std::cout << "move " << algebraic(mv) << ' ' << notation(mv) << ' ' << fen_of(mv.next) << '\n';
                        if (cmd == "pos") {
                                std::vector<std::pair<int, std::string>> rows;  // a win the sooner the better, a loss the later
                                for (auto const& mv : ms) {
                                        std::uint16_t const v = move_value(p, mv);
                                        rows.emplace_back(v == 0 ? 0 : is_win(v) ? 1'000'000 - plies(v) : plies(v) - 1'000'000,
                                                          "move " + algebraic(mv) + " " + notation(mv) + " " + show(v) + " " + fen_of(mv.next));
                                }
                                std::ranges::stable_sort(rows, std::greater{}, &std::pair<int, std::string>::first);
                                for (auto const& row : rows) std::cout << row.second << '\n';
                        }
                }
                std::cout << "end" << std::endl;
        }
        return true;
}

// longest <dir> n dtm: for each endgame of at most n pieces (White's men and kings, Black's men and kings) the longest
// win with White to move: its plies, the number of positions with it, the first of them and its line of best play
bool print_longest(std::string const& dir, int n)
{
        g_dir = dir;
        std::vector<Material> const store = open_store(dir, n);
        g_current = Material{ -1, -1, -1, -1 };
        g_frozen = true;
        for (Material const c : store)
                for (int s = 0; s < (mirror_of(c) == c ? 1 : 2); ++s) {
                        int longest = -1;
                        std::uint64_t count = 0;
                        Pos first{};
                        for (auto const& g : loaded_groups_of(c))
                                for (std::uint64_t i = 0; i < g.P; ++i) {
                                        Pos const p = g.pos(i, s);
                                        std::uint16_t const v = probe(p);
                                        if (!is_win(v) || plies(v) < longest || (LONE_KING_RULE && is_late(plies(v)))) continue;
                                        if (plies(v) > longest) { longest = plies(v); count = 0; first = p; }
                                        ++count;
                                }
                        Material const m = s == 0 ? c : mirror_of(c);
                        std::cout << m.wm << m.wk << m.bm << m.bk << '\t';
                        if (longest < 0) { std::cout << "no win" << std::endl; continue; }
                        Pos const p = s == 0 ? first : mirror(first);
                        std::cout << longest << '\t' << count << '\t' << fen_of(p) << '\t' << best_line(p, win(longest)) << std::endl;
                }
        return true;
}

// the values of every slot of a finished material from its final files (for the commands dep and stats): the .dtm's
// stored depth indices, decoded straight into a byte per slot (two only beyond a byte), and each capture position (a
// don't-care in the .dtm) the depth of the best of its captures, put in its place, through the other materials' .dtm
// files (decoded in memory, flatten_inputs). val: per side to move (a one-sided material: White to move only); the
// value of a slot: from_depth(val[s].at(i))
template<class ExecutionPolicy>
bool final_values(std::string const& dir, Material c, ExecutionPolicy const& policy, std::array<FlatTable, 2>& val)
{
        if (g_dep) { std::cerr << "from the final files, not with EGDB_DEP=1" << std::endl; return false; }
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        open_inputs(dir, c);
        flatten_inputs(c, policy);
        std::string why;
        if (!open_depth_files(dir, c, &why)) { std::cerr << why << std::endl; return false; }
        for (int s = 0; s < sides(c); ++s) {
                FlatTable& F = val[std::size_t(s)];
                if (!decode_depths(c, s, F, policy, &why)) { std::cerr << probe_name(c) << ": " << why << std::endl; return false; }
                for (bool again = true; again;) {                     // once more in two bytes if a capture position needs them
                        std::atomic<bool> beyond{ false };
                        for_blocks(policy, mi.size, [&](std::uint64_t lo, std::uint64_t hi) {
                                for (std::uint64_t i = lo; i < hi; ++i) {
                                        Pos p;
                                        mi.pos(i, s, p);
                                        if (!ludi_moves::has_capture(p)) continue;
                                        int const d = to_depth(value_from_successors(p));
                                        if (!F.v16.empty()) F.v16[i] = std::uint16_t(d);
                                        else if (d <= 254) F.v8[i] = std::uint8_t(d);
                                        else beyond.store(true, std::memory_order_relaxed);
                                }
                        });
                        again = beyond;
                        if (again) { F.v16.assign(F.v8.begin(), F.v8.end()); F.v8 = {}; }
                }
        }
        return true;
}

template<class ExecutionPolicy>
bool write_dep(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        auto const t0 = std::chrono::steady_clock::now();
        std::array<FlatTable, 2> val;
        if (!final_values(dir, c, policy, val)) return false;
        g_frozen = true;
        auto const depths = [&](int s, std::uint64_t lo, std::span<std::uint16_t> out) { for (std::uint16_t& d : out) d = std::uint16_t(val[std::size_t(s)].at(lo++)); };
        SubTables st;
        write_log_head();
        dep_sub_tables(whole_of(c), depths, policy, st);
        std::uint64_t const bytes = write_files(dir, c, st).bytes[0];
        g_frozen = false;
        std::cout << "dep " << probe_name(c) << ": " << thousands(bytes) << " bytes (." << file_kind(DEPTH) << ' ' << thousands(std::filesystem::file_size(probe_path(dir, c, DEPTH)))
                  << "), " << duration(seconds_since(t0)) << std::endl;
        return true;
}

// reencode <dir> <out> wp bp wm bm: the .dtm and .wdl of a finished material written again from the values its .dtm
// stores (the capture positions are don't-cares in both), into <out>/dtm and <out>/wdl; for tests of the compressor
// (the files must be byte-identical to <dir>'s; EGDB_REPAIR=ref: by the reference compressor)
template<class ExecutionPolicy>
bool reencode(std::string const& dir, std::string const& out_dir, Material c, ExecutionPolicy const& policy)
{
        auto const t0 = std::chrono::steady_clock::now();
        g_dir = dir;
        std::string why;
        open_inputs(dir, c);                                    // a side that the .dtm lacks is found from its moves
        if (!open_depth_files(dir, c, &why)) { std::cerr << why << std::endl; return false; }
        int const ns = sides(c);
        std::array<FlatTable, 2> d;
        for (int s = 0; s < ns; ++s)
                if (!decode_depths(c, s, d[std::size_t(s)], policy, &why)) { std::cerr << probe_name(c) << ": " << why << std::endl; return false; }
        double const t_decode = seconds_since(t0);
        reset_peak_rss();
        auto const tw = std::chrono::steady_clock::now();
        SubTables st;
        write_log_head();
        probe_sub_tables(whole_of(c), [&](int s, std::uint64_t lo, std::span<std::uint16_t> out) { for (std::uint16_t& x : out) x = std::uint16_t(d[std::size_t(s)].at(lo++)); }, policy, st);
        write_files(out_dir, c, st);
        std::cout << "reencode " << probe_name(c) << ": decoded in " << duration(t_decode) << ", written in " << duration(seconds_since(tw)) << " on " << g_threads
                  << " threads" << (g_repair_ref ? " (reference compressor)" : "") << ", peak RSS while writing " << thousands(peak_rss_mb()) << " MB" << std::endl;
        return true;
}

// drop <dir> wp bp wm bm: the .dtm of a finished material without its larger side to move, the other as it is (a copy of
// its sections, nothing is compressed again); a lookup finds the depth of the side dropped from its moves. For when no
// material that leads into it is left to build
bool drop_side(std::string const& dir, Material c)
{
        std::string why;
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        if (!open_depth_files(dir, c, &why)) { std::cerr << why << std::endl; return false; }
        std::string const path = probe_path(dir, c, DEPTH);
        std::uint64_t const before = std::filesystem::file_size(path);
        sl::Package const& K = g_files.find({ c, 0 })->second.K;
        if (std::ranges::any_of(K.dir, [](sl::PackEntry const& e) { return e.side > 1; })) { std::cerr << "drop " << probe_name(c) << ": a material in slices keeps one side already" << std::endl; return false; }
        if (K.dir.size() != 2) { std::cout << "drop " << probe_name(c) << ": one side already" << std::endl; return true; }
        std::array<std::vector<std::uint8_t>, 2> one;
        for (std::size_t i : { 0, 1 }) one[i] = sl::pack_one(K, i);
        std::size_t const keep = one[1].size() < one[0].size();
        seal_probe_file(one[keep], DEPTH);
        write_bytes(path, one[keep]);
        std::cout << "drop " << probe_name(c) << ": " << (K.dir[keep].side ? "Black" : "White") << " to move kept, " << thousands(before) << " -> " << thousands(one[keep].size()) << " bytes" << std::endl;
        return true;
}

// stats <dir> wp bp wm bm: the stats file of a finished material (log/gen/<name>.stats, as the build option stats
// writes it) from its final files, after the fact
template<class ExecutionPolicy>
bool stats_after(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        auto const t0 = std::chrono::steady_clock::now();
        std::array<FlatTable, 2> val;
        if (!final_values(dir, c, policy, val)) return false;
        MatIndex const& mi = mat_index(c);
        write_stats(dir, c, mi, [&](int s, std::uint64_t i, std::span<std::uint16_t> out) {
                for (std::uint16_t& v : out) v = from_depth(val[std::size_t(s)].at(i++));
        }, policy);
        std::cout << "stats " << probe_name(c) << ": " << stats_path(dir, c) << ", " << duration(seconds_since(t0)) << ", peak RSS "
                  << thousands(peak_rss_mb()) << " MB" << std::endl;
        return true;
}
} // namespace

#include "wl.hpp"

int main(int argc, char* argv[])
{
        init_tables();
        init_cc();
        g_granularity = Granularity::material;             // tbgen's default: the whole material class (dtz: by total tempo)
        std::vector<std::string> a(argv + 1, argv + argc);
        // the last argument dtz or dtc: the command is about such a store (build, longest, checkall, cmp86 and plan name the metric themselves)
        if (static constexpr std::array own{ "build", "longest", "checkall", "cmp86", "plan", "configure" };
            a.size() > 1 && (a.back() == "dtz" || a.back() == "dtc") && std::ranges::find(own, a[0]) == own.end()) {
                g_metric = a.back() == "dtz" ? Metric::dtz : Metric::dtc;
                a.pop_back();
        }
        if ((a.size() == 2 || a.size() == 3) && a[0] == "wl") return wl::run(std::stoi(a[1]), a.size() == 3 ? a[2] : "");
#if EGDB_TBVER
        // tbver <dir> wp bp wm bm [seq|par|threads=N]: ver of one material's probe files (Ronald's rtbver; dtm). Built from
        // this source with -DEGDB_TBVER=1, the program offers nothing else
        if (a.size() == 1 && a[0] == "board") {
                std::cout << board_name() << ' ' << base_rules() << " mirror=" << mirror_name() << " men=" << start_men() << " objective=" << objective_name() << std::endl;
                return 0;
        }
        if (a.size() != 5 && a.size() != 6) { std::cerr << "usage: tbver <dir> wp bp wm bm [seq|par|threads=N] [dtz|dtc]" << std::endl; return 2; }
        {
                int const wp = std::stoi(a[1]), bp = std::stoi(a[2]), wm = std::stoi(a[3]), bm = std::stoi(a[4]);
                if (wm < 0 || bm < 0 || wm > wp || bm > bp) { std::cerr << "not a material: wp bp wm bm" << std::endl; return 2; }
                Material const c{ wm, wp - wm, bm, bp - bm };
                g_dep = dep_from_env();
                bool const par = a.size() == 6 && (a[5] == "par" || a[5].starts_with("threads="));
                std::optional<ThreadLimit> limit;
                if (a.size() == 6 && a[5].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[5].substr(8))); limit.emplace(g_threads); }
                bool const ok = g_dep && exits_end_count() ? (par ? tbver_outcomes_material(a[0], c, std::execution::par) : tbver_outcomes_material(a[0], c, std::execution::seq))
                              : g_dep ? (par ? tbver_dep_material(a[0], c, std::execution::par) : tbver_dep_material(a[0], c, std::execution::seq))
                                       : (par ? tbver_material(a[0], c, std::execution::par) : tbver_material(a[0], c, std::execution::seq));
                return ok ? 0 : 1;
        }
#elif EGDB_TBPROBE
        // tbprobe <dir> [FEN...|-]: the value of each position and of each of its moves, from a store's probe files (as
        // tbgen probe). Built from this source with -DEGDB_TBPROBE=1, the program offers nothing else
        if (a.size() == 1 && a[0] == "board") {
                std::cout << board_name() << ' ' << base_rules() << " mirror=" << mirror_name() << " men=" << start_men() << " objective=" << objective_name() << std::endl;
                return 0;
        }
        if (a.empty()) { std::cerr << "usage: tbprobe <dir> [FEN...|-] [dtz|dtc]   (no FEN: the start position; -: the FENs on stdin, one per line)" << std::endl; return 2; }
        {
                std::vector<std::string> fens(a.begin() + 1, a.end());
                if (fens.size() == 1 && fens[0] == "-") {
                        fens.clear();
                        for (std::string line; std::getline(std::cin, line);)
                                if (auto const b = line.find_first_not_of(" \t\r"); b != std::string::npos)
                                        fens.push_back(line.substr(b, line.find_last_not_of(" \t\r") - b + 1));
                        if (fens.empty()) return 0;
                }
                return probe_positions(a[0], fens) ? 0 : 1;
        }
#endif
        auto mat_at = [&](std::size_t i) {                             // wp bp wm bm
                int const wp = std::stoi(a[i]), bp = std::stoi(a[i + 1]), wm = std::stoi(a[i + 2]), bm = std::stoi(a[i + 3]);
                if (wm < 0 || bm < 0 || wm > wp || bm > bp) { std::cerr << "not a material: wp bp wm bm" << std::endl; std::exit(2); }
                return Material{ wm, wp - wm, bm, bp - bm };
        };
        if (a.size() == 1 && a[0] == "board") {                      // the board this binary was built for (its tree's name)
                std::cout << board_name() << ' ' << base_rules() << " mirror=" << mirror_name() << " men=" << start_men() << " objective=" << objective_name() << std::endl;
                return 0;
        }
        if ((a.size() == 2 || a.size() == 3) && a[0] == "bench") {   // what the rules cost per position
                run_bench(std::stoi(a[1]), a.size() == 3 ? std::stoi(a[2]) : 2000, ludi_moves::moves);
                return 0;
        }
        if (a.size() == 3 && a[0] == "check") return check_material(a[1], a[2]);
        if (a.size() == 2 && a[0] == "check") return check_store(a[1]);
        if (a.size() >= 3 && (a[0] == "configure" || a[0] == "plan") && parse_metric(a[2])) {
                g_dep = dep_from_env();
                // the needs are the engine's (bits=, primary=wdl as for build)
                for (std::size_t i = 3; i < a.size(); ++i) {
                        if (parse_granularity(a[i])) {}
                        else if (a[i].starts_with("bits=")) g_eng.bits = std::stoi(a[i].substr(5));
                        else if (a[i] == "primary=wdl") g_eng.bits = 4;
                        else if (a[i] == "primary=depth") {}
                        else { std::cerr << "configure n wdl|dtz|dtc|dtm [material|tempi|configuration] [bits=N] [primary=wdl]" << std::endl; return 2; }
                }
                print_plan(stored_materials_up_to(parse_pieces(a[1])));
                return 0;
        }
        if (a.size() >= 7 && a.size() <= 19 && a[0] == "build" && parse_metric(a[6])) {
                bool par = false;                                       // the execution policy: par or seq
                bool primary_wdl = false, bits_given = false;
                std::optional<ThreadLimit> limit;       // threads=N: at most N threads for par
                for (std::size_t i = 7; i < a.size(); ++i) {
                        if (a[i] == "seq" || a[i] == "par") par = a[i] == "par";
                        else if (a[i].starts_with("bits=")) { g_eng.bits = std::stoi(a[i].substr(5)); bits_given = true; }
                        else if (a[i] == "engine=generic") g_eng.generic = true;
                        else if (a[i] == "primary=wdl" || a[i] == "primary=depth") primary_wdl = a[i] == "primary=wdl";
                        else if (a[i].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[i].substr(8))); limit.emplace(g_threads); par = true; }
                        else if (a[i] == "stats" || a[i] == "nostats") g_write_stats = a[i] == "stats";
                        else if (a[i].starts_with("mem=")) g_mem_mb = std::stoull(a[i].substr(4));
                        else if (a[i].starts_with("slice=")) g_slice = std::max<std::uint64_t>(1, std::stoull(a[i].substr(6)));
                        else if (a[i] == "groups" || a[i] == "array" || a[i] == "bytes") { g_group_files = a[i] == "groups"; g_byte_sink = a[i] != "array"; g_sink_auto = false; }
                        else if (a[i] == "auto") g_sink_auto = true;
                        else if (parse_granularity(a[i])) {}
                        else { std::cerr << "unknown option " << a[i] << std::endl; return 2; }
                }
                g_eng.parity = g_eng.ordered && g_metric == Metric::dtm;
                g_eng.exits_end_count = exits_end_count();
                g_eng.exit_depths = g_eng.ordered && (g_metric == Metric::dtm || (g_metric == Metric::dtc && (g_granularity != Granularity::material || g_slice != 0)));
                // primary=wdl: the depths as a by-product of a 4-bit table (a reduction every other ply is the log)
                if (primary_wdl && !bits_given) g_eng.bits = 4;
                if (!(g_eng.bits == 8 || (g_eng.bits == 4 && !g_eng.exit_depths) || (g_eng.bits == 3 && !g_eng.ordered))) {
                        std::cerr << "bits: 8 for every target; 4 for wdl, dtz and dtc with exits in 1 (dtc: whole-material groups); 3 and 2 for wdl" << std::endl;
                        return 2;
                }
                if (!g_eng.signed_bytes() && rule_plies() != 0) { std::cerr << "build: cursed wins need the engine of signed bytes" << std::endl; return 2; }
                if (par && !limit) g_threads = int(std::thread::hardware_concurrency());
                g_dep = dep_from_env();
                if (only_outcomes()) {
                        g_byte_sink = true;                     // its table is the sink
                        g_sink_auto = g_group_files = g_write_stats = false;    // (no plies to count)
                }
                bool const ok = par ? build_material(a[1], mat_at(2), std::execution::par) : build_material(a[1], mat_at(2), std::execution::seq);
                return ok ? 0 : 1;
        }
        if (a.size() == 4 && a[0] == "longest" && parse_metric(a[3]))
                return print_longest(a[1], parse_pieces(a[2])) ? 0 : 1;
        if ((a.size() == 2 || a.size() == 4) && a[0] == "serve")
                return serve(a[1], a.size() == 4 ? std::optional(std::pair(std::stoi(a[2]), std::stoi(a[3]))) : std::nullopt) ? 0 : 1;
        if (a.size() == 4 && a[0] == "checkall" && parse_metric(a[3]))
                return check_all(a[1], parse_pieces(a[2])) ? 0 : 1;
        if (a.size() == 5 && a[0] == "cmp86" && parse_metric(a[4])) return compare_thompson86(a[1], a[2], parse_pieces(a[3])) ? 0 : 1;
        if ((a.size() == 6 || a.size() == 7) && a[0] == "dep") {    // dep <dir> wp bp wm bm [threads=N]: dep/<name>.dep from the final files
                Material const c = mat_at(2);
                std::optional<ThreadLimit> limit;
                if (a.size() == 7 && a[6].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[6].substr(8))); limit.emplace(g_threads); }
                return write_dep(a[1], c, std::execution::par) ? 0 : 1;
        }
        if ((a.size() == 6 || a.size() == 7) && a[0] == "stats") {   // stats <dir> wp bp wm bm [threads=N]: log/gen/<name>.stats from the final files
                Material const c = mat_at(2);
                std::optional<ThreadLimit> limit;
                if (a.size() == 7 && a[6].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[6].substr(8))); limit.emplace(g_threads); }
                return stats_after(a[1], c, std::execution::par) ? 0 : 1;
        }
        if ((a.size() == 7 || a.size() == 8) && a[0] == "reencode") {        // reencode <dir> <out> wp bp wm bm [threads=N]: a test of the compressor
                Material const c = mat_at(3);
                std::optional<ThreadLimit> limit;
                if (a.size() == 8 && a[7].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[7].substr(8))); limit.emplace(g_threads); }
                else g_threads = int(std::thread::hardware_concurrency());
                return reencode(a[1], a[2], c, std::execution::par) ? 0 : 1;
        }
        if (a.size() == 6 && a[0] == "drop") return drop_side(a[1], mat_at(2)) ? 0 : 1;      // drop <dir> wp bp wm bm
        if (a.size() >= 2 && a[0] == "probe") return probe_positions(a[1], std::vector<std::string>(a.begin() + 2, a.end())) ? 0 : 1;
        std::cerr << "usage: tbgen build <dir> wp bp wm bm dtm|dtc|dtz|wdl|wdlk [seq|par|threads=N] [bits=8|4] [primary=depth|wdl] [auto|groups|bytes|array] [nostats] [material|tempi|configuration] [mem=MB]"
                     " | bench n [samples] | configure n dtm|dtc|dtz [granularity] | check <dir> <name> | checkall <dir> n dtm | longest <dir> n dtm | serve <dir> [white black] | cmp86 <dir> <dir_thompson86> n dtm | probe <dir> [FEN...] | dep <dir> wp bp wm bm [threads=N] | stats <dir> wp bp wm bm [threads=N] | reencode <dir> <out> wp bp wm bm [threads=N]" << std::endl;
        return 2;
}
