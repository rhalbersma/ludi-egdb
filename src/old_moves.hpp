//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#ifndef EGDB_OLD_MOVES_HPP
#define EGDB_OLD_MOVES_HPP

// The move generator of the earlier programs (egdb_6x6, thompson86), which go once their results are reproduced: the
// builder's moves are Ludi-dctl's (ludi_moves.hpp).

#include "board.hpp"

namespace {

// the rules (see the top of the file)
#ifndef EGDB_6X6_CHECKERS
#define EGDB_6X6_CHECKERS 0
#endif
constexpr bool CHECKERS = EGDB_6X6_CHECKERS != 0;
constexpr bool LONG_KINGS = !CHECKERS;            // kings move and capture over any distance
constexpr bool MEN_CAPTURE_BACK = !CHECKERS;      // men capture backwards too
constexpr bool MAJORITY = !CHECKERS;              // the capture of the most pieces is compulsory
bool keep_duplicates = false;                     // perft only: keep moves that give the same position

std::array<std::array<std::vector<int>, 4>, N> rays;

// the moves of a position, without heap allocation (at most 12 pieces on 18 squares: far fewer than 128 moves; a king
// on a larger board has fewer than W + H moves, so 12 pieces fewer than 12 (W + H))
struct MoveList {
        static constexpr std::size_t CAP = std::max<std::size_t>(128, 12 * std::size_t(BOARD_W + BOARD_H) + 16);
        alignas(Move) unsigned char buf[CAP * sizeof(Move)];   // uninitialised: no zeroing of 128 moves per call
        std::size_t n = 0;
        Move* data() { return std::launder(reinterpret_cast<Move*>(buf)); }
        Move const* data() const { return std::launder(reinterpret_cast<Move const*>(buf)); }
        Move* begin() { return data(); }
        Move* end() { return data() + n; }
        Move const* begin() const { return data(); }
        Move const* end() const { return data() + n; }
        std::size_t size() const { return n; }
        bool empty() const { return n == 0; }
        Move& operator[](std::size_t i) { return data()[i]; }
        Move const& operator[](std::size_t i) const { return data()[i]; }
        void clear() { n = 0; }
        void push_back(Move const& m)
        {
                if (n == CAP) { std::cerr << "too many moves" << std::endl; std::abort(); }
                ::new (static_cast<void*>(data() + n)) Move(m);
                ++n;
        }
};

// ---------------------------------------------------------------- the move generator: padded bitboards (after dctl)
//
// Moves are generated on padded bitboards: the board flipped (row 0 at the top, as the PDN numbering) and padded with
// ghost squares on the right (tabula: pad_right(1); the padded width PW is odd), numbered row by row from the top left.
// Every diagonal step is then one fixed stride (up-left -SR, up-right -SL, down-left +SL, down-right +SR, with
// SL = (PW - 1) / 2 and SR = (PW + 1) / 2), so a step of a whole set of pieces is one shift; a step off the board lands
// on a ghost square or off the bitboard, never on a playable square. The padded numbering keeps the PDN order of the
// playable squares, so a dense bitboard (the squares 0..N-1 of positions, indices and files) converts to the padded one
// by one PDEP onto the playable squares, and back by one PEXT.
//   captures first: per direction, the men that can capture are men & shift(targets, -d) & shift(empty, -2 d) (dctl's
//   jump_from), the kings' by the classical ray attack (a table of the squares along each ray, the first piece on it
//   by a bit scan); from each, a depth-first search of the continuations (Turkish strike: captured pieces stay on the
//   board until the capture is complete and cannot be jumped twice), keeping the longest where the majority rule holds;
//   moves without capture only when there is no capture: men by one shift per forward direction, kings by the ray attack.
constexpr tabula::chequer PAD_GRID = PDN_GRID.pad(tabula::pad_right(1));
constexpr int PW = PAD_GRID.width;
static_assert(PW % 2 == 1, "an odd padded width: every diagonal a constant stride");
constexpr int SL = (PW - 1) / 2, SR = (PW + 1) / 2;
constexpr int STEP[4] = { -SR, -SL, SL, SR };          // the directions of DR / DC: up-left, up-right, down-left, down-right
constexpr std::array<int, std::size_t(N)> PAD_OF = [] {       // dense square -> padded square
        std::array<int, std::size_t(N)> a{};
        for (int s = 0; s < N; ++s) a[std::size_t(s)] = PAD_GRID.index(std::pair{ GEO.col[std::size_t(s)], GEO.row[std::size_t(s)] });
        return a;
}();
constexpr int PAD_SIZE = PAD_OF[std::size_t(N - 1)] + 1;
static_assert([] { for (int s = 1; s < N; ++s) if (PAD_OF[std::size_t(s)] <= PAD_OF[std::size_t(s - 1)]) return false; return true; }(),
              "the padded numbering keeps the PDN order");
static_assert([] { for (int s = 0; s < N; ++s) for (int d = 0; d < 4; ++d) {
                        int const t = square_at(GEO.row[std::size_t(s)] + DR[d], GEO.col[std::size_t(s)] + DC[d]);
                        if (t >= 0 && PAD_OF[std::size_t(t)] != PAD_OF[std::size_t(s)] + STEP[d]) return false;
                } return true; }(), "every diagonal step is its stride");

using pboard = xstd::bit_align<xstd::bit_fixed_set<PAD_SIZE>>;
constexpr std::array<int, std::size_t(PAD_SIZE)> DENSE_OF = [] {       // padded square -> dense square, -1 for a ghost
        std::array<int, std::size_t(PAD_SIZE)> a{};
        for (auto& x : a) x = -1;
        for (int s = 0; s < N; ++s) a[std::size_t(PAD_OF[std::size_t(s)])] = s;
        return a;
}();
constexpr pboard PLAYABLE = [] { pboard b; for (int s = 0; s < N; ++s) b.insert(std::size_t(PAD_OF[std::size_t(s)])); return b; }();

// dense <-> padded: the dense bitboard's bits deposited onto the playable squares (PDEP), and gathered back (PEXT)
// (one integer if both fit one, else over the owners of any width: a PDEP or PEXT per block)
pboard to_pad(bitboard const& x)
{
        if constexpr (BLOCKS == 1 && PAD_SIZE <= 64) return xstd::bit_expand(block_bits(x, 0), PLAYABLE);
        else return xstd::bit_expand(xstd::bit_convert<pboard>(x), PLAYABLE);
}
bitboard to_dense(pboard const& y)
{
        if constexpr (BLOCKS == 1 && PAD_SIZE <= 64) return bitboard_of_block(xstd::bit_compress<word>(y, PLAYABLE), 0);
        else return xstd::bit_convert<bitboard>(xstd::bit_compress(y, PLAYABLE));
}

pboard shifted(pboard x, int k)                         // every square moved by k (positive: down the board)
{
        if (k > 0) x <<= std::size_t(k);
        else x >>= std::size_t(-k);
        return x;
}

// the squares along each ray, from (not including) a square, and the ray from a square including it
std::array<std::array<pboard, 4>, std::size_t(PAD_SIZE)> RAY{};

void init_rays()
{
        for (int s = 0; s < N; ++s)
                for (int d = 0; d < 4; ++d)
                        for (int r = row_of(s) + DR[d], c = col_of(s) + DC[d]; square_at(r, c) >= 0; r += DR[d], c += DC[d])
                                rays[s][d].push_back(square_at(r, c));
        for (int s = 0; s < N; ++s)
                for (int d = 0; d < 4; ++d)
                        for (int t : rays[std::size_t(s)][std::size_t(d)]) RAY[std::size_t(PAD_OF[std::size_t(s)])][std::size_t(d)].insert(std::size_t(PAD_OF[std::size_t(t)]));
}
bool const rays_ready = (init_rays(), true);

// the first square of a nonempty set along direction d (the nearest one: the lowest going down, the highest going up)
int first_along(pboard const& x, int d) { return int(STEP[d] > 0 ? x.front() : x.back()); }

// the empty squares a king on sq reaches in direction d (its ray up to the first piece), and that first piece (-1: none)
pboard king_reach(int sq, int d, pboard const& empty, int& blocker)
{
        pboard ray = RAY[std::size_t(sq)][std::size_t(d)];
        pboard const occupied = ray - empty;
        blocker = -1;
        if (occupied.empty()) return ray;
        blocker = first_along(occupied, d);
        ray -= RAY[std::size_t(blocker)][std::size_t(d)];
        ray.erase(std::size_t(blocker));
        return ray;
}

constexpr bool man_dir(int us, int d) { return us == 0 ? d < 2 : d >= 2; }    // a man's forward directions
constexpr std::array<pboard, 2> PROMO_PAD = [] {        // the promotion rows, padded: White's the top row, Black's the bottom
        std::array<pboard, 2> a{};
        for (int s = 0; s < N; ++s) {
                if (GEO.row[std::size_t(s)] == 0) a[0].insert(std::size_t(PAD_OF[std::size_t(s)]));
                if (GEO.row[std::size_t(s)] == BOARD_H - 1) a[1].insert(std::size_t(PAD_OF[std::size_t(s)]));
        }
        return a;
}();

// a position on padded bitboards, from the side to move: its men and kings, the opponent's pieces, the empty squares
struct PadPos {
        pboard men, kings, enemy, empty;
        int us = 0;
};
PadPos pad_pos(Pos const& p)
{
        PadPos q;
        q.us = p.stm;
        q.men = to_pad(p.m[p.stm]); q.kings = to_pad(p.k[p.stm]); q.enemy = to_pad(p.m[1 - p.stm] | p.k[1 - p.stm]);
        q.empty = PLAYABLE - q.men - q.kings - q.enemy;
        return q;
}

// a move without its successor: padded squares, the captured pieces (padded), a king or a man, a promotion
struct MoveRef {
        int from, to;
        pboard captured;
        bool king;
        bool promotes;
        bool capture() const { return !captured.empty(); }
        int from_sq() const { return DENSE_OF[std::size_t(from)]; }     // the dense squares
        int to_sq() const { return DENSE_OF[std::size_t(to)]; }
};

// every legal move of a position, without building its successor: f(MoveRef const&) returns false to stop, and then
// for_each_move returns false. Captures first: all of them are found before the first is passed on (a later piece can
// still have a longer capture under the majority rule), into a buffer, where the same capture by another path is dropped;
// moves without capture only when there is no capture, streamed straight from the shifts and the rays.
template<class F>
bool for_each_move(PadPos const& pp, F&& f)
{
        struct Cap { int from, to; pboard captured; bool king; };
        alignas(Cap) unsigned char raw[MoveList::CAP * sizeof(Cap)];   // uninitialised: no zeroing per call
        Cap* const buf = std::launder(reinterpret_cast<Cap*>(raw));
        std::size_t nbuf = 0;
        int best = 0, from = 0;
        bool is_king = false;
        int const us = pp.us;
        auto const add = [&](int to, pboard const& cap, int n) {
                if constexpr (!MAJORITY) n = 1;         // every capture counts the same, but a capture is compulsory
                if (n < best) return;
                if (n > best) { best = n; nbuf = 0; }
                if (!keep_duplicates)
                        for (std::size_t i = 0; i < nbuf; ++i) if (buf[i].from == from && buf[i].to == to && buf[i].captured == cap) return;
                if (nbuf == MoveList::CAP) { std::cerr << "too many captures" << std::endl; std::abort(); }
                ::new (static_cast<void*>(buf + nbuf++)) Cap{ from, to, cap, is_king };
        };
        // the continuations from sq: empty during the capture (the origin vacated, the captured pieces still there)
        auto const capture = [&](auto&& self, int sq, pboard const& empty, pboard const& cap, int n) -> void {
                bool any = false;
                pboard const targets = pp.enemy - cap;
                for (int d = 0; d < 4; ++d) {
                        if (!MEN_CAPTURE_BACK && !is_king && !man_dir(us, d)) continue;
                        if (LONG_KINGS && is_king) {
                                int v;
                                king_reach(sq, d, empty, v);
                                if (v < 0 || !targets.contains(std::size_t(v))) continue;
                                int w;
                                pboard const land = king_reach(v, d, empty, w);
                                for (auto const t : land) { any = true; self(self, int(t), empty, cap | pboard{ std::size_t(v) }, n + 1); }
                        } else {
                                int const v = sq + STEP[d], t = v + STEP[d];
                                if (v < 0 || t < 0 || t >= PAD_SIZE || !targets.contains(std::size_t(v)) || !empty.contains(std::size_t(t))) continue;
                                any = true;
                                self(self, t, empty, cap | pboard{ std::size_t(v) }, n + 1);
                        }
                }
                if (!any && n > 0) add(sq, cap, n);
        };
        pboard jumpers;
        for (int d = 0; d < 4; ++d)
                if (MEN_CAPTURE_BACK || man_dir(us, d))
                        jumpers |= pp.men & shifted(pp.enemy, -STEP[d]) & shifted(pp.empty, -2 * STEP[d]);
        is_king = false;
        for (auto const sq : jumpers) { from = int(sq); capture(capture, from, pp.empty | pboard{ std::size_t(sq) }, pboard{}, 0); }
        is_king = true;
        for (auto const sq : pp.kings) { from = int(sq); capture(capture, from, pp.empty | pboard{ std::size_t(sq) }, pboard{}, 0); }
        if (best > 0) {
                for (std::size_t i = 0; i < nbuf; ++i) {
                        Cap const& c = buf[i];
                        if (!f(MoveRef{ c.from, c.to, c.captured, c.king, !c.king && PROMO_PAD[std::size_t(us)].contains(std::size_t(c.to)) })) return false;
                }
                return true;
        }
        for (int d = 0; d < 4; ++d) {                   // men, one shift per forward direction
                if (!man_dir(us, d)) continue;
                for (auto const t : shifted(pp.men, STEP[d]) & pp.empty)
                        if (!f(MoveRef{ int(t) - STEP[d], int(t), pboard{}, false, PROMO_PAD[std::size_t(us)].contains(std::size_t(t)) })) return false;
        }
        for (auto const sq : pp.kings)                  // kings, by their rays (one step for short kings)
                for (int d = 0; d < 4; ++d) {
                        pboard reach;
                        if constexpr (LONG_KINGS) { int b; reach = king_reach(int(sq), d, pp.empty, b); }
                        else {
                                int const t = int(sq) + STEP[d];
                                if (t >= 0 && t < PAD_SIZE && pp.empty.contains(std::size_t(t))) reach.insert(std::size_t(t));
                        }
                        for (auto const t : reach) if (!f(MoveRef{ int(sq), int(t), pboard{}, true, false })) return false;
                }
        return true;
}

// the successor of a move
Pos apply(Pos const& p, MoveRef const& m)
{
        Pos q = p;
        int const us = p.stm, them = 1 - us;
        std::size_t const f = std::size_t(m.from_sq()), t = std::size_t(m.to_sq());
        if (m.king) { q.k[us].erase(f); q.k[us].insert(t); }
        else if (m.promotes) { q.m[us].erase(f); q.k[us].insert(t); }
        else { q.m[us].erase(f); q.m[us].insert(t); }
        if (m.capture()) { bitboard const c = to_dense(m.captured); q.m[them] -= c; q.k[them] -= c; }
        q.stm = them;
        return q;
}

Move to_move(Pos const& p, MoveRef const& m) { return { m.from_sq(), m.to_sq(), m.capture() ? to_dense(m.captured) : bitboard{}, apply(p, m) }; }

MoveList moves(Pos const& p)
{
        MoveList out;
        for_each_move(pad_pos(p), [&](MoveRef const& m) { out.push_back(to_move(p, m)); return true; });
        return out;
}

// whether the side to move can capture: the men by shifts, the kings by their rays
bool has_capture(Pos const& p)
{
        int const us = p.stm, them = 1 - us;
        pboard const men = to_pad(p.m[us]), kings = to_pad(p.k[us]), enemy = to_pad(p.m[them] | p.k[them]);
        pboard const empty = PLAYABLE - men - kings - enemy;
        for (int d = 0; d < 4; ++d) {
                if (!MEN_CAPTURE_BACK && !man_dir(us, d)) continue;
                if (!(men & shifted(enemy, -STEP[d]) & shifted(empty, -2 * STEP[d])).empty()) return true;
        }
        if (kings.empty()) return false;
        if constexpr (!LONG_KINGS) {
                for (int d = 0; d < 4; ++d)
                        if (!(kings & shifted(enemy, -STEP[d]) & shifted(empty, -2 * STEP[d])).empty()) return true;
                return false;
        } else {
                pboard const victims = enemy & [&] { pboard x; for (int d = 0; d < 4; ++d) x |= shifted(empty, -STEP[d]); return x; }();
                if (victims.empty()) return false;
                for (auto const sq : kings)
                        for (int d = 0; d < 4; ++d) {
                                int b;
                                king_reach(int(sq), d, empty, b);
                                if (b >= 0 && enemy.contains(std::size_t(b))) {
                                        int const t = b + STEP[d];
                                        if (t >= 0 && t < PAD_SIZE && empty.contains(std::size_t(t)) && RAY[std::size_t(b)][std::size_t(d)].contains(std::size_t(t))) return true;
                                }
                        }
                return false;
        }
}

} // namespace

#endif // EGDB_OLD_MOVES_HPP
