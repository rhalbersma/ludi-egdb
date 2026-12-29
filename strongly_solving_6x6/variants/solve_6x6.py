#!/usr/bin/env python3
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""The start position of ten draughts games on the 6x6 board, and of their giveaways: builds solve_6x6.cpp for every
game, its databases up to PIECES pieces, and prints the values. variants_6x6.txt is its output.

usage: solve_6x6.py WORK [--pieces 4] [--jobs 3] [--cxx g++] -- FLAGS...

WORK takes the programs and the databases; FLAGS are the compiler's, with the include paths of Ludi-dctl, ludi-geom,
ludi-tree, the xstd libraries and Boost. The columns: the game; its value for White, who moves first, W or L with the
plies to the end, D a draw; the nodes of the search for a win of White, and of Black; the same three of the giveaway.
"""

import argparse
import itertools
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
GAMES = ['international', 'killer', 'frisian', 'pool', 'russian', 'thai', 'czech', 'spanish', 'italian', 'checkers']
GIVEAWAY = {'international': 'giveaway', 'checkers': 'suicide'}         # Ludi-dctl's names; the others: solve_6x6.cpp's


def materials(pieces):
    """(white pieces, black pieces, white men, black men), what each needs before it"""
    for n in range(2, pieces + 1):
        for men in range(n + 1):
            for w, wm in itertools.product(range(1, n), range(men + 1)):
                if wm <= w and men - wm <= n - w:
                    yield w, n - w, wm, men - wm


def solve(args, variant):
    exe, store = args.work / variant, args.work / f'{variant}.store'
    subprocess.run([args.cxx, '-std=c++23', '-O2', '-march=native', '-DNDEBUG', f'-DEGDB_VARIANT={variant}', '-DEGDB_WIDTH=6',
                    '-DEGDB_HEIGHT=6', *args.flags, str(HERE / 'solve_6x6.cpp'), '-o', str(exe), '-lzstd', '-ltbb'], check=True)
    store.mkdir(exist_ok=True)
    for m in materials(args.pieces):
        r = subprocess.run([exe, 'build', store, *map(str, m), 'dtm', 'threads=1'], capture_output=True, text=True,
                           env={**os.environ, 'EGDB_DEP': '1'})
        if r.returncode and 'mirror' not in r.stderr:           # the mirror image of a material is not built
            raise RuntimeError(f'{variant} {m}: {r.stderr}')
    return subprocess.run([exe, 'solve', store, str(args.pieces)], check=True, capture_output=True, text=True).stdout.split()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('work', type=Path)
    ap.add_argument('--pieces', type=int, default=4)
    ap.add_argument('--jobs', type=int, default=3)
    ap.add_argument('--cxx', default='g++')
    ap.add_argument('flags', nargs='*')
    args = ap.parse_args()
    args.work = args.work.resolve()
    args.work.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        values = list(pool.map(lambda v: solve(args, v), [v for g in GAMES for v in (g, GIVEAWAY.get(g, f'g_{g[:3]}'))]))
    for g, normal, giveaway in zip(GAMES, values[::2], values[1::2]):
        print(g, *normal, *giveaway)


if __name__ == '__main__':
    main()
