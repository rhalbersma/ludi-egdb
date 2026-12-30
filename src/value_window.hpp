#pragma once
// The value bytes of a table that is being solved, and what is kept of them on disk.
//
// One signed byte per position, 0 unknown, positive for a win, negative for a loss, the faster the further from 0:
//
//      -128        drawn        certain: every move leaves the table, and the best of them draws
//      -127 .. -3  a loss       rank 127 - |c| of the window, the fastest first
//        -2        deep_loss    a certain loss deeper than the window, its depth in a waiting list
//        -1        candidate    may be lost: to be checked in the next sweep
//         0        unknown      (fresh memory; a draw at the end)
//        +1        at_least_draw
//        +2        deep_win     a certain win deeper than the window, its depth in a waiting list
//        +3 .. +127 a win      rank 127 - c of the window
//
// Of a dtm rank k is 2k or 2k + 1 plies: a win and a loss never take the same number of plies modulo 2, so the sign tells
// which. Of a dtz it is k plies: the loser can be made to convert, so wins and losses both take any number.
// The window slides: window n starts at rank step * n and shares its first ranks with the end of window n - 1: two of a dtm, three
// of a dtz, where a sweep takes two depths.
// Going to a later window (see Windows) writes the depths that are finished to a scratch file, and they become +-127: this
// fast or faster, the depth is on disk. The depths found ahead of their window wait in lists in the same file, a list per
// window, as the bytes they will be there.

#include "positional_file.hpp"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace values {

using Code = std::int8_t;
inline constexpr Code drawn = -128, deep_loss = -2, candidate = -1, unknown = 0, at_least_draw = 1, deep_win = 2, fastest = 127;
constexpr bool is_win(int c) { return c > deep_win; }
constexpr bool is_loss(int c) { return c < deep_loss && c != drawn; }

// Plies and ranks. halved: two plies to a rank, a win taking win_parity modulo 2 and a loss the other parity
struct Ranks {
        bool halved;
        int win_parity;
        constexpr int win_plies(int rank) const { return halved ? 2 * rank + win_parity : rank; }
        constexpr int loss_plies(int rank) const { return halved ? 2 * rank + 1 - win_parity : rank; }
        constexpr int rank(int plies) const { return halved ? plies >> 1 : plies; }
};

// Window n, at ranks step * n and on, the first of them in the window before it too
struct Window {
        static constexpr int ranks = 125;                       // +-3 is the last of them
        int overlap = 2, step = ranks - overlap, n = 0;

        constexpr Window at(int number) const { return { overlap, step, number }; }
        constexpr int first() const { return step * n; }
        constexpr int last() const { return first() + step + overlap - 1; }
        constexpr bool has(int rank) const { return rank <= last(); }
        constexpr int rank(int c) const { return fastest - (c < 0 ? -c : c) + first(); }
        constexpr Code win(int rank) const { return Code(fastest - (rank - first())); }
        constexpr Code loss(int rank) const { return Code(-win(rank)); }
        // the window whose waiting list has a rank beyond this one: the first that holds it
        constexpr int waits_in(int rank) const { return (rank - overlap) / step; }
        // whether c says only "this fast or faster"
        constexpr bool finished(int c) const { return n != 0 && (c == fastest || c == -fastest); }
};

// The blocks of values on disk: the depths of the windows left behind, and those of the windows to come
template<std::size_t block_size>
class Windows {
public:
        struct Place { std::uint64_t offset = 0; std::uint32_t size = 0, block = 0; };
        using Block = std::array<Code, block_size>;
        using Lists = std::map<int, std::vector<Place>>;        // per window

private:
        struct Left { int n = 0; std::vector<Place> place; };   // a window left behind: its blocks (size 0: none in it)
        std::string dir_;
        PositionalFile file_;
        std::atomic<std::uint64_t> end_{ 0 };
        std::vector<Left> left_;

        std::once_flag opened_;

        void open() { std::call_once(opened_, [this] { create(); }); }
        void create()
        {
                auto f = PositionalFile::scratch(dir_, "snapshots");
                if (!f) { std::cerr << f.error() << std::endl; std::exit(1); }
                file_ = std::move(*f);
        }

public:
        Lists waiting;

        // the scratch file lives in dir, from the first time it is needed
        explicit Windows(std::string dir) : dir_(std::move(dir)) {}

        std::uint64_t bytes() const { return end_.load(std::memory_order_relaxed); }
        std::size_t left() const { return left_.size(); }

        Place write(std::uint64_t block, std::span<Code const> values)
        {
                open();
                thread_local std::unique_ptr<ZSTD_CCtx, decltype([](ZSTD_CCtx* c) { ZSTD_freeCCtx(c); })> const context(ZSTD_createCCtx());
                char buffer[ZSTD_COMPRESSBOUND(block_size)];
                std::size_t const n = ZSTD_compressCCtx(context.get(), buffer, sizeof buffer, values.data(), values.size(), 1);
                Place const p{ end_.fetch_add(n, std::memory_order_relaxed), std::uint32_t(n), std::uint32_t(block) };
                if (!file_.write_at(buffer, n, p.offset)) { std::cerr << "snapshots: write failed (scratch space?)" << std::endl; std::exit(1); }
                return p;
        }
        // a block's values, to the front of values; how many
        std::size_t read(Place const& p, std::span<Code> values) const
        {
                thread_local std::unique_ptr<ZSTD_DCtx, decltype([](ZSTD_DCtx* c) { ZSTD_freeDCtx(c); })> const context(ZSTD_createDCtx());
                char buffer[ZSTD_COMPRESSBOUND(block_size)];
                std::size_t const n = file_.read_at(buffer, p.size, p.offset) ? ZSTD_decompressDCtx(context.get(), values.data(), values.size(), buffer, p.size) : 0;
                if (n == 0 || ZSTD_isError(n)) { std::cerr << "snapshots: read failed" << std::endl; std::exit(1); }
                return n;
        }

        // the blocks of the window that is being left, to be filled in
        std::vector<Place>& leave(int n, std::uint64_t blocks) { return left_.emplace_back(n, std::vector<Place>(blocks)).place; }

        // f(window number, values) for each window left behind with depths in this block
        template<class F>
        void for_each_left(std::uint64_t block, F const& f) const
        {
                Block b;
                for (Left const& w : left_)
                        if (Place const& p = w.place[block]; p.size != 0) f(w.n, std::span<Code const>(b).first(read(p, b)));
        }

        // for a checkpoint
        template<class Archive>
        void state(Archive& a)
        {
                std::uint64_t end = end_, n_left = left_.size(), n_waiting = waiting.size();
                a(end, n_left, n_waiting);
                left_.resize(n_left);
                for (Left& w : left_) a(w.n, w.place);
                if constexpr (Archive::loading) {
                        waiting.clear();
                        for (; n_waiting != 0; --n_waiting) { int n = 0; a(n); a(waiting[n]); }
                }
                else for (auto const& [n, places] : waiting) a(n, places);
                end_ = end;
                if (end != 0) { open(); a.file(file_, end); }
        }
};

} // namespace values
