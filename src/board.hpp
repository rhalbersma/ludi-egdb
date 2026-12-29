//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#ifndef EGDB_BOARD_HPP
#define EGDB_BOARD_HPP

// The board and the rules chosen at compile time, positions, moves, slices and their index, and positions as text: what
// the builder of the databases (tbgen) and the earlier programs (egdb_6x6, thompson86) share.

#include <ludi/dctl.hpp>                            // board, variants
#include <ludi/geom/played.hpp>                    // played
#include <ludi/geom/region.hpp>                    // point, rect, region, vector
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
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// The game: any of Ludi-dctl's variants by its name, for its rules, its goal and its board. Another board is given by
// -DEGDB_BOARD=<a ludi::dctl::board>, or by -DEGDB_WIDTH= and -DEGDB_HEIGHT=, with -DEGDB_PARITY= (1: a1 dark, playable, the
// default; 0: a1 light) and the squares cut out of it, -DEGDB_LAKE=h8,j10. The playable squares are numbered as in PDN: the
// dark squares, those cut out included, 1.. in reading order from the top left; inside, the playable squares are 0..N-1 in
// that order (dense), so a row is a run of consecutive squares. White's men move up and promote on the top row, Black's
// down to the bottom row.
#ifndef EGDB_VARIANT
#define EGDB_VARIANT international
#endif
#define EGDB_TEXT_OF(...) #__VA_ARGS__
#define EGDB_TEXT(...) EGDB_TEXT_OF(__VA_ARGS__)
#ifndef EGDB_PARITY
#define EGDB_PARITY 1
#endif
#ifndef EGDB_LAKE
#define EGDB_LAKE
#endif
constexpr auto GAME = [] {
        auto game = ludi::dctl::variants::EGDB_VARIANT;
#ifdef EGDB_MAX_STREAK
        game.rules.max_same_king_move = EGDB_MAX_STREAK;        // another limit on the moves in a row of one king, 0: none
#endif
        return game;
}();
constexpr std::string_view GAME_NAME = EGDB_TEXT(EGDB_VARIANT);

// A board of w by h without the squares of a list such as "h8,j10".
constexpr ludi::dctl::board make_board(int w, int h, bool a1, std::string_view lake)
{
        auto region = ludi::geom::region(ludi::geom::rect(w, h));
        for (std::size_t i = 0; i < lake.size();) {
                if (lake[i] < 'a' || lake[i] > 'z') { ++i; continue; }
                int const file = lake[i++] - 'a';
                int rank = 0;
                while (i < lake.size() && lake[i] >= '0' && lake[i] <= '9') rank = 10 * rank + (lake[i++] - '0');
                region = region - ludi::geom::rect(ludi::geom::point{ file, rank - 1 }, ludi::geom::vector{ 1, 1 });
        }
        return { .region = region, .played = a1 ? ludi::geom::played::even : ludi::geom::played::odd };
}

#if defined(EGDB_BOARD)
constexpr ludi::dctl::board BOARD = EGDB_BOARD;
#elif defined(EGDB_WIDTH)
constexpr ludi::dctl::board BOARD = make_board(EGDB_WIDTH, EGDB_HEIGHT, EGDB_PARITY != 0, EGDB_TEXT(EGDB_LAKE));
#else
constexpr ludi::dctl::board BOARD = GAME.board;
#endif
constexpr int BOARD_W = BOARD.region.bounding_rect().extent.file, BOARD_H = BOARD.region.bounding_rect().extent.rank;
constexpr int PARITY = BOARD.played == ludi::geom::played::even ? 1 : 0;       // 1: a1 is dark

// a square (file, row from the top) is dark; the corner a1 is, or its neighbours are
constexpr bool dark(int file, int row) { return (file + BOARD_H - 1 - row) % 2 != PARITY; }
constexpr int PDN_SIZE = (BOARD_W * BOARD_H + PARITY) / 2;     // the dark squares, those cut out included

struct Geometry {
        int n = 0;                                      // playable squares
        std::array<int, PDN_SIZE> dense{};              // PDN index -> playable square, -1 for a square cut out
        std::array<int, PDN_SIZE> pdn_row{}, pdn_col{}; // PDN index -> row from the top, file
        std::array<int, PDN_SIZE> pdn{}, row{}, col{};  // playable square -> PDN index, row from the top, file
};
constexpr Geometry GEO = [] {
        Geometry g;
        std::size_t i = 0;
        for (int r = 0; r < BOARD_H; ++r)
                for (int c = 0; c < BOARD_W; ++c) {
                        if (!dark(c, r)) continue;
                        g.pdn_row[i] = r; g.pdn_col[i] = c;
                        g.dense[i] = -1;
                        if (BOARD.region.contains(ludi::geom::point{ c, BOARD_H - 1 - r })) {
                                auto const s = std::size_t(g.n);
                                g.dense[i] = g.n;
                                g.pdn[s] = int(i); g.row[s] = r; g.col[s] = c;
                                ++g.n;
                        }
                        ++i;
                }
        return g;
}();
constexpr int N = GEO.n;
static_assert(BOARD_H >= 3 && N >= 2, "a board with a row between the promotion rows");

// the board's name, the top of the database tree: WxH, then -p0 for a light a1, then the squares cut out (10x10-h8)
std::string board_name()
{
        std::string s = std::to_string(BOARD_W) + "x" + std::to_string(BOARD_H) + (PARITY == 0 ? "-p0" : "");
        for (int i = 0; i < PDN_SIZE; ++i)
                if (GEO.dense[std::size_t(i)] < 0)
                        s += "-" + std::string(1, char('a' + GEO.pdn_col[std::size_t(i)])) + std::to_string(BOARD_H - GEO.pdn_row[std::size_t(i)]);
        return s;
}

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
constexpr int square_at(int r, int c) { return 0 <= c && c < BOARD_W && 0 <= r && r < BOARD_H && dark(c, r) ? GEO.dense[std::size_t((c + r * BOARD_W) / 2)] : -1; }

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

std::array<std::array<std::uint64_t, N + 1>, N + 1> binom{};

// colex ranks of the kings packed onto consecutive bits (xstd::bit_compress / bit_expand): the rank of a packed subset
// does not depend on the mask it was packed from, so one table of 2^N ranks serves every mask, and per number of
// kings k one table of the packed subsets in rank order (2^N entries over all k). Only for small boards (2^20 entries
// at most); on larger ones the ranks are sums of binomials over the set bits, and the unranks the greedy inverse.
constexpr bool RANK_TABLES = N <= 20;                  // (one block)
std::vector<std::uint32_t> rank_table, unrank_table;
std::array<std::uint32_t, N + 2> unrank_offset{};

void init_tables()
{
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

// How often a side with kings and men may move the same king in a row (Frisian draughts, article 17: 3), until it captures
// or moves another piece; 0: no limit
constexpr int MAX_STREAK = GAME.rules.max_same_king_move;

// Per side the king it moved last and how often in a row; no moves: nothing counted, with the first square, so that equal
// positions compare equal. Without a limit nothing is kept
class Streaks {
        std::array<std::uint8_t, 2> king_{}, moves_{};

public:
        bool operator==(Streaks const&) const = default;
        int king(int side) const { return king_[std::size_t(side)]; }
        int moves(int side) const { return moves_[std::size_t(side)]; }
        void set(int side, int king, int moves)
        {
                king_[std::size_t(side)] = std::uint8_t(moves == 0 ? 0 : king);
                moves_[std::size_t(side)] = std::uint8_t(moves);
        }
};
struct NoStreaks {
        bool operator==(NoStreaks const&) const = default;
        static int king(int) { return 0; }
        static int moves(int) { return 0; }
        static void set(int, int, int) {}
};

struct Pos {
        bitboard m[2]{};        // men   [0] = white, [1] = black
        bitboard k[2]{};        // kings
        int stm = 0;            // 0 = white to move, 1 = black to move
        [[no_unique_address]] std::conditional_t<MAX_STREAK != 0, Streaks, NoStreaks> streak{};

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
                for (int s = 0; s < N; ++s) { auto const [c, r] = f(GEO.col[std::size_t(s)], GEO.row[std::size_t(s)]); if (square_at(r, c) < 0) return false; }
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
        for (int s : { 0, 1 }) q.streak.set(s, MIRROR_SQ[std::size_t(p.streak.king(1 - s))], p.streak.moves(1 - s));
        return q;
}

// ---------------------------------------------------------------- move generation

struct Move {
        int from, to;
        bitboard captured;
        Pos next;
};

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
                        if (auto const mark = item.find('^'); mark != std::string::npos) {     // K46^2: this king has just moved twice in a row
                                int const n = std::stoi(item.substr(mark + 1));
                                if (!king || n < 1 || n > MAX_STREAK || p.streak.moves(side) != 0) return false;
                                p.streak.set(side, sq, n);
                        }
                }
                i = j;
        }
        // men on their own promotion row are illegal
        if (!(p.m[0] & PROMO_WHITE).empty() || !(p.m[1] & PROMO_BLACK).empty()) return false;
        for (int side : { 0, 1 }) if (p.streak.moves(side) != 0 && p.m[side].empty()) return false;      // kings alone are not counted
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
                        if (int const n = p.streak.moves(side); k && n != 0 && p.streak.king(side) == sq) s += '^' + std::to_string(n);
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
