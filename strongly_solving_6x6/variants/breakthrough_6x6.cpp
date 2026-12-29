//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// tbgen (tbgen/tbgen.cpp) for the breakthrough of a draughts game, in which the first side to get a king wins: the names
// that Ludi-dctl does not have, for -DEGDB_VARIANT, short for the tag in the header of a database. See breakthrough_6x6.py, which builds and runs them all.

#include <ludi/dctl.hpp> // goals, variants

namespace ludi::dctl::variants {
inline constexpr auto in = international | goals::first_king;
inline constexpr auto ki = killer | goals::first_king;
inline constexpr auto fr = frisian | goals::first_king;
inline constexpr auto po = pool | goals::first_king;
inline constexpr auto ru = russian | goals::first_king;
inline constexpr auto th = thai | goals::first_king;
inline constexpr auto cz = czech | goals::first_king;
inline constexpr auto sp = spanish | goals::first_king;
inline constexpr auto it = italian | goals::first_king;
inline constexpr auto ch = checkers | goals::first_king;
} // namespace ludi::dctl::variants

#include "../../tbgen/tbgen.cpp"
