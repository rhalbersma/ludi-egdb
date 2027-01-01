#pragma once

//          Copyright Rein Halbersma 2010-2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Win, draw or loss: the dtc (solve_group_signed) stripped of its distances. Pass 0 has one loss for its losses in 0 and in 1, and one win
// for its wins in 0 and in 1. Included by tbgen.cpp, whose names it uses.
// (ByteCells has the bytes of the metrics with depths.)
//
// The values are the line of src/value_window.hpp without its depths. In three bits with a sign, for win, draw and loss:
//
//      -4      drawn          certain: every move leaves the table, and the best of them draws
//      -3      loss
//      -2      new_loss       its predecessors do not know yet
//      -1      candidate      may be lost: to be checked in the next pass
//       0      unknown        (fresh memory; a draw at the end)
//      +1      at_least_draw  a move out draws. A move inside may still win it, but it is never lost
//      +2      new_win        its predecessors do not know yet
//      +3      win
//
// In four bits, with cursed wins and blessed losses too, where a loss is minus a win and blessed minus cursed:
//
//      -8      drawn             certain                      0      unknown
//      -7      loss                                          +1      at_least_blessed   until round 2
//      -6      -                                             +2      at_least_draw
//      -5      early_loss        round 2: blessed            +3      at_least_cursed    until round 2
//      -4      late_loss         round 2: new_blessed        +4      late_win           round 2: new_cursed
//      -3      -                                             +5      early_win          round 2: cursed
//      -2      -                                             +6      last_win           of the last pass and late; until round 2
//      -1      candidate                                     +7      win
//
// At least blessed or cursed also stands for certainly so, without a move inside. Only with a capture on the board can such a cell have a
// predecessor by an unmove, so whoever marks it looks for one, as with a slower win of the other metrics.
//
// solve_group_signed does the work, as for the metrics with depths. Where those act on the results of their ply, this acts on the new ones:
//   a new loss    its predecessors that are not won yet become a new win, and it a loss
//   a new win     its predecessors at 0 become candidates, and it a win
//   a candidate   lost if every move inside leads to a win, a new one too: there are no distances to get wrong, and one pass can go
//                 through several plies. Its predecessors are told at once. Else it is unknown again. Under a K-move rule the
//                 plies count, and a win only does once it is no longer new
//
// Five outcomes take two rounds of that. Round 1 is for the wins and the losses, round 2 for the cursed wins and the blessed losses, with
// the wins as wins too. What starts round 2 are the moves out to a blessed loss or a cursed win and, under the K-move rule, what
// round 1 has found beyond 2K plies. For that it knows the plies: ply p acts on the results in p - 1 (early) and in p (late), as the
// dtz does, and a loss is late if one of its moves leads to a late win of the last pass.
//
// Whole cells to a word, so that a cell changes in one atomic step.

namespace wdl {

using Code = values::Code;
using Words = std::vector<std::uint64_t, HugePages<std::uint64_t>>;

struct ThreeOutcomes {
        static constexpr int bits = 3;
        static constexpr bool two_rounds = false;
        enum : Code { drawn = -4, loss, new_loss, candidate, unknown, at_least_draw, new_win, win,
                      late_loss = new_loss, early_loss = new_loss, late_win = new_win, early_win = new_win, last_win = win,
                      at_least_blessed = at_least_draw, at_least_cursed = at_least_draw,                                                            // (there are none)
                      new_blessed = new_loss, blessed = loss, new_cursed = new_win, cursed = win };
        static constexpr Outcome outcome(int c) { return c >= new_win ? outcome::won : c == loss || c == new_loss ? outcome::lost : outcome::drawn; }
};
struct FiveOutcomes {
        static constexpr int bits = 4;
        static constexpr bool two_rounds = true;
        enum : Code { drawn = -8, loss, early_loss = -5, late_loss, candidate = -1, unknown, at_least_blessed, at_least_draw, at_least_cursed,
                      late_win, early_win, last_win, win,
                      new_loss = early_loss, new_win = early_win, new_blessed = late_loss, blessed = early_loss, new_cursed = late_win, cursed = early_win };
        // after round 2
        static constexpr Outcome outcome(int c)
        {
                return c == win ? outcome::won : c == loss ? outcome::lost : c == cursed ? outcome::cursed : c == blessed ? outcome::blessed : outcome::drawn;
        }
};

// To its readers a win is a win in 1 and a loss a loss in 1, or in the first ply beyond the rule: they ask for outcomes
inline std::uint16_t value(Outcome w)
{
        int const n = w == outcome::cursed || w == outcome::blessed ? rule_plies() + 1 : 1;
        return w > 0 ? ::win_value(n) : w < 0 ? ::loss(n) : std::uint16_t(0);
}

// the bits of a cell for this metric and variant, and the bytes of a table
inline int bits() { return five_outcomes() ? FiveOutcomes::bits : ThreeOutcomes::bits; }
constexpr std::uint64_t words_of(std::uint64_t positions, int bits) { return positions / std::uint64_t(64 / bits) + 1; }
inline std::uint64_t bytes_of(std::uint64_t positions) { return words_of(positions, bits()) * sizeof(std::uint64_t); }

// The cells of a table, as solve_group_signed uses them (see ByteCells)
template<class Line>
struct Cells : Line {
        using Code = wdl::Code;
        using Held = Words;
        static constexpr bool outcomes = true;
        static constexpr int bits = Line::bits;
        static constexpr std::uint64_t per_word = 64 / bits, mask = (1u << bits) - 1;
        static constexpr std::uint64_t low_bits = [] { std::uint64_t w = 0; for (std::uint64_t i = 0; i < per_word; ++i) w |= std::uint64_t(1) << (std::uint64_t(bits) * i); return w; }();
        static constexpr std::size_t held_size(std::uint64_t positions) { return words_of(positions, bits); }
        static constexpr Code cell_of(std::uint64_t word, int i) { return Code(std::int64_t(word << (64 - bits - bits * i)) >> (64 - bits)); }
        static constexpr std::uint64_t bits_of(int c, int i) { return (std::uint64_t(c) & mask) << (bits * i); }
        // the cells of a word that hold c, by their lowest bits
        static constexpr std::uint64_t equal(std::uint64_t w, int c)
        {
                std::uint64_t d = w ^ low_bits * (std::uint64_t(c) & mask);
                for (int b = 1; b < bits; b *= 2) d |= d >> std::min(b, bits - b);
                return ~d & low_bits;
        }

        std::uint64_t* cells = nullptr;

        static std::array<Cells, 2> lend(DepthSink<std::uint16_t>& sink, Group const& g, int tables);
        static bool one_table(DepthSink<std::uint16_t> const&) { return true; }

        std::atomic_ref<std::uint64_t> word(std::uint64_t q) const { return std::atomic_ref(cells[q / per_word]); }
        Code get(std::uint64_t q) const { return cell_of(word(q).load(std::memory_order_relaxed), int(q % per_word)); }
        // false: it was no longer `from`, which is now what it was. Another cell of the word may change meanwhile
        bool cas(std::uint64_t q, Code& from, Code to) const
        {
                int const i = int(q % per_word);
                std::uint64_t old = word(q).load(std::memory_order_relaxed);
                for (;;) {
                        if (Code const c = cell_of(old, i); c != from) { from = c; return false; }
                        if (word(q).compare_exchange_weak(old, old ^ bits_of(from ^ to, i), std::memory_order_relaxed)) return true;
                }
        }
        void put(std::uint64_t q, Code to) const { for (Code c = get(q); !cas(q, c, to);) {} }
        std::span<std::byte> bytes(std::uint64_t positions) const { return std::as_writable_bytes(std::span(cells, held_size(positions))); }

        // the first values of a block, in order, over cells that are 0. The next block may have the rest of a word
        class Writer {
                Cells t_;
                std::uint64_t word_ = 0, at_ = 0;
                void flush() { if (word_ != 0) t_.word(at_ * per_word).fetch_or(std::exchange(word_, 0), std::memory_order_relaxed); }

        public:
                explicit Writer(std::uint64_t* cells) { t_.cells = cells; }
                Writer(Writer const&) = delete;
                Writer& operator=(Writer const&) = delete;
                ~Writer() { flush(); }
                void operator()(std::uint64_t q, Code c)
                {
                        if (q / per_word != at_) { flush(); at_ = q / per_word; }
                        word_ |= bits_of(c, int(q % per_word));
                }
        };
        auto writer() const { return Writer(cells); }

        template<std::size_t N, class F>
        void for_each_code(std::uint64_t lo, std::uint64_t hi, std::array<Code, N> const& codes, F const& f) const
        {
                for (std::uint64_t first = lo / per_word * per_word; first < hi; first += per_word) {
                        std::uint64_t const w = word(first).load(std::memory_order_relaxed);
                        std::uint64_t m = 0;
                        for (Code const c : codes) m |= equal(w, c);
                        for (; m != 0; m &= m - 1)
                                if (std::uint64_t const q = first + std::uint64_t(std::countr_zero(m) / bits); q >= lo && q < hi) f(q);
                }
        }
};

template<class Line>
constexpr bool cells_hold = [] {
        using C = Cells<Line>;
        for (int c = Line::drawn; c <= Line::win; ++c)
                for (int i : { 0, 7, int(C::per_word) - 1 })
                        for (int d = Line::drawn; d <= Line::win; ++d) {
                                std::uint64_t const w = C::bits_of(c, i) | C::bits_of(Line::win, 3), at = std::uint64_t(1) << (Line::bits * i);
                                if (C::cell_of(w, i) != c || (C::equal(w, d) & at) != (c == d ? at : 0)) return false;
                        }
        return true;
}();
static_assert(cells_hold<ThreeOutcomes> && cells_hold<FiveOutcomes>);

// The values of a material as a sink that the engine solves in place
class Sink : public DepthSink<std::uint16_t>
{
protected:
        slices::Part part_;
        std::array<Words, 2> words_;
        bool one_;

        std::uint64_t* cells(int side) const { return const_cast<std::uint64_t*>(words_[std::size_t(side)].data()); }

public:
        explicit Sink(slices::Part const& part) : part_(part), one_(part.one) { for (int s = 0; s < part.sides(); ++s) words_[std::size_t(s)].resize(words_of(part.size(), bits())); }
        // its own cells for the engine, if the whole material is one group
        std::array<std::uint64_t*, 2> lend(Group const& g, int tables) const
        {
                if (!g.all || g.P != part_.size() || tables != (one_ ? 1 : 2)) return {};
                return { cells(0), cells(tables - 1) };
        }
        void begin_group(std::size_t, Group const&) override {}
        void end_group() override {}
        void put_block(int side, Group const& g, std::uint64_t lo, std::span<std::uint16_t const> values) override
        {
                if (!(one_ && side == 1 && g.twin < 0)) DepthSink::put_block(side, g, lo, values);      // (else the White-to-move values again, mirrored)
        }
        std::uint16_t read(int side, Pos const& p) const override { return one_ && side == 1 ? at(0, part_.cell(mirror(p))) : at(side, part_.cell(p)); }
        virtual void depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const = 0;
        virtual void held_depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const = 0;   // the same in the order of the cells
        // the values of a solved material, for a checkpoint
        template<class Archive>
        void state(Archive& a) { for (Words& w : words_) if (!w.empty()) a.bulk(std::as_writable_bytes(std::span(w))); }
};

template<class Line>
class SinkOf final : public Sink
{
        Cells<Line> table(int side) const { Cells<Line> t; t.cells = cells(side); return t; }
        static auto code(std::uint16_t v)
        {
                Outcome const w = wdl_of(v);
                return w == outcome::won ? Line::win : w == outcome::lost ? Line::loss : w == outcome::cursed ? Line::cursed : Line::blessed;
        }

public:
        using Sink::Sink;
        // of a group with cells of its own
        void put(int side, std::uint64_t, Pos const& p, std::uint16_t v) override
        {
                if (v != 0) table(one_ ? 0 : side).put(part_.cell(one_ && side == 1 ? mirror(p) : p), code(v));
        }
        void put_block(int side, Group const& g, std::uint64_t lo, std::span<std::uint16_t const> values) override
        {
                if (!part_.slices) return Sink::put_block(side, g, lo, values);
                if (one_ && side == 1 && g.twin < 0) return;
                Cells<Line> const to = table(one_ ? 0 : side);
                part_.for_each_cell(g, side, lo, lo + values.size(), [&](std::uint64_t slot, std::uint64_t q) { if (std::uint16_t const v = values[q - lo]; v != 0) to.put(slot, code(v)); });
        }
        std::uint16_t at(int side, std::uint64_t slot) const override { return value(Line::outcome(table(side).get(slot))); }
        void depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const override
        {
                if (!part_.slices || side == 1) return held_depths(side, lo, out);
                Cells<Line> const t = table(side);
                part_.slices->for_each_held(part_.slice, lo, lo + out.size(), [&](std::uint64_t i, std::uint64_t held) { out[i - lo] = std::uint16_t(to_depth(value(Line::outcome(t.get(held))))); });
        }
        void held_depths(int side, std::uint64_t lo, std::span<std::uint16_t> out) const override
        {
                Cells<Line> const t = table(side);
                for (std::uint16_t& d : out) d = std::uint16_t(to_depth(value(Line::outcome(t.get(lo++)))));
        }
};

template<class Line>
std::array<Cells<Line>, 2> Cells<Line>::lend(DepthSink<std::uint16_t>& sink, Group const& g, int tables)
{
        std::array<Cells, 2> out;
        auto const cells = dynamic_cast<Sink&>(sink).lend(g, tables);
        for (std::size_t k : { 0, 1 }) out[k].cells = cells[k];
        return out;
}

inline std::unique_ptr<Sink> make_sink(slices::Part const& part)
{
        if (five_outcomes()) return std::make_unique<SinkOf<FiveOutcomes>>(part);
        return std::make_unique<SinkOf<ThreeOutcomes>>(part);
}

}       // namespace wdl
