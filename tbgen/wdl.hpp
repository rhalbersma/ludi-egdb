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
// solve_group_signed does the work, as for the metrics with depths. Where those act on the results of their ply, this acts on the new ones:
//   a new loss    its predecessors at -1, 0 or +1 become a new win, and it a loss
//   a new win     its predecessors at 0 become candidates, and it a win
//   a candidate   lost if every move inside leads to a win, and a win that is no longer new: so what a pass finds does not depend on
//                 the order of the cells or the threads. Its predecessors are told at once. Else it is unknown again
//
// 21 cells to a word, so that a cell changes in one atomic step.

namespace wdl {

enum Cell : std::int8_t { drawn = -4, loss, new_loss, candidate, unknown, at_least_draw, new_win, win };

inline constexpr std::uint64_t cells_per_word = 21;
inline constexpr std::uint64_t low_bits = 0x1249249249249249;                   // the lowest of the three of every cell

using Words = std::vector<std::uint64_t, HugePages<std::uint64_t>>;

constexpr Cell cell_of(std::uint64_t word, int i) { return Cell(std::int64_t(word << (61 - 3 * i)) >> 61); }
constexpr std::uint64_t bits_of(int c, int i) { return std::uint64_t(c & 7) << 3 * i; }

// the cells of a word that hold c, by their lowest bits
constexpr std::uint64_t equal(std::uint64_t w, int c) { std::uint64_t const d = w ^ low_bits * std::uint64_t(c & 7); return ~(d | d >> 1 | d >> 2) & low_bits; }
static_assert([] {
        for (int c = drawn; c <= win; ++c)
                for (int i : { 0, 7, 20 })
                        for (int d = drawn; d <= win; ++d) {
                                std::uint64_t const w = bits_of(c, i) | bits_of(win, 3), at = std::uint64_t(1) << 3 * i;
                                if (cell_of(w, i) != c || (equal(w, d) & at) != (c == d ? at : 0)) return false;
                        }
        return true;
}());

inline Cell get(std::uint64_t const* words, std::uint64_t q)
{
        return cell_of(std::atomic_ref(const_cast<std::uint64_t&>(words[q / cells_per_word])).load(std::memory_order_relaxed), int(q % cells_per_word));
}

inline std::uint16_t value(int c) { return c >= new_win ? ::win_value(1) : c == loss || c == new_loss ? ::loss(1) : std::uint16_t(0); }

// The cells of a table, as solve_group_signed uses them (see ByteCells)
class Sink;
struct Cells {
        using Code = values::Code;
        using Held = Words;
        static constexpr bool outcomes = true;
        static constexpr Code drawn = wdl::drawn;
        static constexpr std::size_t held_size(std::uint64_t positions) { return positions / cells_per_word + 1; }
        std::uint64_t* cells = nullptr;

        static std::array<Cells, 2> lend(DepthSink<std::uint16_t>& sink, Group const& g, int tables);
        static bool one_table(DepthSink<std::uint16_t> const&) { return true; }

        std::atomic_ref<std::uint64_t> word(std::uint64_t q) const { return std::atomic_ref(cells[q / cells_per_word]); }
        Code get(std::uint64_t q) const { return wdl::get(cells, q); }
        // false: it was no longer `from`, which is now what it was. Another cell of the word may change meanwhile
        bool cas(std::uint64_t q, Code& from, Code to) const
        {
                int const i = int(q % cells_per_word);
                std::uint64_t old = word(q).load(std::memory_order_relaxed);
                for (;;) {
                        if (Code const c = cell_of(old, i); c != from) { from = c; return false; }
                        if (word(q).compare_exchange_weak(old, old ^ bits_of(from ^ to, i), std::memory_order_relaxed)) return true;
                }
        }
        void put(std::uint64_t q, Code to) const { for (Code c = get(q); !cas(q, c, to);) {} }
        std::span<std::byte> bytes(std::uint64_t positions) const { return std::as_writable_bytes(std::span(cells, held_size(positions))); }

        class Writer;
        inline Writer writer() const;

        template<std::size_t N, class F>
        void for_each_code(std::uint64_t lo, std::uint64_t hi, std::array<Code, N> const& codes, F const& f) const
        {
                for (std::uint64_t first = lo / cells_per_word * cells_per_word; first < hi; first += cells_per_word) {
                        std::uint64_t const w = word(first).load(std::memory_order_relaxed);
                        std::uint64_t m = 0;
                        for (Code const c : codes) m |= equal(w, c);
                        for (; m != 0; m &= m - 1)
                                if (std::uint64_t const q = first + std::uint64_t(std::countr_zero(m) / 3); q >= lo && q < hi) f(q);
                }
        }
};

// the first values of a block, in order, over cells that are 0. The next block may have the rest of a word
class Cells::Writer {
        Cells t_;
        std::uint64_t word_ = 0, at_ = 0;
        void flush() { if (word_ != 0) t_.word(at_ * cells_per_word).fetch_or(std::exchange(word_, 0), std::memory_order_relaxed); }

public:
        explicit Writer(Cells t) : t_(t) {}
        Writer(Writer const&) = delete;
        Writer& operator=(Writer const&) = delete;
        ~Writer() { flush(); }
        void operator()(std::uint64_t q, Code c)
        {
                if (q / cells_per_word != at_) { flush(); at_ = q / cells_per_word; }
                word_ |= bits_of(c, int(q % cells_per_word));
        }
};
Cells::Writer Cells::writer() const { return Writer(*this); }

// The values of a material as a sink that the engine solves in place. To its readers a win is a win in 1 and a loss a loss in 1:
// they ask for outcomes
class Sink final : public DepthSink<std::uint16_t>
{
        MatIndex const& mi_;
        std::array<Words, 2> words_;
        bool one_;

        Cells cells(int side) const { return { const_cast<std::uint64_t*>(words_[std::size_t(side)].data()) }; }

public:
        static std::uint64_t bytes(std::uint64_t cells) { return Cells::held_size(cells) * sizeof(std::uint64_t); }
        Sink(Material c, MatIndex const& mi) : mi_(mi), one_(one_sided(c)) { for (int s = 0; s < sides(c); ++s) words_[std::size_t(s)].resize(bytes(mi.size) / sizeof(std::uint64_t)); }
        // its own cells for the engine, if the whole material is one group
        std::array<Cells, 2> lend(Group const& g, int tables) const
        {
                if (!g.all || g.P != mi_.size || tables != (one_ ? 1 : 2)) return {};
                return { cells(0), cells(tables - 1) };
        }
        void begin_group(std::size_t, Group const&) override {}
        void end_group() override {}
        // of a group with cells of its own
        void put(int side, std::uint64_t, Pos const& p, std::uint16_t v) override
        {
                if (v == 0) return;
                cells(one_ ? 0 : side).put(mi_.index(one_ && side == 1 ? mirror(p) : p), is_win(v) ? win : loss);
        }
        void put_block(int side, Group const& g, std::uint64_t lo, std::span<std::uint16_t const> values) override
        {
                if (!(one_ && side == 1 && g.twin < 0)) DepthSink::put_block(side, g, lo, values);      // (else the White-to-move values again, mirrored)
        }
        std::uint16_t at(int side, std::uint64_t slot) const override { return wdl::value(cells(side).get(slot)); }
        std::uint16_t read(int side, Pos const& p) const override { return one_ && side == 1 ? at(0, mi_.index(mirror(p))) : at(side, mi_.index(p)); }
        void depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const
        {
                std::uint64_t const* const words = words_[std::size_t(side)].data();
                for (std::uint16_t& d : out) d = std::uint16_t(to_depth(wdl::value(wdl::get(words, lo++))));
        }
        // the values of a solved material, for a checkpoint
        template<class Archive>
        void state(Archive& a) { for (Words& w : words_) if (!w.empty()) a.bulk(std::as_writable_bytes(std::span(w))); }
};

inline std::array<Cells, 2> Cells::lend(DepthSink<std::uint16_t>& sink, Group const& g, int tables) { return dynamic_cast<Sink&>(sink).lend(g, tables); }

}       // namespace wdl
