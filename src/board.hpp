//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#ifndef EGDB_BOARD_HPP
#define EGDB_BOARD_HPP

// The board and the rules chosen at compile time, positions, moves, slices and their index, and positions as text: what
// the builder of the databases (tbgen) and the earlier programs (egdb_6x6, thompson86) share.

#include <tabula/games/draughts.hpp>               // basic_draughts, draughts:: boards
#include <tabula/grids/chequer.hpp>               // chequer
#include <tabula/lake.hpp>                        // basic_lake, square_literals
#include <xstd/bits/bit/bit_compress.hpp>          // bit_compress
#include <xstd/bits/bit/bit_convert.hpp>           // bit_convert
#include <xstd/bits/bit/bit_expand.hpp>            // bit_expand
#include <xstd/bits/bit_set/bit_fixed_set.hpp>     // bit_fixed_set
#include <xstd/bits/bit_type_traits/bit_align.hpp> // bit_align
#include <xstd/bits/bit_type_traits/bit_least.hpp> // bit_least
#include <xstd/ints/bit/bit_reverse.hpp>           // bit_reverse
#include <algorithm>
#include <array>
#include <functional>
#include <numeric>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// The board: any tabula draughts board (tabula::basic_draughts: width, height, the colour of the corner a1, squares
// removed as a lake), chosen at compile time: -DEGDB_BOARD=<a tabula board type> (e.g. tabula::draughts::mertens_cut_j10),
// else -DEGDB_WIDTH=, -DEGDB_HEIGHT=, -DEGDB_PARITY= (1: a1 dark, playable, the default; 0: a1 light) and
// -DEGDB_LAKE='"h8"_sq, ...' (default 6 x 6, parity 1, no lake). The playable squares (dark, not in the lake) are
// numbered as in PDN: the squares of the chequer, lake squares included, 1.. in reading order from the top left
// (tabula: the index on the board flipped upside down); inside, the playable squares are 0..N-1 in that order (dense),
// so a row is a run of consecutive squares. White's men move up and promote on the top row, Black's down to the bottom
// row.
#ifndef EGDB_WIDTH
#define EGDB_WIDTH 6
#endif
#ifndef EGDB_HEIGHT
#define EGDB_HEIGHT 6
#endif
#ifndef EGDB_PARITY
#define EGDB_PARITY 1
#endif
#ifndef EGDB_LAKE
#define EGDB_LAKE
#endif
using namespace tabula::square_literals;
#ifdef EGDB_BOARD
using Board = EGDB_BOARD;
#else
using Board = tabula::basic_draughts<EGDB_WIDTH, EGDB_HEIGHT, EGDB_PARITY, tabula::basic_lake<EGDB_LAKE>>;
#endif
constexpr tabula::chequer GRID = Board::grid;
constexpr int BOARD_W = GRID.width, BOARD_H = GRID.height;
constexpr tabula::chequer PDN_GRID = GRID.flip();     // the same squares, rank 0 at the top: index = PDN number - 1
constexpr int PDN_SIZE = PDN_GRID.size();              // the dark squares, lake squares included

// a square (file, row from the top) is playable: on the board, dark and not in the lake
constexpr bool playable(int file, int row)
{
        return PDN_GRID.is_valid(std::pair{ file, row }) && Board::is_valid(Board::square(file, BOARD_H - 1 - row));
}

struct Geometry {
        int n = 0;                                      // playable squares
        std::array<int, PDN_SIZE> dense{};              // PDN index -> playable square, -1 for a lake square
        std::array<int, PDN_SIZE> pdn{}, row{}, col{};  // playable square -> PDN index, row from the top, file
};
constexpr Geometry GEO = [] {
        Geometry g;
        for (int i = 0; i < PDN_SIZE; ++i) {
                auto const [c, r] = PDN_GRID.coordinates(i);
                g.dense[std::size_t(i)] = -1;
                if (!playable(c, r)) continue;
                g.dense[std::size_t(i)] = g.n;
                g.pdn[std::size_t(g.n)] = i; g.row[std::size_t(g.n)] = r; g.col[std::size_t(g.n)] = c;
                ++g.n;
        }
        return g;
}();
constexpr int N = GEO.n;
static_assert(BOARD_H >= 3 && N >= 2, "a board with a row between the promotion rows");
static_assert([] { for (int i = 0; i < PDN_SIZE; ++i) { auto const [c, r] = PDN_GRID.coordinates(i); if (PDN_GRID.index(std::pair{ c, r }) != i) return false; } return true; }(),
              "tabula's PDN numbering: index and coordinates are inverse");

// the board's name, the top of the database tree: WxH, then -p0 for a light a1, then the lake squares (10x10-h8)
std::string board_name()
{
        std::string s = std::to_string(BOARD_W) + "x" + std::to_string(BOARD_H) + (GRID.parity == 0 ? "-p0" : "");
        for (int i = 0; i < PDN_SIZE; ++i)
                if (GEO.dense[std::size_t(i)] < 0) {
                        auto const [c, r] = PDN_GRID.coordinates(i);
                        s += "-" + std::string(1, char('a' + c)) + std::to_string(BOARD_H - r);
                }
        return s;
}

// the rules (see the top of the file)
#ifndef EGDB_6X6_CHECKERS
#define EGDB_6X6_CHECKERS 0
#endif
constexpr bool CHECKERS = EGDB_6X6_CHECKERS != 0;
constexpr bool LONG_KINGS = !CHECKERS;            // kings move and capture over any distance
constexpr bool MEN_CAPTURE_BACK = !CHECKERS;      // men capture backwards too
constexpr bool MAJORITY = !CHECKERS;              // the capture of the most pieces is compulsory
bool keep_duplicates = false;                     // perft only: keep moves that give the same position

// bitboards: xstd::bit_fixed_set<N> aligned to whole blocks of 64 bits (xstd::bit_align, as egdb_fast): BLOCKS blocks.
// Everything that treats a bitboard as integers goes through xstd's own conversions, a block at a time (block_bits:
// squares 64 b ... 64 b + 63 of a bitboard as one std::uint64_t), so it does not depend on how the set stores its bits;
// with one block (at most 64 squares) a bitboard converts to one std::uint64_t directly. The full board is
// FULL, so a complement is FULL - x.
constexpr int BLOCKS = (N + 63) / 64;
using bitboard = xstd::bit_align<xstd::bit_fixed_set<N>>;
static_assert(sizeof(bitboard) == 8 * BLOCKS, "whole blocks of 64 bits");
using word = std::uint64_t;
constexpr int WORD_BITS = 64;
constexpr word low_bits(int n) { return n >= WORD_BITS ? ~word(0) : (word(1) << n) - 1; }
bitboard square_bb(int s) { return bitboard{ std::size_t(s) }; }
constexpr bitboard squares_from_to(int lo, int hi)      // the squares lo .. hi - 1
{
        bitboard b;
        for (int s = lo; s < hi; ++s) b.insert(std::size_t(s));
        return b;
}
constexpr bitboard FULL = squares_from_to(0, N);
constexpr std::array<bitboard, BLOCKS> BLOCK_SQUARES = [] {          // the squares of each block
        std::array<bitboard, BLOCKS> a{};
        for (int b = 0; b < BLOCKS; ++b) a[std::size_t(b)] = squares_from_to(64 * b, std::min(N, 64 * b + 64));
        return a;
}();
template<class B = bitboard>                            // (a template: the one-block conversion is compiled only for one block)
word block_bits(B const& x, int b)                      // squares 64 b .. 64 b + 63 of x, as the bits of one integer
{
        if constexpr (BLOCKS == 1) return xstd::bit_convert<word>(x);
        else return xstd::bit_compress<word>(x & BLOCK_SQUARES[std::size_t(b)], BLOCK_SQUARES[std::size_t(b)]);
}
template<class B = bitboard>
B bitboard_of_block(word w, int b)                      // the inverse: one block's integer as squares
{
        if constexpr (BLOCKS == 1) return xstd::bit_convert<B>(w);
        else return xstd::bit_expand(w, BLOCK_SQUARES[std::size_t(b)]);
}

constexpr int row_of(int s) { return GEO.row[std::size_t(s)]; }        // 0 = the top row
constexpr int col_of(int s) { return GEO.col[std::size_t(s)]; }        // 0 = file a
constexpr int square_at(int r, int c) { return playable(c, r) ? GEO.dense[std::size_t(PDN_GRID.index(std::pair{ c, r }))] : -1; }

// the squares of each row, from the top
constexpr std::array<bitboard, BOARD_H> ROW_SQUARES = [] {
        std::array<bitboard, BOARD_H> a{};
        for (int s = 0; s < N; ++s) a[std::size_t(GEO.row[std::size_t(s)])].insert(std::size_t(s));
        return a;
}();
constexpr bitboard row_squares(int r) { return ROW_SQUARES[std::size_t(r)]; }

// directions: 0 = up-left, 1 = up-right, 2 = down-left, 3 = down-right
constexpr int DR[4] = { -1, -1, 1, 1 };
constexpr int DC[4] = { -1, 1, -1, 1 };

std::array<std::array<std::vector<int>, 4>, N> rays;
std::array<std::array<std::uint64_t, N + 1>, N + 1> binom{};

// colex ranks of the kings packed onto consecutive bits (xstd::bit_compress / bit_expand): the rank of a packed subset
// does not depend on the mask it was packed from, so one table of 2^N ranks serves every mask, and per number of
// kings k one table of the packed subsets in rank order (2^N entries over all k). Only for small boards (2^20 entries
// at most); on larger ones the ranks are sums of binomials over the set bits, and the unranks the greedy inverse.
constexpr bool RANK_TABLES = N <= 20;                  // (one block)
std::vector<std::uint32_t> rank_table, unrank_table;
std::array<std::uint32_t, N + 2> unrank_offset{};

void init_rays_padded();                // the move generator's rays (below)

void init_tables()
{
        for (int s = 0; s < N; ++s)
                for (int d = 0; d < 4; ++d)
                        for (int r = row_of(s) + DR[d], c = col_of(s) + DC[d]; square_at(r, c) >= 0; r += DR[d], c += DC[d])
                                rays[s][d].push_back(square_at(r, c));
        init_rays_padded();
        for (int n = 0; n <= N; ++n) {
                binom[n][0] = 1;
                for (int k = 1; k <= n; ++k) binom[n][k] = binom[n - 1][k - 1] + (k <= n - 1 ? binom[n - 1][k] : 0);
        }
        if constexpr (RANK_TABLES) {
                rank_table.assign(std::size_t(1) << N, 0);
                unrank_table.assign(std::size_t(1) << N, 0);
                constexpr word all = word(1) << std::min(N, 63);
                for (word c = 0; c < all; ++c) {
                        std::uint64_t r = 0;
                        int i = 0;
                        for (auto const sq : bitboard_of_block(c, 0)) r += binom[std::size_t(sq)][std::size_t(++i)];
                        rank_table[c] = std::uint32_t(r);
                }
                for (int k = 0; k <= N; ++k) unrank_offset[std::size_t(k) + 1] = unrank_offset[std::size_t(k)] + std::uint32_t(binom[N][std::size_t(k)]);
                for (word c = 0; c < all; ++c) unrank_table[unrank_offset[std::size_t(std::popcount(c))] + rank_table[c]] = std::uint32_t(c);
        }
}

constexpr bitboard PROMO_WHITE = row_squares(0);                             // the top row: White promotes there
constexpr bitboard PROMO_BLACK = row_squares(BOARD_H - 1);                   // the bottom row: Black promotes there

struct Pos {
        bitboard m[2]{};        // men   [0] = white, [1] = black
        bitboard k[2]{};        // kings
        int stm = 0;            // 0 = white to move, 1 = black to move

        bitboard occ() const { return m[0] | m[1] | k[0] | k[1]; }
        bool operator==(Pos const&) const = default;
};

// The colour mirror: a symmetry of the playable squares that swaps the top and the bottom row, so that with the colours
// swapped every position has a mirror image of the same value. The 180 degree rotation (square n <-> N + 1 - n: the word
// reversed) where it maps the playable squares onto themselves (even W + H and a symmetric lake), else the reflection in
// the middle row (odd H), else none: then every material is built in both colours (HAS_MIRROR).
enum class MirrorKind { none, rotation, reflection };
constexpr MirrorKind MIRROR = [] {
#ifdef EGDB_NO_MIRROR
        return MirrorKind::none;                        // for tests: every material in both colours, no lookup through the mirror
#endif
        auto const maps = [](auto f) {
                for (int s = 0; s < N; ++s) { auto const [c, r] = f(GEO.col[std::size_t(s)], GEO.row[std::size_t(s)]); if (!playable(c, r)) return false; }
                return true;
        };
        if (maps([](int c, int r) { return std::pair{ BOARD_W - 1 - c, BOARD_H - 1 - r }; })) return MirrorKind::rotation;
        if (maps([](int c, int r) { return std::pair{ c, BOARD_H - 1 - r }; })) return MirrorKind::reflection;
        return MirrorKind::none;
}();
constexpr bool HAS_MIRROR = MIRROR != MirrorKind::none;
constexpr std::array<int, std::size_t(N)> MIRROR_SQ = [] {             // the reflection, square by square
        std::array<int, std::size_t(N)> a{};
        for (int s = 0; s < N; ++s) a[std::size_t(s)] = MIRROR == MirrorKind::reflection ? square_at(BOARD_H - 1 - GEO.row[std::size_t(s)], GEO.col[std::size_t(s)]) : N - 1 - s;
        return a;
}();
static_assert(MIRROR != MirrorKind::rotation || [] { for (int s = 0; s < N; ++s) if (square_at(BOARD_H - 1 - GEO.row[std::size_t(s)], BOARD_W - 1 - GEO.col[std::size_t(s)]) != N - 1 - s) return false; return true; }(),
              "the rotation reverses the numbering");
char const* mirror_name() { return MIRROR == MirrorKind::rotation ? "rotation" : MIRROR == MirrorKind::reflection ? "reflection" : "none"; }

bitboard flip(bitboard const& x)
{
        if constexpr (MIRROR == MirrorKind::rotation && BLOCKS == 1) return bitboard_of_block(word(xstd::bit_reverse(block_bits(x, 0)) >> (WORD_BITS - N)), 0);
        else {
                bitboard y;
                for (auto const sq : x) y.insert(std::size_t(MIRROR_SQ[sq]));
                return y;
        }
}

Pos mirror(Pos const& p)
{
        Pos q;
        q.m[0] = flip(p.m[1]); q.m[1] = flip(p.m[0]);
        q.k[0] = flip(p.k[1]); q.k[1] = flip(p.k[0]);
        q.stm = 1 - p.stm;
        return q;
}

// ---------------------------------------------------------------- move generation

struct Move {
        int from, to;
        bitboard captured;
        Pos next;
};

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

void init_rays_padded()
{
        for (int s = 0; s < N; ++s)
                for (int d = 0; d < 4; ++d)
                        for (int t : rays[std::size_t(s)][std::size_t(d)]) RAY[std::size_t(PAD_OF[std::size_t(s)])][std::size_t(d)].insert(std::size_t(PAD_OF[std::size_t(t)]));
}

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

// ---------------------------------------------------------------- values

// Values are stored in one byte: the DTM in plies (odd = win, even = loss for the side to move),
// DRAW8 or UNKNOWN8. The public interface uses 16 bits (DRAW = 0xFFFF) so that memoised positions
// above the slices are not limited to 252 plies.
constexpr std::uint8_t MAXDTM8 = 252;
constexpr std::uint8_t DRAW8 = 253;
constexpr std::uint8_t UNKNOWN8 = 254;
constexpr std::uint8_t NONE8 = 255;
constexpr std::uint16_t DRAW = 0xFFFF;
constexpr int INF = 1 << 30;

std::uint16_t widen(std::uint8_t v) { return v == DRAW8 ? DRAW : v; }

std::string show(std::uint16_t v)
{
        if (v == DRAW) return "D";
        return (v & 1 ? "W" : "L") + std::to_string(v);
}

// ---------------------------------------------------------------- slices

// a slice's key packed into one integer: the white men, the black men (N bits each), the numbers of white and black kings
// (4 bits each); 64 bits up to 28 squares, 128 up to 60; beyond, the numbers of men and kings (4 bits each) and the two
// colex ranks of the men (white over the board, black over what is left) in mixed radix, in 128 bits
using KeyPack = std::conditional_t<(2 * N + 8 <= 64), std::uint64_t, unsigned __int128>;
constexpr bool RANKED_KEY = 2 * N + 8 > 128;
struct KeyPackHash {
        std::size_t operator()(KeyPack x) const
        {
                std::uint64_t h = std::uint64_t(x) * 0x9E3779B97F4A7C15ull;
                if constexpr (sizeof(KeyPack) > 8) h ^= std::uint64_t(x >> 64) * 0xC2B2AE3D27D4EB4Full;
                return std::size_t(h ^ (h >> 31));
        }
};

std::uint64_t rank_in(bitboard const& x, bitboard const& mask);
bitboard unrank_in(std::uint64_t r, int k, bitboard const& mask);

struct Key {
        bitboard wm, bm;
        int nwk, nbk;
        KeyPack pack() const
        {
                if constexpr (!RANKED_KEY)
                        return KeyPack(block_bits(wm, 0)) | KeyPack(block_bits(bm, 0)) << N | KeyPack(nwk) << (2 * N) | KeyPack(nbk) << (2 * N + 4);
                else {
                        std::size_t const a = wm.size(), b = bm.size();
                        KeyPack const r = KeyPack(rank_in(wm, FULL)) + KeyPack(binom[N][a]) * KeyPack(rank_in(bm, FULL - wm));
                        return r << 16 | KeyPack(a) << 12 | KeyPack(b) << 8 | KeyPack(nwk) << 4 | KeyPack(nbk);
                }
        }
        static Key unpack(KeyPack x)
        {
                if constexpr (!RANKED_KEY)
                        return { bitboard_of_block(word(x) & low_bits(N), 0), bitboard_of_block(word(x >> N) & low_bits(N), 0), int(x >> (2 * N) & 15), int(x >> (2 * N + 4) & 15) };
                else {
                        int const a = int(x >> 12 & 15), b = int(x >> 8 & 15);
                        KeyPack const r = x >> 16, c = KeyPack(binom[N][std::size_t(a)]);
                        bitboard const wm = unrank_in(std::uint64_t(r % c), a, FULL);
                        return { wm, unrank_in(std::uint64_t(r / c), b, FULL - wm), int(x >> 4 & 15), int(x & 15) };
                }
        }
};

Key key_of(Pos const& p)
{
        return { p.m[0], p.m[1], int(p.k[0].size()), int(p.k[1].size()) };
}

int pieces(Key const& k) { return int(k.wm.size() + k.bm.size()) + k.nwk + k.nbk; }

// slices are stored for one of each pair (slice, mirror(slice)) only (every slice on a board without the colour mirror)
bool canonical_key(Key const& k)
{
        if constexpr (!HAS_MIRROR) return true;
        Key m{ flip(k.bm), flip(k.wm), k.nbk, k.nwk };
        return k.pack() <= m.pack();
}

struct Meta {
        Key key;
        bitboard free;
        std::uint64_t nb;        // C(F - nwk, nbk)
        std::uint64_t P;         // positions per side to move
};

Meta meta_of(Key const& key)
{
        Meta s;
        s.key = key;
        s.free = FULL - (key.wm | key.bm);
        int F = int(s.free.size());
        s.nb = key.nwk <= F ? binom[F - key.nwk][key.nbk] : 0;
        s.P = key.nwk <= F ? binom[F][key.nwk] * s.nb : 0;
        return s;
}

// colex rank of x within mask (x subset of mask): x packed onto the low bits (PEXT), then one table entry (small
// boards) or the sum of C(position, i) over its i-th set bit; with several blocks, each block packed on its own and its
// positions offset by the mask's squares in the blocks before it
std::uint64_t rank_in(bitboard const& x, bitboard const& mask)
{
        if constexpr (BLOCKS == 1) {
                word const c = xstd::bit_compress<word>(x, mask);
                if constexpr (RANK_TABLES) return rank_table[c];
                else {
                        std::uint64_t r = 0;
                        std::size_t i = 0;
                        for (word b = c; b != 0; b &= b - 1) r += binom[std::size_t(std::countr_zero(b))][++i];
                        return r;
                }
        } else {
                std::uint64_t r = 0;                                    // the packed positions, over the owner (PEXT per block)
                std::size_t i = 0;
                for (auto const p : xstd::bit_compress(x, mask)) r += binom[std::size_t(p)][++i];
                return r;
        }
}

// the packed positions in c (bits 0 .. |mask| - 1, at most 64) spread over the mask (PDEP), block by block
bitboard expand_packed(word c, bitboard const& mask)
{
        return xstd::bit_expand(c, mask);
}

// the k-subset of mask with colex rank r: one table entry (small boards) or greedily, from the highest set bit down (the
// largest p with C(p, i) <= r is the i-th bit), spread over the mask (PDEP; with several blocks, each packed position into
// its block)
bitboard unrank_in(std::uint64_t r, int k, bitboard const& mask)
{
        if constexpr (RANK_TABLES) return xstd::bit_expand(word(unrank_table[unrank_offset[std::size_t(k)] + r]), mask);
        else {
                std::size_t const n = mask.size();
                std::size_t p = n;
                if (n <= std::size_t(WORD_BITS)) {
                        word c = 0;
                        for (std::size_t i = std::size_t(k); i > 0; --i) {
                                do --p; while (binom[p][i] > r);
                                r -= binom[p][i];
                                c |= word(1) << p;
                        }
                        return expand_packed(c, mask);
                }
                bitboard c;                                             // the packed positions, then spread over the mask
                for (std::size_t i = std::size_t(k); i > 0; --i) {
                        do --p; while (binom[p][i] > r);
                        r -= binom[p][i];
                        c.insert(p);
                }
                return xstd::bit_expand(c, mask);
        }
}

// every k-subset of mask, in colex order: Gosper's next combination on the packed bits, spread over the mask (a mask of
// at most 64 squares), else every rank unranked
template<class F>
void for_each_subset(bitboard const& mask, int k, F&& f)
{
        int const n = int(mask.size());
        if (k < 0 || k > n) return;
        if (k == 0) { f(bitboard{}); return; }
        if (n > WORD_BITS) {
                for (std::uint64_t r = 0; r < binom[std::size_t(n)][std::size_t(k)]; ++r) f(unrank_in(r, k, mask));
                return;
        }
        word const end = n == WORD_BITS ? 0 : word(1) << n;
        for (word c = low_bits(k);;) {
                f(expand_packed(c, mask));
                word const u = c & (~c + 1), v = c + u;
                if (v == 0 || (end != 0 && v >= end)) break;
                c = v | (((v ^ c) >> 2) / u);
        }
}

std::uint64_t index_of(Meta const& s, Pos const& p)
{
        std::uint64_t rw = rank_in(p.k[0], s.free);
        std::uint64_t rb = rank_in(p.k[1], s.free - p.k[0]);
        return rw * s.nb + rb;
}

Pos pos_of(Meta const& s, std::uint64_t idx, int stm)
{
        Pos p;
        p.m[0] = s.key.wm; p.m[1] = s.key.bm;
        p.k[0] = unrank_in(idx / s.nb, s.key.nwk, s.free);
        p.k[1] = unrank_in(idx % s.nb, s.key.nbk, s.free - p.k[0]);
        p.stm = stm;
        return p;
}

// ---------------------------------------------------------------- I/O

int pdn_number(int sq) { return GEO.pdn[std::size_t(sq)] + 1; }   // a playable square's PDN number

bool parse_fen(std::string const& fen, Pos& p)
{
        p = Pos{};
        std::string f;
        for (char ch : fen) if (!isspace(static_cast<unsigned char>(ch))) f += ch;
        if (f.empty()) return false;
        p.stm = (f[0] == 'B') ? 1 : 0;
        std::size_t i = f.find(':');
        while (i != std::string::npos && i + 1 < f.size()) {
                char colour = f[i + 1];
                int side = colour == 'W' ? 0 : 1;
                std::size_t j = f.find(':', i + 1);
                std::string list = f.substr(i + 2, j == std::string::npos ? std::string::npos : j - i - 2);
                std::stringstream ss(list);
                std::string item;
                while (std::getline(ss, item, ',')) {
                        if (item.empty()) continue;
                        bool king = item[0] == 'K';
                        int const i = std::stoi(king ? item.substr(1) : item) - 1;      // a PDN number
                        if (i < 0 || i >= PDN_SIZE || GEO.dense[std::size_t(i)] < 0) return false;
                        int const sq = GEO.dense[std::size_t(i)];
                        (king ? p.k[side] : p.m[side]).insert(std::size_t(sq));
                }
                i = j;
        }
        // men on their own promotion row are illegal
        if (!(p.m[0] & PROMO_WHITE).empty() || !(p.m[1] & PROMO_BLACK).empty()) return false;
        return true;
}

std::string fen_of(Pos const& p)
{
        std::string s = p.stm ? "B" : "W";
        for (int side = 0; side < 2; ++side) {
                s += side ? ":B" : ":W";
                bool first = true;
                for (int sq = 0; sq < N; ++sq) {
                        bool m = p.m[side].contains(std::size_t(sq)), k = p.k[side].contains(std::size_t(sq));
                        if (!m && !k) continue;
                        if (!first) s += ',';
                        first = false;
                        if (k) s += 'K';
                        s += std::to_string(pdn_number(sq));
                }
        }
        return s;
}

// the start position: (BOARD_H - 2) / 2 rows of men per side (W:W13,...,18:B1,...,6 on 6x6)
Pos start_pos()
{
        Pos p;
        for (int r = 0; r < (BOARD_H - 2) / 2; ++r) { p.m[1] |= row_squares(r); p.m[0] |= row_squares(BOARD_H - 1 - r); }
        return p;
}
std::string start_fen() { return fen_of(start_pos()); }
int start_men() { Pos const p = start_pos(); return int(std::max(p.m[0].size(), p.m[1].size())); }   // a side's men at the start

std::string notation(Move const& mv)
{
        return std::to_string(pdn_number(mv.from)) + (!mv.captured.empty() ? "x" : "-") + std::to_string(pdn_number(mv.to));
}

// ---------------------------------------------------------------- time

double seconds_since(std::chrono::steady_clock::time_point t0)
{
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

#endif // EGDB_BOARD_HPP
