#ifndef EGDB_LUDI_MOVES_HPP
#define EGDB_LUDI_MOVES_HPP

// The moves of a position by Ludi-dctl, one stage at a time: captures, promotions, other man moves, king moves. A stage
// can stop at its first move, or tell whether it has one, without a list of its moves. Included after src/egdb_6x6.cpp
// and src/materials_6x6.hpp, whose Pos and Group it takes: the dense squares of a Pos are deposited onto the squares of Ludi-dctl's board, which has the same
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
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ludi_moves {

// The game on the board of board.hpp: the moves depend on nothing else of the variant.
inline constexpr auto V = ludi::dctl::variant{ .rules = GAME.rules, .board = BOARD, .goals = GAME.goals };

using State = ludi::dctl::state<V>;
using Set = State::set_type;
using Captures = ludi::dctl::jumps<V>;
using Promotions = ludi::dctl::promotions<V>;
using ManMoves = ludi::dctl::pawn_moves<V>;
using KingMoves = ludi::dctl::king_moves<V>;
using Predecessors = ludi::dctl::predecessor<V>;

inline constexpr Set SQUARES = ludi::dctl::mask<State::board_type>::squares;
static_assert(SQUARES.size() == std::size_t(N));

// Ludi-dctl keeps a board in the orientation that takes the fewest bits. If that numbers the squares in the order of the
// dense ones, row by row from the top, bit_compress and bit_expand convert a board, a block of 64 dense squares at a time.
// If not (10x12, which it turns by 90 degrees, or 10x10 without j10), a table converts each piece: these databases have few.
using Square = Set::value_type;
inline constexpr auto SQUARE_OF = [] {          // dense square -> Ludi-dctl's
        std::array<Square, std::size_t(N)> a{};
        for (std::size_t sq = 0; sq < a.size(); ++sq) a[sq] = Square(ludi::geom::point{ GEO.col[sq], BOARD_H - 1 - GEO.row[sq] });
        return a;
}();
inline constexpr bool IN_ROW_ORDER = std::ranges::is_sorted(SQUARE_OF);
inline constexpr auto DENSE_OF_SQUARE = [] {    // and back
        std::array<std::uint8_t, State::board_type::embedding.size()> a{};
        for (std::size_t sq = 0; sq < SQUARE_OF.size(); ++sq) a[std::size_t(SQUARE_OF[sq])] = std::uint8_t(sq);
        return a;
}();
static_assert(N <= 256);
inline constexpr auto BLOCK_SQUARES = [] {      // the squares of each block
        std::array<Set, std::size_t(BLOCKS)> a{};
        for (std::size_t sq = 0; sq < SQUARE_OF.size(); ++sq) a[sq / 64] |= SQUARE_OF[sq];
        return a;
}();

[[gnu::always_inline]] inline Set to_set(bitboard const& x)
{
        if constexpr (IN_ROW_ORDER)
                return [&]<std::size_t... B>(std::index_sequence<B...>) {
                        return (bit_expand(std::uint64_t(block_bits(x, int(B))), BLOCK_SQUARES[B]) | ...);
                }(std::make_index_sequence<std::size_t(BLOCKS)>());
        else {
                Set s;
                for (auto const sq : x) s |= SQUARE_OF[std::size_t(sq)];
                return s;
        }
}
[[gnu::always_inline]] inline bitboard to_dense(Set const& x)
{
        if constexpr (IN_ROW_ORDER)
                return [&]<std::size_t... B>(std::index_sequence<B...>) {
                        return (bitboard_of_block(bit_compress<std::uint64_t>(x, BLOCK_SQUARES[B]), int(B)) | ...);
                }(std::make_index_sequence<std::size_t(BLOCKS)>());
        else {
                bitboard b;
                for (auto const sq : x) b.insert(DENSE_OF_SQUARE[std::size_t(sq)]);
                return b;
        }
}

constexpr ludi::dctl::color color_of(int side) { return side == 0 ? ludi::dctl::color::white : ludi::dctl::color::black; }

// The position alone, nothing counted.
[[gnu::always_inline]] inline State to_placement(Pos const& p)
{
        return State(State::position_type(to_set(p.m[1]), to_set(p.m[0]), to_set(p.k[1]), to_set(p.k[0])), color_of(p.stm));
}

[[gnu::always_inline]] inline State to_state(Pos const& p)
{
        return [&]<class S>(S const& s) {
                if constexpr (MAX_STREAK == 0) return s;
                else {
                        auto pushed = s.pushed_king();
                        for (int const side : { 0, 1 })
                                if (int const n = p.streak.moves(side); n != 0) pushed.set(color_of(side), SQUARE_OF[std::size_t(p.streak.king(side))], n);
                        return S(s.position(), s.to_move(), pushed);
                }
        }(to_placement(p));
}

// The move of an action of p, whose state is s, with its successor.
template<class S, class Action>
[[gnu::always_inline]] inline Move to_move(Pos const& p, S const& s, Action const& a)
{
        bitboard const from = to_dense(Set(a.from())), to = to_dense(Set(a.dest()));
        Move mv{ int(from.front()), int(to.front()), {}, p };
        int const us = p.stm, them = 1 - us;
        Pos& q = mv.next;
        if (a.is_with_king()) { q.k[us] -= from; q.k[us] |= to; }        // in this order: a capture may end where it began
        else { q.m[us] -= from; (a.is_promotion() ? q.k[us] : q.m[us]) |= to; }
        if (a.is_jump()) { mv.captured = to_dense(a.captured_pieces()); q.m[them] -= mv.captured; q.k[them] -= mv.captured; }
        q.stm = them;
        if constexpr (MAX_STREAK != 0) {
                S next = s;
                next.make(a);
                auto const& pushed = next.pushed_king();
                for (int const side : { 0, 1 }) q.streak.set(side, DENSE_OF_SQUARE[std::size_t(pushed.square(color_of(side)))], pushed.count(color_of(side)));
        }
        return mv;
}

// Whether f(Move const&) holds for every legal move, up to the first one it fails for.
template<class F>
bool for_each_move(Pos const& p, F&& f)
{
        State const s = to_state(p);
        auto const visit = [&](auto const& a) { return f(to_move(p, s, a)); };
        if (!Captures::empty(s)) return Captures::all_of(s, visit);
        return Promotions::all_of(s, visit) && ManMoves::all_of(s, visit) && KingMoves::all_of(s, visit);
}

inline std::vector<Move> moves(Pos const& p)
{
        std::vector<Move> out;
        for_each_move(p, [&](Move const& mv) { out.push_back(mv); return true; });
        return out;
}

inline bool has_capture(Pos const& p) { return !Captures::empty(to_state(p)); }

// The moves of a position that leave a group, by f(Move const&), and what kinds of moves it has.
struct Kinds {
        bool any;                       // a move at all
        bool in;                        // a move inside the group
};

template<class F>
[[gnu::always_inline]] inline Kinds for_each_exit(Pos const& p, bool men_inside, F&& f)
{
        State const s = to_state(p);
        auto const visit = [&](auto const& a) { f(to_move(p, s, a)); return true; };
        if (!Captures::empty(s)) { static_cast<void>(Captures::all_of(s, visit)); return { true, false }; }        // compulsory, and every one leaves the group
        Kinds k{ false, !KingMoves::empty(s) };
        static_cast<void>(Promotions::all_of(s, [&](auto const& a) { k.any = true; return visit(a); }));
        if (men_inside) k.in = k.in || !ManMoves::empty(s);
        else static_cast<void>(ManMoves::all_of(s, [&](auto const& a) { k.any = true; return visit(a); }));
        k.any = k.any || k.in;
        return k;
}

// The two squares of a quiet action, dense.
template<class Action>
[[gnu::always_inline]] inline bitboard change(Action const& a) { return to_dense(Set(a.from()) | a.dest()); }

// Whether f holds for the index of every successor inside the group, up to the first one it fails for. For a position
// that pass 0 left undecided: it has no capture, for captures are compulsory and leave the group.
template<class F>
[[gnu::always_inline]] inline bool all_successors_inside(Group const& g, Pos const& p, std::uint64_t gp, bool men_inside, F&& f)
{
        State const s = to_state(p);
        int const us = p.stm, them = 1 - us;
        KingMoveIndex const king_index(g, p, gp, us, them);
        // the last digits of the index: the king that moves is counted if there are men too, the other side stays as it was
        [[maybe_unused]] std::uint64_t const S = g.mi->states(), theirs = g.mi->streak_state(p, them);
        auto const after = [&](auto const& a) -> std::uint64_t {
                bitboard const moved = change(a);
                if constexpr (MAX_STREAK == 0) return king_index(moved);
                else {
                        std::uint64_t ours = 0;
                        if (!p.m[us].empty()) {
                                bitboard const now = p.k[us] ^ moved;
                                int const from = int((moved & p.k[us]).front()), to = int((moved & now).front());
                                int const n = p.streak.moves(us);
                                ours = MatIndex::streak_state(now, to, n != 0 && p.streak.king(us) == from ? n + 1 : 1);
                        }
                        return king_index(moved) * S + (us == 0 ? g.mi->digits(g.dual(them), ours, theirs) : g.mi->digits(g.dual(them), theirs, ours));
                }
        };
        return KingMoves::all_of(s, [&](auto const& a) { return f(after(a)); }) &&
               (!men_inside || ManMoves::all_of(s, [&](auto const& a) {
                       Pos q = p;
                       q.m[us] ^= change(a);
                       q.stm = them;
                       q.streak.set(us, 0, 0);
                       return f(g.index(q));
               }));
}

// The moves of a position without a capture that leave the group.
template<class F>
void for_each_quiet_exit(Pos const& p, bool men_inside, F&& f)
{
        State const s = to_state(p);
        auto const visit = [&](auto const& a) { f(to_move(p, s, a)); return true; };
        static_cast<void>(Promotions::all_of(s, visit));
        if (!men_inside) static_cast<void>(ManMoves::all_of(s, visit));
}

// The index of every position from which a king move, or a man move if those stay inside, leads to q at index gq. That
// position may have a capture, and then the move was not legal: the caller knows it as decided. With a limit on the moves in a
// row of one king, a move back has several positions before it. After the n-th move in a row of a king, n > 1, its (n - 1)-th.
// After its first, nothing counted or any other king after any number of moves. After a man move, for which nothing is
// counted, every state. The other side stays as it is.
template<class F>
[[gnu::always_inline]] inline void for_each_predecessor_inside(Group const& g, Pos const& q, std::uint64_t gq, bool men_inside, F&& f)
{
        int const mover = 1 - q.stm;
        KingMoveIndex const king_index(g, q, gq, mover, mover);
        if constexpr (MAX_STREAK == 0)
                static_cast<void>(Predecessors::all_of(to_state(q), [&](auto const& a) {
                        if (a.is_with_king()) f(king_index(change(a)));
                        else if (men_inside) {
                                Pos p = q;
                                p.m[mover] ^= change(a);
                                p.stm = mover;
                                f(g.index(p));
                        }
                        return true;
                }));
        else {
                bool const counted = !q.m[mover].empty(), dual = g.dual(mover);
                int const n = q.streak.moves(mover), last = q.streak.king(mover);
                std::uint64_t const S = g.mi->states(), theirs = g.mi->streak_state(q, 1 - mover), all = g.mi->streaks[std::size_t(mover)];
                auto const visit = [&](std::uint64_t first, std::uint64_t ours) { f(first + (mover == 0 ? g.mi->digits(dual, ours, theirs) : g.mi->digits(dual, theirs, ours))); };
                static_cast<void>(Predecessors::all_of(to_placement(q), [&](auto const& a) {
                        bitboard const moved = change(a);
                        if (a.is_with_king()) {
                                bitboard const before = q.k[mover] ^ moved;
                                if (!counted) { visit(king_index(moved) * S, 0); return true; }
                                if (n == 0 || !moved.contains(std::size_t(last)) || !q.k[mover].contains(std::size_t(last))) return true;
                                std::uint64_t const first = king_index(moved) * S;
                                int const from = int((moved & before).front());
                                if (n > 1) { visit(first, MatIndex::streak_state(before, from, n - 1)); return true; }
                                std::uint64_t const own = MatIndex::streak_state(before, from, 1);
                                for (std::uint64_t x = 0; x < all; ++x) if (x < own || x >= own + std::uint64_t(MAX_STREAK)) visit(first, x);
                        }
                        else if (men_inside && n == 0) {
                                Pos p = q;
                                p.m[mover] ^= moved;
                                p.stm = mover;
                                std::uint64_t const at = g.index(p);
                                for (std::uint64_t x = 0; x < all; ++x) visit(at - at % S, x);
                        }
                        return true;
                }));
        }
}

} // namespace ludi_moves

#endif // EGDB_LUDI_MOVES_HPP
