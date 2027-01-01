//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// The slices of a large material. The placements of White's men, in the order of their rank, are cut into buckets of equal size,
// and so are those of Black's men, in the order of the rank of their mirror image. Slice (i, j) holds the positions with White's
// men in bucket i and Black's in bucket j. A man move lowers its own colour's rank and leaves the other's alone, so it stays in
// its slice or leads to one with a lower i or a lower j: the slices in order of number are a build order, each is solved,
// compressed and forgotten before the next. The mirror image of slice (i, j) is slice (j, i) of the mirrored material.
//
// The index within a slice, with Black to move: White's men, Black's men over the squares those leave, both as above, then the
// king index of the whole material (MatIndex). With White to move it is that of the mirror image, so that the side to move
// comes last (dual indexing), and a position and its mirror image always have the same index.
//
// That is the order of the files. In memory, while it is solved and as long as later slices ask for it, a slice has the
// kings in the order of the position itself whoever is to move (the held index): the moves of a run of positions then lead to
// runs of positions, with either side to move. With Black to move the two are the same.

#include "materials_6x6.hpp"
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <numeric>
#include <utility>
#include <vector>

namespace slices {

struct Slot {
        std::uint64_t slice, index;
        bool operator==(Slot const&) const = default;
};

// One side of it: the positions of a material with Black to move
class BlackToMove {
        MatIndex const* mi_;
        std::uint64_t white_, black_;                           // buckets
        std::vector<std::uint64_t> first_;                      // per rank of White's men and bucket of Black's: the index of the first of these among the placements of Black's men beside White's
        std::vector<std::uint64_t> base_;                       // the same: their first configuration in the slice
        std::vector<std::uint64_t> count_;                      // configurations per slice

        static std::uint64_t start(std::uint64_t bucket, std::uint64_t buckets, std::uint64_t n) { return (bucket * n + buckets - 1) / buckets; }

public:
        BlackToMove(MatIndex const& mi, std::uint64_t white, std::uint64_t black) : mi_(&mi), white_(white), black_(black)
        {
                Material const c = mi.c;
                first_.resize(mi.swm * (black + 1));
                base_.resize(mi.swm * black);
                count_.resize(white * black);
                std::vector<bitboard> starts;                   // Black's first placement of each bucket, turned
                for (std::uint64_t j = 0; j < black; ++j) starts.push_back(unrank_in(start(j, black, mi.sbm), c.bm, DOM_WM));
                for (std::uint64_t r = 0; r < mi.swm; ++r) {
                        bitboard const free = DOM_WM - flip(unrank_in(r, c.wm, DOM_WM));
                        std::uint64_t const n = CC[free.size()][std::size_t(c.bm)];
                        std::uint64_t const i = r * white / mi.swm;
                        for (std::uint64_t j = 0; j < black; ++j) {
                                // the first placement on the free squares with a rank of at least the bucket's first
                                std::uint64_t const from = rank_in(starts[j], DOM_WM);
                                auto const all = std::views::iota(std::uint64_t(0), n);
                                first_[r * (black + 1) + j] = std::uint64_t(std::ranges::partition_point(all, [&](std::uint64_t x) { return rank_in(unrank_in(x, c.bm, free), DOM_WM) < from; }) - all.begin());
                        }
                        first_[r * (black + 1) + black] = n;
                        for (std::uint64_t j = 0; j < black; ++j) {
                                std::uint64_t& so_far = count_[i * black + j];
                                base_[r * black + j] = so_far;
                                so_far += first_[r * (black + 1) + j + 1] - first_[r * (black + 1) + j];
                        }
                }
        }

        MatIndex const& index() const { return *mi_; }
        std::uint64_t configurations(std::uint64_t slice) const { return count_[slice]; }

        // the slice, and there the index of the first position with these men: the king index comes on top
        Slot first(Pos const& p) const
        {
                bitboard const black = flip(p.m[1]);
                std::uint64_t const r = rank_in(p.m[0], DOM_WM), j = rank_in(black, DOM_WM) * black_ / mi_->sbm;
                std::uint64_t const x = rank_in(black, DOM_WM - flip(p.m[0]));
                return { r * white_ / mi_->swm * black_ + j, (base_[r * black_ + j] + x - first_[r * (black_ + 1) + j]) * mi_->kings() };
        }

        // the men index (MatIndex) of configuration u of a slice
        std::uint64_t men(std::uint64_t slice, std::uint64_t u) const
        {
                std::uint64_t const i = slice / black_, j = slice % black_;
                // the last White placement of the bucket that starts at u or before it
                auto const ranks = std::views::iota(start(i, white_, mi_->swm), start(i + 1, white_, mi_->swm));
                std::uint64_t const r = *std::ranges::prev(std::ranges::partition_point(ranks, [&](std::uint64_t q) { return base_[q * black_ + j] <= u; }));
                bitboard const white = unrank_in(r, mi_->c.wm, DOM_WM);
                bitboard const black = unrank_in(u - base_[r * black_ + j] + first_[r * (black_ + 1) + j], mi_->c.bm, DOM_WM - flip(white));
                return mi_->men_index(white, flip(black));
        }
};

// Of n men of a colour moving up, their placements cut into buckets: per bucket the last one from which one step of a man (to any square of the
// next row, so no geometry is needed) can lead to it, itself if none
inline std::vector<std::uint64_t> last_from(int n, std::uint64_t placements, std::uint64_t buckets)
{
        std::vector<std::uint64_t> last(buckets);
        std::ranges::iota(last, std::uint64_t(0));
        for (std::uint64_t r = 0; r < placements; ++r) {
                bitboard const men = unrank_in(r, n, DOM_WM);
                for (auto const from : men)
                        for (auto const to : DOM_WM - men)
                                if (row_of(int(to)) == row_of(int(from)) - 1) {
                                        bitboard after = men;
                                        after.erase(from);
                                        after.insert(to);
                                        std::uint64_t& l = last[rank_in(after, DOM_WM) * buckets / placements];
                                        l = std::max(l, r * buckets / placements);
                                }
        }
        return last;
}

class Slices {
        std::uint64_t white_, black_;
        BlackToMove direct_, turned_;                           // of the material, and of its mirror image
        static constexpr std::uint64_t TABLE = std::uint64_t(1) << 24;
        mutable std::once_flag made_;
        mutable std::vector<std::uint32_t> held_;               // of up to TABLE placements of the kings: the held index of each, White to move (the same beside any men)

        void make_held() const
        {
                std::uint64_t const kings = direct_.index().kings();
                if (kings > TABLE) return;
                held_.resize(kings);
                std::uint64_t slice = 0;
                while (configurations(slice) == 0) ++slice;
                for_each_position(slice, 0, kings, 0, [&](std::uint64_t i, Pos const& p) { held_[i] = std::uint32_t(held_king_index(p)); });
        }

public:
        // buckets for the men of White and of Black
        Slices(Material c, std::uint64_t white, std::uint64_t black)
                : white_(white), black_(black), direct_(mat_index(c), white, black), turned_(mat_index(mirror_of(c)), black, white) {}

        std::uint64_t number() const { return white_ * black_; }
        std::uint64_t mirrored(std::uint64_t slice) const { return slice % black_ * white_ + slice / black_; }          // the slice of the mirror images
        std::uint64_t size(std::uint64_t slice) const { return configurations(slice) * direct_.index().kings(); }
        std::uint64_t configurations(std::uint64_t slice) const { return direct_.configurations(slice); }
        std::uint64_t men(std::uint64_t slice, std::uint64_t u) const { return direct_.men(slice, u); }

        // per slice: the last one, in the order of their numbers, that a man move leads out of into it
        std::vector<std::uint64_t> last_users() const
        {
                MatIndex const& mi = direct_.index();
                auto const white = last_from(mi.c.wm, mi.swm, white_), black = last_from(mi.c.bm, mi.sbm, black_);
                std::vector<std::uint64_t> last(number());
                for (std::uint64_t i = 0; i < white_; ++i) for (std::uint64_t j = 0; j < black_; ++j) last[i * black_ + j] = std::max(white[i] * black_ + j, i * black_ + black[j]);
                return last;
        }

        // the slice, and there the index of the first position with these men and this side to move: the king index comes on top
        Slot first(Pos const& p) const
        {
                if (p.stm == 1) return direct_.first(p);
                Slot const s = turned_.first(mirror(p));
                return { s.slice % white_ * black_ + s.slice / white_, s.index };
        }
        std::uint64_t king_index(Pos const& p) const { return p.stm == 1 ? direct_.index().king_index(p) : turned_.index().king_index(mirror(p)); }
        std::uint64_t held_king_index(Pos const& p) const { return direct_.index().king_index(p); }
        // f(i, held) for the indices i of a slice in [lo, hi), in order, with White to move
        template<class F>
        void for_each_held(std::uint64_t slice, std::uint64_t lo, std::uint64_t hi, F const& f) const
        {
                std::uint64_t const kings = direct_.index().kings();
                std::call_once(made_, [&] { make_held(); });
                if (held_.empty()) return for_each_position(slice, lo, hi, 0, [&](std::uint64_t i, Pos const& p) { f(i, i - i % kings + held_king_index(p)); });
                for (std::uint64_t first = lo - lo % kings; first < hi; first += kings)
                        for (std::uint64_t i = std::max(lo, first); i < std::min(hi, first + kings); ++i) f(i, first + held_[i - first]);
        }
        Slot slot(Pos const& p) const
        {
                Slot const s = first(p);
                return { s.slice, s.index + king_index(p) };
        }

        // f(i, p) for the positions p of the indices i of a slice in [lo, hi), in order, with side stm to move
        template<class F>
        void for_each_position(std::uint64_t slice, std::uint64_t lo, std::uint64_t hi, int stm, F const& f) const
        {
                bool const direct = stm == 1;
                BlackToMove const& side = direct ? direct_ : turned_;
                std::uint64_t const at = direct ? slice : mirrored(slice);
                side.index().for_each_position(lo, hi, 1, [&](std::uint64_t u) { return side.men(at, u); },
                                               [&](std::uint64_t i, Pos const& p) { if (direct) f(i, p); else f(i, mirror(p)); });
        }
};

// What is solved and compressed at a time: a whole material, or a slice of it, with its own index
struct Part {
        MatIndex const* mi;
        bool one = false;                                       // White to move only: Black to move has the mirror images
        Slices const* slices = nullptr;                         // none: the whole
        std::uint64_t slice = 0;

        Material material() const { return mi->c; }
        int sides() const { return one ? 1 : 2; }
        std::uint64_t size() const { return slices ? slices->size(slice) : mi->size; }
        std::uint64_t index(Pos const& p) const { return slices ? slices->slot(p).index : mi->index(p); }
        template<class F>
        void for_each_position(std::uint64_t lo, std::uint64_t hi, int stm, F const& f) const
        {
                if (slices) slices->for_each_position(slice, lo, hi, stm, f);
                else mi->for_each_position(lo, hi, stm, f);
        }

        // where the value of p is in memory: of a slice the held index; one: p has White to move
        std::uint64_t cell(Pos const& p) const { return slices ? slices->first(p).index + slices->held_king_index(p) : mi->index(p); }
        // of a slice: f(i, q) for the local indices q in [lo, hi) of a group of one configuration, i the cell of that position with
        // side to move (Black to move, one: of its mirror image)
        template<class F>
        void for_each_cell(Group const& g, int side, std::uint64_t lo, std::uint64_t hi, F const& f) const
        {
                std::uint64_t const first = slices->first(g.pos(lo, side)).index;        // the same for the mirror image
                if (one && side == 1) g.for_each_position(lo, hi, side, [&](std::uint64_t q, Pos const& p) { f(first + slices->held_king_index(mirror(p)), q); });
                else for (std::uint64_t q = lo; q < hi; ++q) f(first + q, q);
        }
};

// How many buckets: the fewest, a power of two per colour or every placement of its men, whose slices hold at most `most`
// positions on average. {1, 1}: not worth cutting, or it cannot be
inline std::pair<std::uint64_t, std::uint64_t> buckets(MatIndex const& mi, std::uint64_t most)
{
        if (!HAS_MIRROR) return { 1, 1 };
        for (std::uint64_t n = 1;; n *= 2) {
                std::pair const b{ std::min(n, mi.swm), std::min(n, mi.sbm) };
                if (mi.size / (b.first * b.second) <= most || n >= std::max(mi.swm, mi.sbm)) return b;
        }
}

// the same from the number of slices, as a file tells it; {0, 0}: there are none with that many
inline std::pair<std::uint64_t, std::uint64_t> buckets_of(MatIndex const& mi, std::uint64_t number)
{
        for (std::uint64_t n = 1;; n *= 2) {
                std::pair const b{ std::min(n, mi.swm), std::min(n, mi.sbm) };
                if (b.first * b.second == number) return b;
                if (n >= std::max(mi.swm, mi.sbm)) return { 0, 0 };
        }
}

}       // namespace slices
