#pragma once

//          Copyright Rein Halbersma 2010-2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Win, draw or loss: the dtc (solve_group_signed) stripped of its distances. Pass 0 has one loss for its losses in 0 and in 1, and one win
// for its wins in 0 and in 1. Included by tbgen.cpp, whose names it uses.
//
// The values are the line of src/value_window.hpp without its depths, in three bits with a sign:
//
//      -4      drawn          certain: every move leaves the material, and the best of them draws
//      -3      loss
//      -2      new_loss       its predecessors do not know yet
//      -1      candidate      may be lost: to be checked in the next pass
//       0      unknown        (fresh memory; a draw at the end)
//      +1      at_least_draw  a move out draws. A move inside may still win it, but it is never lost
//      +2      new_win        its predecessors do not know yet
//      +3      win
//
// Where the dtc acts on the results of its ply, this acts on the new ones. A pass of one side takes its cells once each:
//   a new loss    its predecessors at -1, 0 or +1 become a new win, and it a loss
//   a new win     its predecessors at 0 become candidates, and it a win
//   a candidate   lost if every move inside leads to a win, and a win that is no longer new: so what a pass finds does not depend on
//                 the order of the cells or the threads. Its predecessors are told at once. Else it is unknown again
// The counts of the new wins and of the positions still open choose between marking the predecessors of the wins (R) and
// looking at every unknown position of the other side in its next pass (F).
//
// 21 cells to a word, so that a cell changes in one atomic step.

namespace wdl {

enum Cell : int { drawn = -4, loss, new_loss, candidate, unknown, at_least_draw, new_win, win };

inline constexpr std::uint64_t cells_per_word = 21;
inline constexpr std::uint64_t low_bits = 0x1249249249249249;                   // the lowest of the three of every cell

using Words = std::vector<std::uint64_t, HugePages<std::uint64_t>>;

constexpr Cell cell_of(std::uint64_t word, int i) { return Cell(std::int64_t(word << (61 - 3 * i)) >> 61); }
constexpr std::uint64_t bits_of(int c, int i) { return std::uint64_t(c & 7) << 3 * i; }

// the cells of a word that hold a new loss, a candidate or a new win (110, 111, 010), and those that hold 0, by their lowest bits
constexpr std::uint64_t with_work(std::uint64_t w) { return w >> 1 & (w >> 2 | ~w) & low_bits; }
constexpr std::uint64_t unknowns(std::uint64_t w) { return ~(w | w >> 1 | w >> 2) & low_bits; }
static_assert([] {
        for (int c = drawn; c <= win; ++c)
                for (int i : { 0, 7, 20 }) {
                        std::uint64_t const w = bits_of(c, i) | bits_of(win, 3), at = std::uint64_t(1) << 3 * i;
                        if (cell_of(w, i) != c || with_work(w) != (c == new_loss || c == candidate || c == new_win ? at : 0) || (unknowns(w) & at) != (c == unknown ? at : 0)) return false;
                }
        return true;
}());

inline Cell get(std::uint64_t const* words, std::uint64_t q)
{
        return cell_of(std::atomic_ref(const_cast<std::uint64_t&>(words[q / cells_per_word])).load(std::memory_order_relaxed), int(q % cells_per_word));
}

// cell q becomes `to` if it is from..upto; what it was
inline Cell change(std::uint64_t* words, std::uint64_t q, Cell from, Cell upto, Cell to)
{
        std::atomic_ref const word(words[q / cells_per_word]);
        int const i = int(q % cells_per_word);
        std::uint64_t old = word.load(std::memory_order_relaxed);
        for (;;) {
                Cell const c = cell_of(old, i);
                if (c < from || c > upto || word.compare_exchange_weak(old, old ^ bits_of(c ^ to, i), std::memory_order_relaxed)) return c;
        }
}

// The values of a material as a sink that the engine solves in place. To its readers a win is a win in 1 and a loss a loss in 1:
// they ask for outcomes
class Sink final : public DepthSink<std::uint16_t>
{
        MatIndex const& mi_;
        std::array<Words, 2> words_;

public:
        static std::uint64_t bytes(std::uint64_t cells) { return (cells / cells_per_word + 1) * sizeof(std::uint64_t); }
        Sink(Material c, MatIndex const& mi) : mi_(mi) { for (int s = 0; s < sides(c); ++s) words_[std::size_t(s)].resize(bytes(mi.size) / sizeof(std::uint64_t)); }
        std::uint64_t* words(int side) { return words_[std::size_t(side)].data(); }
        static std::uint16_t value(Cell c) { return c >= new_win ? ::win_value(1) : c == loss || c == new_loss ? ::loss(1) : std::uint16_t(0); }

        void begin_group(std::size_t, Group const&) override {}
        void end_group() override {}
        void put(int, std::uint64_t, Pos const&, std::uint16_t) override { std::abort(); }      // solved in place
        std::uint16_t at(int side, std::uint64_t slot) const override { return value(get(words_[std::size_t(side)].data(), slot)); }
        std::uint16_t read(int side, Pos const& p) const override { return words_[std::size_t(side)].empty() ? at(0, mi_.index(mirror(p))) : at(side, mi_.index(p)); }
        void depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const
        {
                std::uint64_t const* const words = words_[std::size_t(side)].data();
                for (std::uint16_t& d : out) d = std::uint16_t(to_depth(value(get(words, lo++))));
        }
};

// What a block of a pass has done; those of a pass add up, in any order
struct Found {
        std::uint64_t scanned = 0, losses = 0, wins = 0, draws = 0, open = 0;           // open: of the wins, those over -1 and 0
        bool candidates = false;
        friend Found operator+(Found a, Found const& b)
        {
                a.scanned += b.scanned;
                a.losses += b.losses;
                a.wins += b.wins;
                a.draws += b.draws;
                a.open += b.open;
                a.candidates |= b.candidates;
                return a;
        }
};

template<class ExecutionPolicy>
void solve(Group const& g, Sink& sink, ExecutionPolicy const& policy)
{
        std::uint64_t const P = g.P;
        // A one-sided material has one table, the positions with White to move. A cell's moves and unmoves are then those of the mirror image,
        // with Black to move, for they lead to cells of the same table. White's passes take the candidates and the losses, and Black's the wins
        bool const one = one_sided(g.mi->c);
        struct Table {
                std::uint64_t* words;
                Group const* g;
                int stm;
                bool both;
                std::pair<Pos, std::uint64_t> position(std::uint64_t q) const           // whose moves and unmoves cell q takes
                {
                        if (!both) return { g->pos(q, stm), q };
                        Pos const p = mirror(g->pos(q, 0));
                        return { p, g->index(p) };
                }
        };
        std::array const table{ Table{ sink.words(0), &g, 0, one }, Table{ sink.words(one ? 0 : 1), &g, 1, one } };

        // what is known of a table besides its cells
        struct Known {
                std::uint64_t new_losses = 0, new_wins = 0, open = 0;           // open: at 0 or -1
                bool candidates = false, forward = false;                       // for its next pass: there may be some; look at every unknown cell
        };
        std::array<Known, 2> known;
        rtb::PassLog plog(one ? 1 : 2, P >= std::uint64_t(1) << 16);
        auto const t0 = std::chrono::steady_clock::now();

        // pass 0: the moves out
        for (int k = 0; k < (one ? 1 : 2); ++k) {
                auto const tp = std::chrono::steady_clock::now();
                Found const f = reduce_blocks<Found>(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        Found t;
                        std::uint64_t word = 0;
                        auto const write = [&](std::uint64_t at) { if (word != 0) std::atomic_ref(table[std::size_t(k)].words[at]).fetch_or(std::exchange(word, 0), std::memory_order_relaxed); };      // (its neighbour may have a part of the word)
                        g.for_each_position(lo, hi, k, [&](std::uint64_t q, Pos const& p) {
                                bool won = false, draws = false;
                                auto const [any, in] = ludi_moves::for_each_exit(p, men_inside(), [&](Move const& mv) {
                                        if (won) return;
                                        Outcome const next = next_wdl(p, mv);
                                        won = next == outcome::lost;
                                        draws |= next == outcome::drawn;
                                });
                                Cell const c = !any ? (is_win(no_move_value()) ? new_win : new_loss) : won ? new_win : draws ? (in ? at_least_draw : drawn) : in ? unknown : new_loss;
                                t.losses += c == new_loss;
                                t.wins += c == new_win;
                                t.draws += c == drawn;
                                t.open += c == unknown;
                                word |= bits_of(c, int(q % cells_per_word));
                                if (q % cells_per_word == cells_per_word - 1 || q + 1 == hi) write(q / cells_per_word);
                        });
                        return t;
                });
                known[std::size_t(k)] = { .new_losses = f.losses, .new_wins = f.wins, .open = f.open };
                plog.pass0(k, P, f.losses, f.wins, f.draws, seconds_since(tp));
        }
        std::atomic_ref(g_stats.pass0).fetch_add(seconds_since(t0), std::memory_order_relaxed);
        auto const t1 = std::chrono::steady_clock::now();

        int passes = 0;
        auto const pass = [&](Table const& own, Table const& other, Known& mine, Known& theirs) {
                bool const loss_phase = !one || own.stm == 0, win_phase = !one || own.stm == 1;
                bool const every = loss_phase && mine.forward, mark = win_phase && theirs.open >= 2 * mine.new_wins;
                auto const ts = std::chrono::steady_clock::now();
                Found const f = reduce_blocks<Found>(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        Found t;
                        auto const tell_of_loss = [&](Pos const& p, std::uint64_t at) {
                                ludi_moves::for_each_predecessor_inside(g, p, at, men_inside(), [&](std::uint64_t u) {
                                        Cell const c = change(other.words, u, candidate, at_least_draw, new_win);
                                        t.wins += c >= candidate && c <= at_least_draw;
                                        t.open += c == candidate || c == unknown;
                                });
                        };
                        for (std::uint64_t n = lo / cells_per_word; n * cells_per_word < hi; ++n) {
                                std::uint64_t const w = std::atomic_ref(own.words[n]).load(std::memory_order_relaxed), first = n * cells_per_word;
                                for (std::uint64_t m = with_work(w) | (every ? unknowns(w) : 0); m != 0; m &= m - 1) {
                                        int const i = std::countr_zero(m) / 3;
                                        std::uint64_t const q = first + std::uint64_t(i);
                                        if (q < lo || q >= hi) continue;
                                        Cell const c = cell_of(w, i);
                                        if (!(c == new_win ? win_phase : loss_phase)) continue;
                                        ++t.scanned;
                                        if (c == new_win) {
                                                change(own.words, q, new_win, new_win, win);
                                                if (!mark) continue;
                                                auto const [p, at] = own.position(q);
                                                ludi_moves::for_each_predecessor_inside(g, p, at, men_inside(), [&](std::uint64_t u) {
                                                        t.candidates |= change(other.words, u, unknown, unknown, candidate) == unknown;
                                                });
                                                continue;
                                        }
                                        auto const [p, at] = own.position(q);
                                        if (c != new_loss && !ludi_moves::all_successors_inside(g, p, at, men_inside(), [&](std::uint64_t u) { return get(other.words, u) == win; })) {
                                                if (c == candidate) change(own.words, q, candidate, candidate, unknown);        // (one table: it may be won by now)
                                                continue;
                                        }
                                        change(own.words, q, c, c, loss);
                                        t.losses += c != new_loss;
                                        tell_of_loss(p, at);
                                }
                        }
                        return t;
                });
                if (loss_phase) { mine.new_losses = 0; mine.candidates = mine.forward = false; mine.open -= f.losses; }
                if (win_phase) { theirs.forward = !mark && mine.new_wins != 0; mine.new_wins = 0; theirs.candidates |= f.candidates; }
                theirs.new_wins += f.wins;
                theirs.open -= f.open;
                plog.sweep(++passes, own.stm, every, "-", f.scanned, f.losses, f.wins, seconds_since(ts));
        };
        for (int stm = 0, idle = 0; idle < 2; stm = 1 - stm) {
                Known &mine = known[std::size_t(one ? 0 : stm)], &theirs = known[std::size_t(one ? 0 : 1 - stm)];
                bool const work = ((!one || stm == 0) && (mine.new_losses != 0 || mine.candidates || mine.forward)) || ((!one || stm == 1) && mine.new_wins != 0);
                if (work) pass(table[std::size_t(stm)], table[std::size_t(1 - stm)], mine, theirs);
                idle = work ? 0 : idle + 1;
        }
        std::atomic_ref(g_stats.rounds).fetch_add(seconds_since(t1), std::memory_order_relaxed);
        plog.done(passes + 1, 0, -1, P * (one ? 1 : 2), seconds_since(t0));
        std::cout << "engine (three bits, " << (one ? "one table" : "two tables") << "): " << passes << " passes " << duration(seconds_since(t1)) << std::endl;
}

}       // namespace wdl
