#!/usr/bin/env python3
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""The breakthrough of ten draughts games on the 6x6 board, strongly solved: the first side to get a king wins, so only men
count, and all positions with up to 6 men per side fit in databases that take seconds to build. Builds breakthrough_6x6.cpp for
every game, then its databases, and prints the start position's value. breakthrough_6x6.txt is its output.

usage: breakthrough_6x6.py WORK [--jobs 3] [--cxx g++] [--check] -- FLAGS...

WORK takes the programs and the databases; FLAGS are the compiler's, with the include paths of Ludi-dctl, ludi-geom,
ludi-tree, the xstd libraries and Boost; --check compares every value once more with those of its moves. The columns: the game;
its value for White, who moves first, W or L with the plies to the end; the first moves with that value.
"""

import argparse
import os
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
GAMES = ['international', 'killer', 'frisian', 'pool', 'russian', 'thai', 'czech', 'spanish', 'italian', 'checkers']
START = 'W:W13,14,15,16,17,18:B1,2,3,4,5,6'
MEN = 6


def men(fen):
    return set(re.search(r':W([\d,]+)', fen).group(1).split(','))


def solve(args, game):
    exe, store = args.work / f'breakthrough_{game}', args.work / f'breakthrough_{game}.store'
    subprocess.run([args.cxx, '-std=c++23', '-O2', '-march=native', '-DNDEBUG', f'-DEGDB_VARIANT=b_{game[:3]}', '-DEGDB_WIDTH=6',
                    '-DEGDB_HEIGHT=6', *args.flags, str(HERE / 'breakthrough_6x6.cpp'), '-o', str(exe), '-lzstd', '-ltbb'], check=True)
    store.mkdir(exist_ok=True)
    for n in range(2, 2 * MEN + 1):
        for w in range(max(1, n - MEN), min(MEN, n - 1) + 1):
            r = subprocess.run([exe, 'build', store, *map(str, (w, n - w, w, n - w)), 'dtm', 'threads=1'], capture_output=True, text=True,
                               env={**os.environ, 'EGDB_DEP': '1'})
            if r.returncode and 'mirror' not in r.stderr:       # the mirror image of a material is not built
                raise RuntimeError(f'{game} {w}-{n - w}: {r.stderr}')
    if args.check:
        subprocess.run([exe, 'checkall', store, str(2 * MEN), 'dtm'], check=True, stdout=subprocess.DEVNULL)
    first, *moves = subprocess.run([exe, 'probe', store, START], check=True, capture_output=True, text=True).stdout.splitlines()
    value = lambda line: re.search(r'(win|loss) in (\d+) plies', line).groups()
    best = [f'{min(men(START) - men(m))}-{min(men(m) - men(START))}' for m in moves if value(m) == value(first)]
    return f'{game} {value(first)[0][0].upper()}{value(first)[1]} {",".join(best)}'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('work', type=Path)
    ap.add_argument('--jobs', type=int, default=3)
    ap.add_argument('--cxx', default='g++')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('flags', nargs='*')
    args = ap.parse_args()
    args.work = args.work.resolve()
    args.work.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        for line in pool.map(lambda game: solve(args, game), GAMES):
            print(line, flush=True)


if __name__ == '__main__':
    main()
