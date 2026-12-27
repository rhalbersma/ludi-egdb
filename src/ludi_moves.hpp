#ifndef EGDB_LUDI_MOVES_HPP
#define EGDB_LUDI_MOVES_HPP

// The moves of a position by Ludi-dctl, one stage at a time: captures, promotions, other man moves, king moves. A stage
// can stop at its first move, or tell whether it has one, without a list of its moves. Included after src/egdb_6x6.cpp,
// whose Pos it takes: the dense squares of a Pos are deposited onto the squares of Ludi-dctl's board, which has the same
// squares in the same order with ghosts between its rows, and gathered back.
#include <ludi/dctl/board.hpp>
#include <ludi/dctl/rules.hpp>
#include <ludi/dctl/state.hpp>
#include <ludi/dctl/transition.hpp>
#include <ludi/dctl/variant.hpp>
#include <ludi/geom/bit_board.hpp>
#include <ludi/geom/played.hpp>
#include <ludi/geom/point.hpp>
#include <ludi/geom/rect.hpp>
#include <ludi/geom/region.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace ludi_moves {

inline constexpr auto V = [] {
        auto region = ludi::geom::region(ludi::geom::rect(BOARD_W, BOARD_H));
        for (int i = 0; i < PDN_SIZE; ++i)                      // the squares removed
                if (GEO.dense[std::size_t(i)] < 0) {
                        auto const [c, r] = PDN_GRID.coordinates(i);
                        region = region - ludi::geom::rect(ludi::geom::point{ c, BOARD_H - 1 - r }, ludi::geom::vector{ 1, 1 });
                }
        auto const board = ludi::dctl::board{ .region = region, .played = GRID.parity ? ludi::geom::played::even : ludi::geom::played::odd };
        return ludi::dctl::variant{ .rules = CHECKERS ? ludi::dctl::rules::checkers : ludi::dctl::rules::international, .board = board };
}();

using State = ludi::dctl::basic_state<V>;
using Set = State::set_type;
using Captures = ludi::dctl::basic_jumps<V>;
using Promotions = ludi::dctl::basic_promotions<V>;
using ManMoves = ludi::dctl::basic_pawn_moves<V>;
using KingMoves = ludi::dctl::basic_king_moves<V>;

inline constexpr Set SQUARES = ludi::dctl::basic_mask<State::board_type>::squares;
static_assert(SQUARES.size() == std::size_t(N));

// The squares of Ludi-dctl's board that hold each block of 64 dense squares.
inline constexpr auto BLOCK_OF = [] {
        std::array<Set, std::size_t(BLOCKS)> a{};
        int n = 0;
        for (auto const sq : SQUARES) a[std::size_t(n++ / 64)] |= sq;
        return a;
}();

[[gnu::always_inline]] inline Set to_set(bitboard const& x)
{
        return [&]<std::size_t... B>(std::index_sequence<B...>) {
                return (bit_expand(block_bits(x, int(B)), BLOCK_OF[B]) | ...);
        }(std::make_index_sequence<std::size_t(BLOCKS)>());
}
[[gnu::always_inline]] inline bitboard to_dense(Set const& x)
{
        return [&]<std::size_t... B>(std::index_sequence<B...>) {
                return (bitboard_of_block(bit_compress<std::uint64_t>(x, BLOCK_OF[B]), int(B)) | ...);
        }(std::make_index_sequence<std::size_t(BLOCKS)>());
}

[[gnu::always_inline]] inline State to_state(Pos const& p)
{
        return State(State::position_type(to_set(p.m[1]), to_set(p.m[0]), to_set(p.k[1]), to_set(p.k[0])), p.stm == 0 ? ludi::dctl::color::white : ludi::dctl::color::black);
}

// The move of an action, with its successor.
template<class Action>
[[gnu::always_inline]] inline Move to_move(Pos const& p, Action const& a)
{
        bitboard const from = to_dense(Set(a.from())), to = to_dense(Set(a.dest()));
        Move mv{ int(from.front()), int(to.front()), {}, p };
        int const us = p.stm, them = 1 - us;
        Pos& q = mv.next;
        if (a.is_with_king()) { q.k[us] -= from; q.k[us] |= to; }        // in this order: a capture may end where it began
        else { q.m[us] -= from; (a.is_promotion() ? q.k[us] : q.m[us]) |= to; }
        if (a.is_jump()) { mv.captured = to_dense(a.captured_pieces()); q.m[them] -= mv.captured; q.k[them] -= mv.captured; }
        q.stm = them;
        return mv;
}

// The moves of a position that leave a group, by f(Move const&), and what kinds of moves it has.
struct Kinds {
        bool any;                       // a move at all
        bool in;                        // a move inside the group
};

template<class F>
[[gnu::always_inline]] inline Kinds for_each_exit(Pos const& p, bool men_inside, F&& f)
{
        State const s = to_state(p);
        auto const visit = [&](auto const& a) { f(to_move(p, a)); return true; };
        if (!Captures::empty(s)) { Captures::all_of(s, visit); return { true, false }; }        // compulsory, and every one leaves the group
        Kinds k{ false, !KingMoves::empty(s) };
        Promotions::all_of(s, [&](auto const& a) { k.any = true; return visit(a); });
        if (men_inside) k.in = k.in || !ManMoves::empty(s);
        else ManMoves::all_of(s, [&](auto const& a) { k.any = true; return visit(a); });
        k.any = k.any || k.in;
        return k;
}

} // namespace ludi_moves

#endif // EGDB_LUDI_MOVES_HPP
