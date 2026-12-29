#pragma once

//          Copyright Rein Halbersma 2010-2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Win, draw or loss without depths, in two bits per position. Included by tbgen.cpp, whose names it uses.
//
//   unknown   every move out of the material, if any, loses; a draw at the end
//   at_least_draw  a move out draws. A move inside may still win it, but it is never lost
//   loss, win certain
//
// The upper bit says that a position is decided, and the lower bit then that it is won, so a position is decided by setting bits:
// a win sets both and a loss the upper one, whatever was there, and what was there tells whether it is news.
//
// Without depths there is no order in which results have to be passed on, so none waits:
//   a loss    every predecessor by a move inside that is not decided has won
//   a win     each of its unknown predecessors is looked at, there and then: lost if every move inside leads to a win
// The losses found go on a stack, a short one, for each is passed on before the next cell of the table. Two passes over the table, after
// pass 0, do it all:
//   pass 1    every loss of pass 0 is passed on, and the wins it gives are only written
//   pass 2    every position still unknown is looked at once, when all those wins are there; the losses found, and what follows from them,
//             as above
// (In one pass a position is looked at again for each win written meanwhile: over ten times as often.)
// Of two threads that decide the last two wins a position waits for, the later one sees both.
//
// The table is all there is: nothing says which results are new.

namespace twobit {

enum Cell : std::uint8_t { unknown = 0, at_least_draw = 1, loss = 2, win = 3 };

inline constexpr std::uint64_t cells_per_word = 32;
inline constexpr std::uint64_t low_bits = 0x5555555555555555;
static_assert(block_size % cells_per_word == 0);               // the blocks of a pass share no word

using Words = std::vector<std::uint64_t, HugePages<std::uint64_t>>;

inline Cell get(std::uint64_t const* words, std::uint64_t q)
{
        std::uint64_t const w = std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(words[q / cells_per_word])).load(std::memory_order_seq_cst);
        return Cell(w >> 2 * (q % cells_per_word) & 3);
}

// decides cell q; what it was
inline Cell decide(std::uint64_t* words, std::uint64_t q, Cell c)
{
        int const at = int(2 * (q % cells_per_word));
        return Cell(std::atomic_ref(words[q / cells_per_word]).fetch_or(std::uint64_t(c) << at, std::memory_order_seq_cst) >> at & 3);
}

// The values of a material, two bits each, as a sink that the engine solves in place. To its readers a win is a win in 1 and a
// loss a loss in 1: they ask for outcomes
class Sink final : public DepthSink<std::uint16_t>
{
        MatIndex const& mi_;
        std::array<Words, 2> words_;

public:
        Sink(Material c, MatIndex const& mi) : mi_(mi) { for (int s = 0; s < sides(c); ++s) words_[std::size_t(s)].resize(mi.size / cells_per_word + 1); }
        std::uint64_t* words(int side) { return words_[std::size_t(side)].data(); }
        static std::uint16_t value(Cell c) { return c == win ? ::win_value(1) : c == loss ? ::loss(1) : std::uint16_t(0); }

        void begin_group(std::size_t, Group const&) override {}
        void end_group() override {}
        void put(int, std::uint64_t, Pos const&, std::uint16_t) override { std::abort(); }      // solved in place
        std::uint16_t at(int side, std::uint64_t slot) const override { return value(get(words_[std::size_t(side)].data(), slot)); }
        std::uint16_t read(int side, Pos const& p) const override { return words_[std::size_t(side)].empty() ? at(0, mi_.index(mirror(p))) : at(side, mi_.index(p)); }
        void depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const
        {
                static std::array<std::uint16_t, 4> const index{ 0, 0, std::uint16_t(to_depth(value(loss))), std::uint16_t(to_depth(value(win))) };
                std::uint64_t const* const words = words_[std::size_t(side)].data();
                for (std::uint16_t& d : out) { d = index[words[lo / cells_per_word] >> 2 * (lo % cells_per_word) & 3]; ++lo; }
        }
};

struct Work {
        std::uint64_t losses = 0, checks = 0, passed_on = 0;    // positions looked at for a loss, and losses passed on
        std::array<std::uint64_t, 3> pass0{};                   // decided there: losses, wins; and draws
        std::vector<std::uint64_t> left;                        // losses handed to the other threads
        friend Work operator+(Work a, Work b)
        {
                a.losses += b.losses;
                a.checks += b.checks;
                a.passed_on += b.passed_on;
                std::ranges::transform(a.pass0, b.pass0, a.pass0.begin(), std::plus<>{});
                if (a.left.size() < b.left.size()) a.left.swap(b.left);
                a.left.append_range(b.left);
                return a;
        }
};

template<class ExecutionPolicy>
void solve(Group const& g, Sink& sink, ExecutionPolicy const& policy)
{
        std::uint64_t const P = g.P;
        bool const one = one_sided(g.mi->c);                    // one table: the positions with White to move, which Black's moves reach as mirror images
        struct Table {
                std::uint64_t* words;
                Group const* g;
                int stm;
                bool both;
                Pos at(std::uint64_t q) const { return g->pos(q, both ? 0 : stm); }
                std::pair<Pos, std::uint64_t> position(std::uint64_t q) const   // whose moves and unmoves cell q takes
                {
                        if (!both) return { g->pos(q, stm), q };
                        Pos const p = mirror(g->pos(q, 0));
                        return { p, g->index(p) };
                }
        };
        std::array const table{ Table{ sink.words(0), &g, 0, one }, Table{ sink.words(one ? 0 : 1), &g, 1, one } };
        int const n_tables = one ? 1 : 2;

        // pass 0: the moves out
        auto const t0 = std::chrono::steady_clock::now();
        Work total;
        for (int k = 0; k < n_tables; ++k)
                total = std::move(total) + reduce_blocks<Work>(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        Work work;
                        std::array<std::uint64_t, block_size / cells_per_word> words{};
                        g.for_each_position(lo, hi, k, [&](std::uint64_t q, Pos const& p) {
                                bool won = false, drawn = false;
                                auto const [any, in] = ludi_moves::for_each_exit(p, men_inside(), [&](Move const& mv) {
                                        if (won) return;
                                        Outcome const next = next_wdl(p, mv);
                                        won = next == outcome::lost;
                                        drawn |= next == outcome::drawn;
                                });
                                Cell const c = !any ? (is_win(no_move_value()) ? win : loss) : won ? win : drawn ? at_least_draw : in ? unknown : loss;
                                words[(q - lo) / cells_per_word] |= std::uint64_t(c) << 2 * ((q - lo) % cells_per_word);
                                if (c != unknown) ++work.pass0[c == loss ? 0 : c == win ? 1 : 2];
                        });
                        std::ranges::copy_n(words.begin(), std::ptrdiff_t((hi - lo + cells_per_word - 1) / cells_per_word), table[std::size_t(k)].words + lo / cells_per_word);
                        return work;
                });
        std::atomic_ref(g_stats.pass0).fetch_add(seconds_since(t0), std::memory_order_relaxed);
        auto const t1 = std::chrono::steady_clock::now();

        // A loss on the stack: its cell, and its table in the lowest bit
        constexpr std::size_t enough = 4096;                    // losses passed on by one thread in a row: the rest it hands over
        auto const lost_if_all_win = [&](std::uint64_t k, std::uint64_t q, std::vector<std::uint64_t>& stack, Work& work) {
                Table const &own = table[k], &other = table[1 - k];
                ++work.checks;
                auto const [p, at] = own.position(q);
                if (ludi_moves::all_successors_inside(g, p, at, men_inside(), [&](std::uint64_t u) { return get(other.words, u) == win; })
                    && decide(own.words, q, loss) == unknown) stack.push_back(q << 1 | k);
        };
        auto const pass_on = [&](std::vector<std::uint64_t>& stack, Work& work) {
                for (std::size_t n = 0; !stack.empty(); ++n) {
                        if (n == enough) { work.left.append_range(stack); stack.clear(); break; }
                        std::uint64_t const k = stack.back() & 1, q = stack.back() >> 1;
                        stack.pop_back();
                        ++work.passed_on;
                        Table const &own = table[k], &other = table[1 - k];
                        auto const [p, at] = own.position(q);
                        ludi_moves::for_each_predecessor_inside(g, p, at, men_inside(), [&](std::uint64_t u) {
                                Cell const c = get(other.words, u);
                                // with a capture the move taken back was not legal: pass 0 has decided it, as a draw if it is one
                                if (c >= loss || (c == at_least_draw && ludi_moves::has_capture(other.at(u))) || decide(other.words, u, win) >= loss) return;
                                auto const [w, w_at] = other.position(u);
                                ludi_moves::for_each_predecessor_inside(g, w, w_at, men_inside(), [&](std::uint64_t v) {
                                        if (get(own.words, v) == unknown) lost_if_all_win(k, v, stack, work);
                                });
                        });
                }
        };
        // pass 1: what the losses of pass 0 win
        for (std::uint64_t k = 0; k < std::uint64_t(n_tables); ++k)
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        Table const &own = table[k], &other = table[1 - k];
                        for (std::uint64_t first = lo; first < hi; first += cells_per_word)
                        for (std::uint64_t w = std::atomic_ref(own.words[first / cells_per_word]).load(), m = w >> 1 & ~w & low_bits; m != 0; m &= m - 1) {
                                std::uint64_t const q = first + std::uint64_t(std::countr_zero(m)) / 2;
                                auto const [p, at] = own.position(q);
                                ludi_moves::for_each_predecessor_inside(g, p, at, men_inside(), [&](std::uint64_t u) {
                                        Cell const c = get(other.words, u);
                                        if (c >= loss || (c == at_least_draw && ludi_moves::has_capture(other.at(u)))) return;
                                        decide(other.words, u, win);
                                });
                        }
                });
        // pass 2: the unknown positions
        for (std::uint64_t k = 0; k < std::uint64_t(n_tables); ++k)
                total = std::move(total) + reduce_blocks<Work>(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        Work work;
                        std::vector<std::uint64_t> stack;
                        for (std::uint64_t first = lo; first < hi; first += cells_per_word) {
                                std::uint64_t const w = std::atomic_ref(table[k].words[first / cells_per_word]).load();
                                std::uint64_t const n = std::min(cells_per_word, hi - first);
                                for (std::uint64_t m = ~(w | w >> 1) & low_bits & (n == cells_per_word ? ~std::uint64_t(0) : (std::uint64_t(1) << 2 * n) - 1); m != 0; m &= m - 1) {
                                        std::uint64_t const q = first + std::uint64_t(std::countr_zero(m)) / 2;
                                        if (get(table[k].words, q) == unknown) lost_if_all_win(k, q, stack, work);
                                        pass_on(stack, work);
                                }
                        }
                        return work;
                });
        // the long chains, in rounds
        int rounds = 0;
        while (!total.left.empty()) {
                ++rounds;
                std::vector<std::uint64_t> const todo = std::exchange(total.left, {});
                total = std::move(total) + std::transform_reduce(policy, todo.begin(), todo.end(), Work{}, std::plus<>{}, [&](std::uint64_t x) {
                        Work work;
                        std::vector<std::uint64_t> stack{ x };
                        pass_on(stack, work);
                        return work;
                });
        }
        std::atomic_ref(g_stats.rounds).fetch_add(seconds_since(t1), std::memory_order_relaxed);
        std::cout << "engine (2 bits, " << (one ? "one table" : "two tables") << "): pass 0 " << duration(g_stats.pass0) << ", " << thousands(total.pass0[0]) << " losses, "
                  << thousands(total.pass0[1]) << " wins, " << thousands(total.pass0[2]) << " draws or better; passes 1 and 2 " << duration(seconds_since(t1)) << ", " << thousands(total.passed_on)
                  << " losses passed on, " << thousands(total.checks) << " positions checked, " << rounds << " rounds more" << std::endl;
}

}       // namespace twobit
