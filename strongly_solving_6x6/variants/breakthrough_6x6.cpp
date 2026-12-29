//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// tbgen (tbgen/tbgen.cpp) for the breakthrough of a draughts game, in which the first side to get a king wins: the names
// that Ludi-dctl does not have, for -DEGDB_VARIANT. See breakthrough_6x6.py, which builds and runs them all.

#include <ludi/dctl.hpp> // goals, variants

namespace ludi::dctl::variants {
inline constexpr auto b_int = international | goals::first_king;
inline constexpr auto b_kil = killer | goals::first_king;
inline constexpr auto b_fri = frisian | goals::first_king;
inline constexpr auto b_poo = pool | goals::first_king;
inline constexpr auto b_rus = russian | goals::first_king;
inline constexpr auto b_tha = thai | goals::first_king;
inline constexpr auto b_cze = czech | goals::first_king;
inline constexpr auto b_spa = spanish | goals::first_king;
inline constexpr auto b_ita = italian | goals::first_king;
inline constexpr auto b_che = checkers | goals::first_king;
} // namespace ludi::dctl::variants

#include "../../tbgen/tbgen.cpp"
