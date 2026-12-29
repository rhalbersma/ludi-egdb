//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#ifndef EGDB_OLD_GROUP_MOVES_HPP
#define EGDB_OLD_GROUP_MOVES_HPP

// The moves inside a group by the earlier programs' move generator, for thompson86.

#include "materials_6x6.hpp"
#include "old_moves.hpp"

static_assert(MAX_STREAK == 0, "the earlier move generator does not count the moves of a king: -DEGDB_MAX_STREAK=0 builds the game without that rule");

// the positions of the group from which a move inside the group leads to q (at local index gq), by their local index:
// king unmoves from the ray attacks on padded bitboards (a king on t came from a square it reaches over empty squares;
// one square with short kings: English checkers, egdb_6x6's LONG_KINGS), their indices by the index update; and in a
// wave man unmoves (men move one square forward in both games), by the full index. Captures and promotions leave the
// group, so their rules never enter here
template<class F>
void for_each_inside_predecessor(Group const& g, Pos const& q, std::uint64_t gq, F&& f)
{
        int const mover = 1 - q.stm;
        pboard const empty = PLAYABLE - to_pad(q.occ());
        for (auto const t : q.k[mover]) {
                int const tp = PAD_OF[t];
                for (int d = 0; d < 4; ++d) {
                        pboard reach;
                        if constexpr (LONG_KINGS) { int b; reach = king_reach(tp, d, empty, b); }
                        else {
                                int const fr = tp + STEP[d];
                                if (fr >= 0 && fr < PAD_SIZE && empty.contains(std::size_t(fr))) reach.insert(std::size_t(fr));
                        }
                        for (auto const fr : reach) f(g.king_moved_to(q, gq, mover, int(t), DENSE_OF[fr], mover));
                }
        }
        if (!men_inside()) return;
        for (auto const t : q.m[mover])
                for (int d = mover == 0 ? 2 : 0; d < (mover == 0 ? 4 : 2); ++d) {     // a man came from behind
                        auto const& ray = rays[std::size_t(t)][std::size_t(d)];
                        if (ray.empty() || q.occ().contains(std::size_t(ray[0]))) continue;
                        Pos pr = q;
                        pr.m[mover].erase(t);
                        pr.m[mover].insert(std::size_t(ray[0]));
                        pr.stm = mover;
                        f(g.index(pr));
                }
}

template<class F>
void for_each_inside_predecessor(Group const& g, Pos const& q, F&& f) { for_each_inside_predecessor(g, q, g.index(q), f); }

// the moves inside the group, their successors by local index: a king move by the index update, a man move (inside only
// in a wave) by the full index
bool inside_ref(MoveRef const& m)
{
        if (m.capture() || m.promotes) return false;
        return m.king || men_inside();
}

std::uint64_t successor_index(Group const& g, Pos const& p, std::uint64_t gp, MoveRef const& m)
{
        if (m.king) return g.king_moved_to(p, gp, p.stm, m.from_sq(), m.to_sq(), 1 - p.stm);
        return g.index(apply(p, m));
}

#endif // EGDB_OLD_GROUP_MOVES_HPP
