# 8×8 Frisian draughts is a draw

Frisian draughts on the 8×8 board, twelve men per side, White to move first, with the official rules: a king makes at most
3 moves in a row while its side has a man, and two kings win against one within 7 moves or not at all. The start position is
a **draw**, weakly solved. 22-17, 23-18, 23-19 and 24-20 hold the draw; 21-17, 24-19 and 22-18 lose to 9-13.

Two other games from the same position have a winner: White wins **suicide** (`frisian | goals::misere`), with 21-17 or 23-18, and
Black wins **breakthrough** (`frisian | goals::first_king`).

* [`solve.cpp`](solve.cpp): the search and the check of its answer
* [`results.txt`](results.txt): the value of each first move, with the size of its check
* [`site.py`](site.py): the page of the companion site

## Again

The builder and the search are compiled alike, for `frisian` on 8×8 (see [`tbgen/README.md`](../tbgen/README.md)). Build the
45 materials of 2 to 5 pieces in a store `STORE` first, by `build STORE ... dtm`; that takes about 5 minutes on 4 cores and 140 MB.

    solve STORE 5 1 8000 4 7200 "B:W17,21,23,24,25,26,27,28,29,30,31,32:B1,2,3,4,5,6,7,8,9,10,11,12" ...
    solve STORE 5 0 8000 4 21600

The first line asks whether Black wins after a first move of White, here 22-17; more positions can follow and share the hash
table (8,000 MiB). The second one asks whether White wins from the start position. An answer ends in `PROVEN`, after the walk of
the whole proof, or in `HELD`, after the closed set of positions in which the attacker never wins.

The two other games are asked in the same way, with the builder and the search compiled for them:

    solve STORE 5 0 3000 3 1800      # suicide: White wins, 3 minutes
    solve STORE 8 1 5000 3 5400      # breakthrough: Black wins, 7 minutes, with the 16 materials of men up to 8 pieces
