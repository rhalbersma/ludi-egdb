//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#ifndef EGDB_WL_HPP
#define EGDB_WL_HPP

// Win or loss in one bit a position, for a game in which the first king wins. Such a game has only men and no draws, and every
// move takes it further: a capture leaves fewer men, any other move leaves the men one row further in all. So if the positions
// with the fewest men come first, and among those the ones furthest on, the outcome of every successor is known when a position
// is met, and one look at each position is enough: no passes, no counters, no markers.
//
// White is to move in every position; one with Black to move is the same turned round with the colours changed. A slice holds
// the positions with the same numbers of white and of black men in every row. Its index is a number with a digit per row, the
// way the men are placed in it, so that it has no holes. The slices of the materials w-b and b-w that are equally far on do not
// need one another, and all threads work on them.
//
// Included in tbgen.cpp, before its main: tbgen wl N [STORE].
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <execution>
#include <memory>

namespace wl {

constexpr int H = BOARD_H, R = N / H, PLACED = 1 << R;          // the rows, the squares in one, the ways to place men in it
constexpr bool POSSIBLE = BREAKTHROUGH && !GIVEAWAY && N <= 64 && N == H * R;
constexpr std::uint64_t ROW = PLACED - 1, CHUNK = 1 << 15;      // the positions of a task: whole words
using RowCounts = std::array<std::uint8_t, H>;                     // the men in every row

// how a row with w white and b black men is filled: the digit of a way, and the way of a digit
struct Digit { std::uint8_t white, black; };
struct Rows {
        std::array<std::array<std::uint8_t, PLACED>, PLACED> digit{};
        std::array<std::array<std::vector<Digit>, R + 1>, R + 1> ways;
        Rows()
        {
                for (int w = 0; w < PLACED; ++w)
                        for (int b = 0; b < PLACED; ++b)
                                if ((w & b) == 0) {
                                        auto& a = ways[std::size_t(std::popcount(unsigned(w)))][std::size_t(std::popcount(unsigned(b)))];
                                        digit[std::size_t(w)][std::size_t(b)] = std::uint8_t(a.size());
                                        a.push_back({ std::uint8_t(w), std::uint8_t(b) });
                                }
        }
};
Rows const rows;
constexpr std::size_t code(RowCounts const& c) { return std::ranges::fold_left(c, std::size_t(0), [](std::size_t x, int n) { return x * std::size_t(R + 1) + std::size_t(n); }); }

// every way to divide n men of a side over the rows, White's none in the first and Black's none in the last
struct Divisions {
        std::vector<RowCounts> all;
        std::vector<std::int32_t> at;                            // by code
};
Divisions divisions(int n, bool white)
{
        Divisions d;
        d.at.assign(std::size_t(std::pow(R + 1, H) + 0.5), -1);
        auto const fill = [&](this auto const& self, RowCounts& c, int row, int left) -> void {
                if (row == H) {
                        if (left == 0) { d.at[code(c)] = std::int32_t(d.all.size()); d.all.push_back(c); }
                        return;
                }
                int const most = row == (white ? 0 : H - 1) ? 0 : std::min(left, R);
                for (int k = 0; k <= most; ++k) { c[std::size_t(row)] = std::uint8_t(k); self(c, row + 1, left - k); }
        };
        RowCounts c{};
        fill(c, 0, n);
        return d;
}
constexpr int MOST = R * (H - 2) / 2;
std::array<std::array<Divisions, MOST + 1>, 2> divided;          // White's and Black's

struct Material {
        int w, b;
        std::vector<std::uint64_t> first;                       // the first word of a slice, by the two divisions
        std::vector<std::uint64_t> bits;                        // 1: the side to move wins
        std::uint64_t positions = 0, wins = 0;
};
std::array<std::array<std::unique_ptr<Material>, MOST + 1>, MOST + 1> materials;

std::uint64_t size_of(RowCounts const& w, RowCounts const& b)
{
        std::uint64_t n = 1;
        for (std::size_t r = 0; r < H; ++r) n *= w[r] + b[r] > R ? 0 : rows.ways[w[r]][b[r]].size();
        return n;
}

// whether the side to move wins: White has the men w, Black b
[[gnu::always_inline]] inline bool wins(std::uint64_t w, std::uint64_t b)
{
        std::uint64_t i = 0;
        std::size_t cw = 0, cb = 0;
        for (int r = 0; r < H; ++r) {
                auto const x = std::size_t(w >> (r * R) & ROW), y = std::size_t(b >> (r * R) & ROW);
                auto const nx = std::size_t(std::popcount(x)), ny = std::size_t(std::popcount(y));
                cw = cw * std::size_t(R + 1) + nx;
                cb = cb * std::size_t(R + 1) + ny;
                i = i * rows.ways[nx][ny].size() + rows.digit[x][y];
        }
        auto const nw = std::size_t(std::popcount(w)), nb = std::size_t(std::popcount(b));
        Material const& m = *materials[nw][nb];
        Divisions const& db = divided[1][nb];
        std::uint64_t const at = m.first[std::size_t(divided[0][nw].at[cw]) * db.all.size() + std::size_t(db.at[cb])];
        return m.bits[at + i / 64] >> (i % 64) & 1;
}

std::uint64_t turned(std::uint64_t x)                           // the board turned round
{
        x = std::byteswap(x);
        x = (x >> 4 & 0x0f0f0f0f0f0f0f0f) | (x & 0x0f0f0f0f0f0f0f0f) << 4;
        x = (x >> 2 & 0x3333333333333333) | (x & 0x3333333333333333) << 2;
        x = (x >> 1 & 0x5555555555555555) | (x & 0x5555555555555555) << 1;
        return x >> ((64 - N) & 63);
}

Pos position(std::uint64_t w, std::uint64_t b)
{
        Pos p{};
        p.m[0] = bitboard_of_block(w, 0);
        p.m[1] = bitboard_of_block(b, 0);
        p.stm = 0;
        return p;
}

// the outcome of a position from its successors: it wins if a move makes a king, takes the last man, or leaves a loss
bool decide(std::uint64_t w, std::uint64_t b)
{
        return !ludi_moves::for_each_move(position(w, b), [](Move const& mv) {
                Pos const& q = mv.next;
                if (!q.k[0].empty() || q.m[1].empty()) return false;
                return wins(turned(std::uint64_t(block_bits(q.m[1], 0))), turned(std::uint64_t(block_bits(q.m[0], 0))));
        });
}

// f(index, white men, black men) for the positions [lo, hi) of a slice
template<class F>
void for_each_position(RowCounts const& cw, RowCounts const& cb, std::uint64_t lo, std::uint64_t hi, F&& f)
{
        std::array<std::vector<Digit> const*, H> ways;
        std::array<std::size_t, H> d;
        std::uint64_t w = 0, b = 0;
        for (std::size_t r = 0; r < H; ++r) ways[r] = &rows.ways[cw[r]][cb[r]];
        auto x = lo;
        for (std::size_t r = H; r-- > 0;) { d[r] = x % ways[r]->size(); x /= ways[r]->size(); }
        auto const flip = [&](std::size_t r) {
                Digit const g = (*ways[r])[d[r]];
                w ^= std::uint64_t(g.white) << (r * R);
                b ^= std::uint64_t(g.black) << (r * R);
        };
        for (std::size_t r = 0; r < H; ++r) flip(r);
        for (auto i = lo; i < hi; ++i) {
                f(i, w, b);
                for (std::size_t r = H; r-- > 0;) {
                        flip(r);
                        bool const carry = ++d[r] == ways[r]->size();
                        if (carry) d[r] = 0;
                        flip(r);
                        if (!carry) break;
                }
        }
}

struct Task { Material* m; std::uint32_t w, b; std::uint64_t lo, hi, word; };

// the tasks of a material, by how many rows its men have still to go
void prepare(int w, int b, std::vector<std::vector<Task>>& layers)
{
        auto const &dw = divided[0][std::size_t(w)], &db = divided[1][std::size_t(b)];
        auto& m = materials[std::size_t(w)][std::size_t(b)];
        m = std::make_unique<Material>(w, b);
        m->first.reserve(dw.all.size() * db.all.size());
        auto const to_go = [](RowCounts const& c, bool white) {
                int n = 0;
                for (int r = 0; r < H; ++r) n += c[std::size_t(r)] * (white ? r : H - 1 - r);
                return std::size_t(n);
        };
        std::uint64_t words = 0;
        for (std::uint32_t i = 0; i < dw.all.size(); ++i)
                for (std::uint32_t j = 0; j < db.all.size(); ++j) {
                        m->first.push_back(words);
                        std::uint64_t const n = size_of(dw.all[i], db.all[j]);
                        if (n == 0) continue;
                        auto const t = to_go(dw.all[i], true) + to_go(db.all[j], false);
                        if (layers.size() <= t) layers.resize(t + 1);
                        for (std::uint64_t lo = 0; lo < n; lo += CHUNK) layers[t].push_back({ m.get(), i, j, lo, std::min(n, lo + CHUNK), words });
                        words += (n + 63) / 64;
                        m->positions += n;
                }
        m->bits.assign(words, 0);
}

template<class F>
void for_each_task(std::vector<Task> const& tasks, F&& f)
{
        std::for_each(std::execution::par, tasks.begin(), tasks.end(), [&](Task const& t) {
                f(t, divided[0][std::size_t(t.m->w)].all[t.w], divided[1][std::size_t(t.m->b)].all[t.b]);
        });
}

// every material of at most n men; with a store, each position against the .wdl and .dtm of the builder there
int run(int most, std::string const& store)
{
        if (!POSSIBLE) { std::cerr << "wl: for breakthrough on a board of at most 64 squares" << std::endl; return 2; }
        most = std::min(most, 2 * MOST);
        if (!store.empty()) { open_store(store, most); g_dir = store; g_frozen = true; }
        for (int n = 1; n <= std::min(MOST, most); ++n)
                for (int s : { 0, 1 }) divided[std::size_t(s)][std::size_t(n)] = divisions(n, s == 0);
        auto const now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        double const start = now();
        std::uint64_t total = 0, wrong = 0;
        for (int n = 2; n <= most; ++n)
                for (int w = std::max(1, n - MOST); 2 * w <= n; ++w) {
                        int const b = n - w;
                        double const t0 = now();
                        std::vector<std::vector<Task>> layers;
                        prepare(w, b, layers);
                        if (w != b) prepare(b, w, layers);
                        for (auto const& layer : layers)
                                for_each_task(layer, [](Task const& t, RowCounts const& cw, RowCounts const& cb) {
                                        std::uint64_t word = 0, won = 0;
                                        for_each_position(cw, cb, t.lo, t.hi, [&](std::uint64_t i, std::uint64_t white, std::uint64_t black) {
                                                word |= std::uint64_t(decide(white, black)) << (i % 64);
                                                if (i % 64 == 63 || i + 1 == t.hi) {
                                                        t.m->bits[t.word + i / 64] = word;
                                                        won += std::uint64_t(std::popcount(word));
                                                        word = 0;
                                                }
                                        });
                                        std::atomic_ref(t.m->wins).fetch_add(won, std::memory_order_relaxed);
                                });
                        double const t1 = now();
                        for (auto* m : { materials[std::size_t(w)][std::size_t(b)].get(), w == b ? nullptr : materials[std::size_t(b)][std::size_t(w)].get() })
                                if (m) {
                                        total += m->positions;
                                        std::cout << std::format("{}-{} {:>14} positions {:>14} wins", m->w, m->b, m->positions, m->wins);
                                        std::cout << '\n';
                                }
                        std::cout << std::format("   {:.1f} s, {} layers", t1 - t0, layers.size());
                        if (!store.empty()) {
                                std::atomic<std::uint64_t> bad{ 0 };
                                for (auto const& layer : layers)
                                        for_each_task(layer, [&](Task const& t, RowCounts const& cw, RowCounts const& cb) {
                                                for_each_position(cw, cb, t.lo, t.hi, [&](std::uint64_t i, std::uint64_t white, std::uint64_t black) {
                                                        bool const win = t.m->bits[t.word + i / 64] >> (i % 64) & 1;
                                                        if (wdl_of(probe(position(white, black))) != (win ? outcome::won : outcome::lost)) ++bad;
                                                });
                                        });
                                wrong += bad;
                                std::cout << std::format(", {} differ from {}, {:.1f} s", bad.load(), store, now() - t1);
                        }
                        std::cout << std::endl;
                }
        std::cout << std::format("done: {} positions, {} differ, {:.1f} s\n", total, wrong, now() - start);
        return wrong != 0;
}

} // namespace wl

#endif // EGDB_WL_HPP
