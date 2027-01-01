# tbgen: endgame databases for draughts and checkers, by the method of Syzygy

`tbgen.cpp` builds endgame databases by the method of Ronald de Man's `rtbgen`: its passes follow his and share their
vocabulary, but none of his code is used. (`rtbgen` is the generator of the Syzygy tablebases for chess, whose `r`
names its variant, regular chess, as `a` names atomic and `s` suicide.) The moves are Ludi-dctl's. Here the binaries are named as GCC names its
cross compilers, `<rules>[-<objective>]-<board>-tbgen`. The rules, the objective (standard, or **giveaway**: no moves
wins, or **breakthrough**: the first promotion wins) and the board are those of a variant of Ludi-dctl, any of them by
its name: `-DEGDB_VARIANT=killer` (default `international`; `suicide` is the giveaway of `checkers`, `kingscourt` its
breakthrough). Another board (bitboards in blocks of 64 squares) with `-DEGDB_WIDTH`, `-DEGDB_HEIGHT`, `-DEGDB_PARITY`
(a1 dark or light) and `-DEGDB_LAKE=h8,j10` (removed squares), or a `ludi::dctl::board` with `-DEGDB_BOARD`. CMake builds the 6×6 arsenal (both rules ×
the three objectives, e.g. `international-6x6-tbgen`, `checkers-giveaway-6x6-tbgen`) and `checkers-8x8-tbgen`,
`international-10x10-tbgen`, `checkers-8x8-p0-tbgen`, `international-10x10-j10-tbgen`, `international-6x5-tbgen`,
`international-12x12-tbgen` (`-DEGDB_TOOLCHAINS=` picks some). Where the board has no colour mirror (an odd width with
an even height, or a lake that is not symmetric), every material is built in both colours. Below, `tbgen` stands for
either. The method is adapted to draughts as laid out in the design notes,
[`literature/egdb_primitives.md`](../literature/egdb_primitives.md). It shares its metrics, materials, index, groups
and unmoves with [`thompson86`](../thompson86/) (`src/materials_6x6.hpp`); what differs is the sidedness and the
passes.

| | `thompson86` | `tbgen` |
|---|---|---|
| sides | one, half results: White-to-move wins (`dmW-wtm`), Black-to-move losses (`dmL-btm`) | two, full results: both sides to move, wins, draws and losses (`dtm-wtm`, `dtm-btm`) |
| materials (≤ 6 pieces) | 155: every material and its colour mirror | 82: one of each mirror pair, the other looked up as its mirror image |
| per round | bit planes: the new wins and losses as frontiers | the same frontiers (default), or as `rtbgen` full scans of the byte array for the values of the previous ply (`rounds=scan`) |
| losses | candidates checked forward (1996 style: masked late) | `rtbgen`'s `check_loss` on every predecessor of a new win |
| outcomes, a by-product | half: `isW-wtm`, `isL-btm`, one bit per position | full: `wdl-wtm`, `wdl-btm`, two bits per position |

## The pipeline: tbgen, then tbver (layout A)

As Ronald's `rtbgen` and `rtbver`, two programs; the Snakefile runs both in one run, two jobs per material, `gen_<m>`
and `ver_<m>`, interleaved: a material's ver is scheduled as soon as its probe files exist, next to the other gens.

* **`tbgen`** (`<toolchain>-tbgen`) builds one material per call, in the order of captures and promotions. It solves
  the material in memory, reading the materials its moves lead into from their **dependency files**, compressed and mapped,
  nothing unpacked: one read per move, for the depth tells a win, a draw or a loss too. At the end it writes, from the values still in memory, its own dependency file
  and then its two **probe files**, which the search reads: the grammars side by side where the memory claim has room for three, else one at a time. The `.dtm` gets one side to move
  only, the one whose table is the smaller in the dependency file; the `.wdl` has both. No checks inside.
* **`tbver`** (`<toolchain>-tbver`, built from the same source with `-DEGDB_TBVER=1`) verifies one material in two
  steps. First its dependency file: every position of both sides, the capture positions too, against its moves, read from
  the dependency files of the materials it leads into and from its own. A table of distances that agrees with every move is
  the table: a draw stored as a win, or a win one ply too long, contradicts some position's moves. Then the probe
  files against the dependency file, at every position without a capture: the `.dtm` holds its depth (of the side it has) and the `.wdl` its
  outcome. That is a comparison, no moves: the search resolves a capture position through its captures, into smaller
  materials whose probe files equal their dependency files in the same way, so by induction it finds the dependency file's value.
* **A gen builds only on verified files**: it waits for the vers of the materials its moves lead into. A dependency file is
  intermediate: the Snakefile (Snakemake `temp`) removes it once the material's own ver and the gens and vers of every
  material that reads it are done (`--notemp` keeps them). Of a dtz, dtc, wdl or wdlk the program `tbgen` writes and
  reads none unless `EGDB_DEP=1` (the Snakefile's `dep=1` sets it): a move out of a material then needs only an outcome, which the
  final `.wdl` gives, a capture position's as the best of its captures. That writes about half as many bytes and takes no longer, as long as the
  files it looks in fit in memory. `dep=0` (or `EGDB_DEP=0` for the programs) gives the
  earlier pipeline: the gens read the `.dtm` files, resolving a capture position through its captures, recursively,
  and ver rebuilds the material from its `.dtm` file; `ver=0` skips ver, only with `dep=0`.
* Measured on `10-05-05-00-05` and `11-05-06-00-06` (3 threads): gen + ver 40 s and 53 s with the `.dtm` files,
  12 s and 13 s with the dependency files (pass 0 11 to 16 times faster, ver about 10 times); a fresh 4v4 store (105
  materials) through the Snakefile gives probe files equal byte for byte to those of the earlier pipeline. A store
  built without dependency files gets them from its probe files with `<toolchain>-tbgen dep <dir> wp bp wm bm` (slow: it resolves every
  capture position through its captures).
* **Stop and resume**: Ctrl-C (or SIGTERM to the process group) stops a run within moments, and the same command goes on
  from there, also with other cores or memory. A gen that solves its material whole in memory first saves its state,
  the cells and where pass 0 or the sweeps are, compressed and with checksums, in `checkpoint/<name>.ckpt`; its next
  job goes on from it and removes it at the end. The other jobs begin again. A long gen saves its state every
  `checkpoint=60` minutes too, against a power cut (`checkpoint=0`: on a stop only). A damaged checkpoint is refused,
  and the material built from the start. Snakemake's settings for this are in `tbgen/profiles/default`.
* **A finished material has no jobs**: once its ver has passed, its probe files are inputs like any source file, so a finished store has
  nothing to do whichever pipeline built it. A material still to build that leads into it (a store taken to more
  pieces) gets its dependency file back from rule `dep_<m>`, the `dep` command above, run only then and removed again once
  read.

A store is `<data>/<rules>/<board>` (e.g. `data/international/6x6`), flat:

| path | contents |
|---|---|
| `dtm/<name>.dtm` | the dtm of each side to move: the result |
| `wdl/<name>.wdl` | the outcome of each side to move, from the same values |
| `dep/<name>.dep` | intermediate: the depth index of every position of both sides to move, the capture positions and the draws (0) too, one table per side in the format of the probe files; removed once every job that reads it is done |
| `log/gen/<name>.log` | the gen job's log, and its `<name>.stats` (by default; the build option `nostats`, Snakemake's `stats=0`: none; for a store built without them, `<toolchain>-tbgen stats <dir> wp bp wm bm` writes the same file from the probe files): positions per number of plies, and the longest win and loss with a position. A line per pass: pass 0 per side to move (the exits), then a sweep per ply with the depths it decides (`4/5`: the side to move's losses in 4 plies, the other side's wins in 5), only the sweeps that have work; the `done` line with the number of passes and the deepest value; a line per sub-table written (dependency file, `.dtm`, `.wdl`, each White then Black to move; its bytes, bits per position and positions per byte, the capture positions counted) and one for the files |
| `log/ver/<name>.log`, `<name>.ok` | the ver job's log, and its marker once the probe files passed |

A material is named `<np>-<wp>-<bp>-<wm>-<bm>` (pieces, white pieces, black pieces, white men, black men, two digits
each), e.g. `dtm/12-06-06-03-03.dtm`. The dependency files are the files between the jobs: a gen needs the dependency files of the
materials its moves lead into and their vers' `.ok` markers; a ver needs its material's `.dtm`, `.wdl` and dependency file
and the same inputs. Nothing else is written.

**The probe files.** Both are in the file format of [`syzygy_layouts`](../syzygy_layouts/): a RePair grammar over 4 KiB pages,
12-bit symbols, Huffman codes on the pages of the `.dtm` and fixed 12-bit codes, which are read faster, on those of the `.wdl` and the dependency file, one sub-table
per side to move (one for a material that is its own colour mirror).

| file | value per position |
|---|---|
| `.dtm` | half the plies, rounded down (a draw: any value, the `.wdl` says so). A win always takes an odd number of plies and a loss an even number, so the outcome in the `.wdl`, which is read first, gives the other half |
| `.wdl` | the outcome (0 draw, 1 loss, 2 win) |

Within a sub-table the men come before the kings, and the pieces of the side to move last of each: White to move has
black men, white men, black kings, white kings, the last changing fastest, and Black to move the colours swapped. The
solver's tables and the dependency files have the same order.

The positions where the side to move has a capture are left out (don't-cares, filled with the more common of the values next to them, so
that runs extend), and in the `.dtm` the draws and the sub-table of one side to move. The lookup: a position whose side
to move has a capture is the best of its captures, into smaller materials, recursively; any other is a read of the
`.wdl`, and if it is not a draw one of the `.dtm`; a position of the side the `.dtm` lacks is found from its moves, which
lead to the side it has. (`tbgen drop <dir> wp bp wm bm` drops the larger side of a `.dtm` with both, as `dep=0` writes it.) The grammar is built in memory from
the values in memory (`src/repair_vf.hpp`, `pair_wide`), each sub-table on all the job's threads: the
positions in a byte each while the symbols fit in one (in place in 16 bits beyond), cut into a part per thread at
places no chosen pair crosses, the pair counts kept up to date by what each pass changes, and the pairs in buckets by
the binary order of their count, so that a pass chooses its batch from the two highest. The grammar is that of the
single-threaded `compress_wide_source` symbol for symbol, so the files are byte-identical whatever the threads
(`EGDB_REPAIR=ref` builds them with `compress_wide_source` instead). `tbgen reencode <dir> <out> wp bp wm bm` writes a
finished material's `.dtm` and `.wdl` again from its `.dtm` into `<out>`, to compare. At 6 v 6 (`10-04-06-01-01`, 4
sub-tables of 154 million positions): 22 s on 10 threads, 49.5 s on one, against 1 min 47 s for `compress_wide_source`;
the largest material, `12-06-06-02-03` (2.0 billion positions a side), 2 min 43 s and 11.6 GB.

Integrity: a CRC32C of the front part (directory, grammar, index) and of every page, checked as a page is decoded;
the 32 spare bytes of the header hold the tag `<rules> <board> <metric>` (e.g. `international 6x6 wdl`; the metric of a `.dtm` is `dt2`, for `dtm` were the files with the whole depth), and every
reader refuses a file with another tag; after the last page (written whole) come 8 bytes, the XXH64 (seed 0,
Boost.Hash2, computed page by page) of every byte before them, the same as `xxhsum -H64` of the file without its last
8 bytes.

**In slices.** `slice=N` builds a material of more than N positions a side in slices of about N (`src/slices.hpp`): the
placements of White's and of Black's men are cut into buckets, and each pair of buckets is solved, compressed and written
before the next. A file then has a sub-table per slice, and its front part comes after the data (`syzygy_layouts/package.hpp`);
its XXH64 covers the header last, since the header is known last. The values are those of a build without slices. A solved
slice stays in memory, compressed, while a later one can ask for it, and goes to a scratch file (in `EGDB_SCRATCH`, else the
store) when `mem=` or the machine leaves no room.

A material that is its own colour mirror (the same men and the same kings on both sides, e.g. `12-06-06-03-03`) has one
sub-table per file, White to move: with Black to move a position is its mirror image with White to move, and every
reader mirrors it first. Its build uses one table for both sides (the material solved whole). By `tempi` or
`configuration` its groups come in twins: a group's Black-to-move positions are the mirror images of the White-to-move
positions of the group with the two tempi swapped (by configuration, the men mirrored too), so solving one solves both
and the twin is skipped (`pair_twins`). `EGDB_TWO_SIDED` in the environment keeps both sides.

**Index order is build order.** A material's index is its men index times the king placements plus the king index;
the men index ranks the white men (colex), then the black men among the free squares counted down from the end of
the white men's block. A white man moves to a lower square (a lower rank, an earlier block) and a black man to a higher
one (a higher colex rank, a lower index in the block), so every man move lowers the men index. By `configuration` the
groups are the configurations in index order: the group files are the material's own tables in slot order, a lookup
reads its slot, and a twin is copied into its place when its turn comes. This needs the squares numbered row by row
from White's promotion row (a `static_assert` at `MatIndex`), whatever the move generator's padded embedding.

## dtz and the K-move rule

`tbgen build <dir> wp bp wm bm dtz` (Snakefile: `metric=dtz`) builds the distance to a capture or a man move, the moves that
end the count of a draw rule: as in chess, a game is drawn after K moves by each side, 2K plies, by kings without a capture,
unless the side to move has no moves then. K is the variant's in Ludi-dctl (half its
`max_reversible_moves`: 25 for international draughts, 40 for checkers, 0 for none), so their files are wdl25 and dtz25, and wdl40
and dtz40; `EGDB_K` sets another, to test the rule on small boards. As in Syzygy there are five outcomes, with the plies
counted from 0:

| outcome | meaning | in the `.wdlk` |
|---|---|---|
| +2 | a win in at most 2K plies | 4 |
| +1 | a cursed win: in more than 2K plies, a draw under the rule | 3 |
| 0 | a draw | 2 |
| -1 | a blessed loss: in more than 2K plies, a draw under the rule | 1 |
| -2 | a loss in at most 2K plies | 0 |

* A move that ends the count takes 1 ply, or 2K + 1 if it leads to a cursed win or a blessed loss. Every value has its exact
  plies, the cursed and the blessed too.
* With n plies already counted, a win or a loss is real if n plus its plies is at most 2K.
* Ply for ply the rule makes no win shorter, and it leaves alone who wins if a cursed win counts as a win. With 2K beyond the
  deepest value the files hold the same values as without the rule.

The files are `dtz/<name>.dtz`, `wdlk/<name>.wdlk` and the dependency file `depk/<name>.depk`, and the logs are in `log/gen-dtz` and
`log/ver-dtz`, so a dtm and a dtz store can share a directory. The `.dtz` holds the plies, and of a cursed win or a blessed loss
those beyond 2K + 1; otherwise it is made as the `.dtm`. The `.depk` holds only the outcome of every position, the capture positions too:
every move out of a material ends the count, so a dtzK build needs of the others their wdlK, and no depths. Its ver takes the depths
from the `.dtz`: it checks them against their moves, and the outcomes of all three files against them. The tag has K (`checkers 6x6 dtz40`), and a file of another K is refused.
The commands that take a store (`probe`, `check`, `serve`, `stats`, `dep`, `drop`, `reencode`, and the programs tbver and tbprobe)
take `dtz` as their last argument.

A material is solved one total tempo at a time, with only king moves inside, by the same engine as the dtm: a byte is one ply, not
two, as wins and losses can both take any number, and a window has 125 plies. Only a material whose configurations all have the same
total tempo (such as one of kings) has checkpoints; a dtz build of another begins again after a stop.

## dtc

`tbgen build <dir> wp bp wm bm dtc` (Snakefile: `metric=dtc`) builds the distance to a capture or a promotion, for rules that
count from those (article 8.5 of the Russian and Brazilian rules) and to compare with lists of such distances. The files are
`dtc/<name>.dtc`, `wdlc/<name>.wdlc` and the dependency file `depc/<name>.depc`, and the logs are in `log/gen-dtc` and `log/ver-dtc`; `dtc`
is the last argument of the other commands, as `dtz` is. From the other materials it needs the outcomes only, as a dtz does. Inside,
a man move counts a ply, so a material is solved as a whole, as a dtm is, and has checkpoints. There is no K-move rule in it.

## The 7 moves of Frisian draughts

In Frisian draughts two kings have to win against one within 7 moves of each side, 14 plies. That is a limit on one ending, not on
a kind of move, so it holds in all three metrics, `dtm` too, and it changes who wins in larger endings, which have no limit of
their own. The builder reads it from the variant in Ludi-dctl (`draws.endgames`), and `EGDB_K=0` turns it off.

* In two kings against one the last real win of the side to move is in 13 plies, its 7th move, and its last real loss in 14. A
  later one is a cursed win or a blessed loss. So is a win whose last capture comes on the 8th move, after a king given up on the
  7th: a `dtc` or `dtz` of 14 plies for the side to move.
* In every other material the cursed wins and blessed losses come only from the materials it leads to. A win is cursed if there is
  no real one, and a loss is blessed if a move avoids the real ones. Its own values are real, in any number of plies.
* The outcomes in the `.wdl` files are the five of the table above, in every metric, and a dependency file has them too.
* The values have their exact plies, and those of the cursed and the blessed count from 1,000 on, beyond every real one (a build
  whose real values come near that stops with an error). So on the line of values a cursed win lies between the draws and the real wins, the
  order is that of what a side prefers, and the engine, its windows and its waiting lists need nothing else.
* The commands show the plies without the 1,000, as `cursed win in 19 plies`; `serve` gives such a position as a draw. The
  `.stats` file counts the cursed wins under `wins` and the blessed losses under `losses`, and lists them on lines of their own.
* The tag names both rules of the king as F(K,R), 7 moves to win and 3 in a row for the same king (below): `frisian 10x10 dt3 F(7,3)`.
  Files of other rules are refused.

## The 3 moves in a row of a king in Frisian draughts

A player with kings and men may move the same king at most 3 times in a row, until a capture, also by that king, or a move of
another piece (article 17). The moves that are left belong to the position, so they are in the index. A player with n kings
and at least a man has 1 + 3n states per placement of the pieces: nothing counted, or one of the kings after 1, 2 or 3 moves in a row. Any
other player has one. King and man against king and man has 4 x 4 states per placement: 71,650,560 positions per side to move.

* The states are the last digits of the index, those of the side to move after the other's. The limit is the variant's in Ludi-dctl
  (`rules.max_same_king_move`); `-DEGDB_MAX_STREAK=R` builds the program for another one, 0 for none. A game without the rule has no such digits, and its files are
  what they were.
* The moves with their counts come from Ludi-dctl. A move back has several positions before it: after the 2nd or 3rd move in a row
  of a king the count one lower, after its 1st nothing counted or any other king after any number of moves, and after a man
  move every state. The sweeps go by depth, so the states need no order of their own.
* In a FEN `K46^2` is a king that has just moved twice in a row, as in Ludi-dctl.

On 10x10 king and man against king and man is won for the side to move in 38,543,192 positions, lost in 6,590,739 and drawn in
26,516,629, as an independent database has it. The draws include 373,407 cursed wins and 127,458 blessed losses. The ending of H. Walinga's book,
`W:WK46,28:BK43`, is a draw. By K moves to win for two kings against one and R in a row for a king (C: cursed win, in plies):

| K | R = 1 to 5 | R = 6 and more |
|---|---|---|
| 7 and more | D | W39 |
| 6 | D | W41 |
| 1 to 5 | D | C39 |

**The pieces of a run.** `12` names every material of at most 12 pieces, `6v6` every material of at most 6 pieces
against at most 6: `tbgen plan 6v6 dtm`, `pieces=6v6` for the Snakefile. A game that starts with 6 men a side never
leaves 6v6: 378 materials and 63,836,439,921 positions, against 833 materials for `12`. `plan` lists the jobs with
their positions and memory, and how many materials each reads and is read by.

These are **full results** (win, draw and loss), where `thompson86` stores **half results** (`dmW`, `dmL`, `isW`,
`isL`).

The value for the side to move, in the build: 0 a draw, 2n a win in n plies, 2n + 1 a loss in n plies (n = 0: no
move), 16 bits; in memory one signed byte per position and side (`src/value_window.hpp`). Exact plies in every metric. The three metrics are those of `thompson86`:

| metric | the count ends at |
|---|---|
| `dtm` | the end of the game |
| `dtc` | the end, or a capture or promotion |
| `dtz` | the end, or a capture or man move |

## Passes

Captures and promotions (and in dtz man moves, which end the count) are looked up forward in pass 0, in the probe files
of finished materials: no uncaptures. At the default granularity a dtm or dtc material is one group, with king moves and man moves
inside; a dtz material is solved one total tempo at a time (as `thompson86`'s 1996 style), with only king moves inside.

* **pass 0**: every position looks up its moves out of the group. Without a move inside it is decided at once
  (captures are compulsory); otherwise it keeps its fastest win and its slowest loss through an exit (no loss if an
  exit draws or wins).
* **round n, losses in n**: every win in n − 1 unmoves to its predecessors, and each
  undecided predecessor whose exits lose by n is checked forward (`check_loss`): lost iff every move inside leads to a
  win in fewer than n plies. Also every undecided position whose exits lose in exactly n.
* **round n, wins in n**: the undecided predecessors of the losses in n − 1 win in n, and so does every undecided
  position whose exit wins in n.

Two ways to find the wins and losses of the previous ply, with byte-identical files:

* **frontier** (default): bit planes of the wins and losses found in the previous round, and lists by level of the
  positions decided in pass 0 and of the exit seeds. A round visits only these.
* **scan** (`rounds=scan`), as `rtbgen`: every round scans the whole byte array twice, once for the wins and once for
  the losses of the previous ply.

The losses of a round read only the wins of earlier rounds, and the wins only the losses of earlier rounds, so each
half is one `std::for_each` over blocks of positions, `seq` or `par` (every writer writes the same value, through
relaxed `std::atomic_ref`, the frontier bits through `fetch_or`): the files are the same either way. Before the passes
a build opens every probe file it can reach and fills the index memo, so the parallel passes only read those maps. Positions
decided in pass 0 can have any depth; they are a frontier at their own level, and `check_loss` must not count a win
deeper than n − 1.

Disk, as rule 6: the group's arrays in RAM; finished materials read through read-only memory maps of their probe
files; each probe file written once, sequentially, under another name and then renamed.

## One loop, four metrics

WDL, DTZ, DTC and DTM are the same loop. They differ in what ends the count, and so in what pass 0 reads, in the order in
which the results are passed on, and in what a cell has to remember.

**Words.** A *group* is what is solved at once. A move *inside* stays in it; a move *out* leaves it (always for a capture or a
promotion). *Marking* is passing a result on to the predecessors by a move inside.

The loop:

1. **Pass 0**, forward, once per position: look up every move out. This decides the positions that have only moves out, finds
   the wins by a move out, and tells which positions have a move out that draws.
2. **Take a loss** that is due. Its predecessors have won.
3. **Take a win** that is due. Its undecided predecessors are candidates for a loss.
4. **Check a candidate**: it is lost if every move inside leads to a win of the opponent. Its moves out need no second look:
   pass 0 left it undecided, so they all lose.
5. **Repeat** until nothing is due. What is still undecided is a draw.

| | **WDL** | **DTZ** | **DTC** | **DTM** |
|---|---|---|---|---|
| The count ends at | there is none | a capture or a man move | a capture or a promotion | the end of the game |
| Moves inside the group | king moves and man moves | king moves | king moves and man moves | king moves and man moves |
| Group | a material | a total tempo of a material | a material | a material |
| Read from finished groups | the outcome | the outcome | the outcome | the outcome, and the depth if it counts |
| A move out to a loss in d | a win | a win in 1 | a win in 1 | a win in d + 1 |
| All moves out, the slowest to a win in d | a loss | a loss in 1 | a loss in 1 | a loss in d + 1 |
| When pass 0 finds results | all at once | ply 0 and 1 (and 2K + 1, below) | ply 0 and 1 | at any ply |
| Which result is due | any, in any order | those of the current ply | those of the current ply | those of the current ply |
| Can a win still improve? | no | no | no | yes: pass 0 finds a slow one, a move inside a faster one |
| A new loss is | a loss | one ply after its slowest win | one ply after its slowest win | one ply after its slowest win, inside or out |
| Parity of the plies | none | wins and losses take both | wins and losses take both | wins odd, losses even (giveaway: the other way round) |
| A sweep of one side acts on | what is new | plies p − 1 and p | plies p − 1 and p | the losses of one ply, the wins of one |
| A step of a cell's byte | none | 1 ply | 1 ply | 2 plies |
| A window of 125 depths | none | 125 plies | 125 plies | 250 plies |
| Bits per position in the table | 3 | 8 | 8 | 8 |
| Written | outcome | outcome and depth | outcome and depth | outcome and depth |
| Program | `wdl.hpp` | `solve_group_signed` | `solve_group_signed` | `solve_group_signed` |

**Why the order matters.** The first loss that reaches a position gives it its depth. If a loss in 9 were passed on before a loss
in 5, a win in 6 would be stored as a win in 10. Without depths a win is a win, whichever loss proved it, so WDL may use every
result as soon as it is there.

**Why DTM is the hard one.** Only there does a move out bring a depth along. So a win of pass 0 need not be the fastest (the
engine replaces it when a move inside does better), a result can lie beyond the window (it goes to a waiting list), and the
finished materials must be kept with their depths. For the other three their outcomes are enough.

### The K-move rule, and the 7 moves of Frisian

A cursed win (C) and a blessed loss (B) are draws under the rule. The order is L < B < D < C < W in every metric.

| | **WDLK** | **DTZK** | **DTM of Frisian** |
|---|---|---|---|
| Where C and B begin | in every group: after 2K plies | in every group: after 2K plies | in two kings against one: a win after 13 plies, a loss after 14 |
| A move out to a B, a C | C or B, due from ply 2K + 1 | in 2K + 1 plies | the depth it brings, which has the 1,000 already |
| Kept apart from W and L by | the ply at which it is found | the depth itself, more than 2K | 1,000 plies added to the depth |
| The order of the loop | by ply up to 2K, then any | by ply | by ply; the empty plies before 1,000 are skipped |

The number of plies is that of the sweep. WDLK needs no counter in a cell, but it does need the order of the plies up to 2K. In
Frisian only two kings against one has a limit, so a WDL build needs depths there and nowhere else.

### The three bits of WDL

WDL is the DTC stripped of its distances. In pass 0 its losses in 0 and in 1 become one loss, and its wins in 0 and in 1 one win.
What is left of the value line of the other metrics fits a signed number of three bits:

| value | meaning | its turn in a pass | in the bytes of the DTC |
|---|---|---|---|
| −4 | drawn, certain: every move is out, and the best of them draws | | −128 |
| −3 | lost | | a loss of an earlier ply |
| −2 | lost, new | its predecessors at −1, 0 and +1 become +2; it becomes −3 | a loss of this ply |
| −1 | candidate | lost if every move inside leads to a +2 or +3: −3, and its predecessors told at once; else 0 | −1 |
| 0 | unknown | looked at like a candidate in a forward pass | 0 |
| +1 | at least a draw: a move out draws. A move inside may still win it | | +1 |
| +2 | won, new | its predecessors at 0 become −1, unless the next pass is a forward one; it becomes +3 | a win of this ply |
| +3 | won | | a win of an earlier ply |

At the end −3 is a loss, +3 a win and the rest a draw.

* **It is the same loop** as that of the DTM, DTC and DTZ (`solve_group_signed`), over another kind of cell: `wdl::Cells` instead of
  `ByteCells`. A pass acts on "what is new" instead of on "the plies p − 1 and p", and there are no depths, no windows and no faster wins.
  Only the start differs: the DTC has White's losses in 0 in its first pass and those in 1 in its third, WDL has both in the first. After
  that White is a turn ahead.
* **Forward or backward** is chosen by the counts, as in the others: forward if the other side has fewer than two open positions per new win.
* **A candidate counts +2 as well as +3.** A new win is as certain as an old one, and without distances it does not matter in which pass a
  loss is found. So one pass can go through several plies: a loss makes wins, and a candidate later in the same pass counts them. The
  other metrics cannot, and neither can WDL-K where it counts the plies up to K. What a pass finds, and with it the number of
  passes, depends on the order of the cells and with several threads on their timing; the table at the end does not. The numbers
  in the log are therefore not those of a distance.
* **21 cells in a word of 64 bits**, so a cell changes in one atomic step.

```
tbgen build <dir> wp bp wm bm wdl [threads=N] [mem=MB]
```

It writes `wdl/<name>.wdl`, byte for byte the file of a dtm build, and reads nothing but the `.wdl` files of the other materials (with
`EGDB_DEP=1` it writes the dependency file `depw/<name>.depw` too, and reads only those). It stops and resumes, and solves in parts (`tempi`, `configuration`), as the others do. Not there yet: a ver, and a try
with `configure` and the Snakefile. Of Frisian draughts see the next section. Writing the files takes more
memory than solving: RePair needs about two bytes per position of a side.

One material of 8x8 Russian giveaway (`05-02-03-01-01`, 18.5 M positions), one thread:

| | DTM | DTC | WDL |
|---|---|---|---|
| passes after pass 0 | about 48 | 28 | 21 |
| time after pass 0 | 4.2 s | 2.1 s | 2.1 s |
| bits per position | 8 | 8 | 3.05 |

Checked against the `.wdl` files of the dtm, all the same: 6x6 international draughts and checkers up to 6 pieces, 82 materials each, and
8x8 Russian giveaway up to 5 pieces, 45 materials. The times for all of them, one thread, on a machine busy with other work:

| | solving: dtm | wdl | with the files written: dtm | wdl |
|---|---|---|---|---|
| international 6x6 | 23.0 s | 16.5 s | 42.9 s | 29.6 s |
| checkers 6x6 | 13.7 s | 8.1 s | 30.6 s | 15.7 s |
| Russian giveaway 8x8 | 71.8 s | 48.7 s | 112.4 s | 75.3 s |

### The four bits of WDL under a limit on moves

With cursed wins (C) and blessed losses (B), L < B < D < C < W, four bits are enough, 16 cells in a word. The line stays symmetric: L is −W and B is −C.

| value | win side | value | loss side |
|---|---|---|---|
| +7 | W | −7 | L |
| +6 | W, late, of the last pass | −6 | not used |
| +5 | W, new, early; in round 2 C | −5 | L, new, early; in round 2 B |
| +4 | W, new, late; in round 2 C, new | −4 | L, new, late; in round 2 B, new |
| +3 | at least C: a move out leads to B | −3 | not used |
| +2 | at least D | −2 | not used |
| +1 | at least B: a move out leads to C | −1 | candidate |
| 0 | unknown | −8 | D, certain |

It is the same loop once more, in two rounds:

* **Round 1** finds the wins and the losses, just as the three bits do, but where plies count a candidate counts only old wins (+6 and +7). What pass 0 knows of C and B waits.
* **Between them** one pass turns "at least C" into new cursed wins and "at least B" into candidates, as their moves inside may all lose already,
  or, with a capture on the board, into new blessed losses.
* **"At least C" and "at least B" also stand for certainly so**, without a move inside. Whoever marks such a position first looks for a capture on the board, as with a
  slower win of the other metrics.
* **Round 2** finds the cursed wins and the blessed losses in the same way, with a W as good as a C for a candidate.

There are two such builds:

```
tbgen build <dir> wp bp wm bm wdl         (Frisian draughts: its 7 moves)
tbgen build <dir> wp bp wm bm wdlk        (the K-move rule)
```

* **`wdl` of Frisian draughts** counts no plies: only two kings against one has a limit, and the others get their C and B from the materials they lead to. Two
  kings against one is taken from its dtm, which has to be in the store, with the dtm of the materials it leads to (one king against one).
* **`wdlk`** gives the outcomes of the dtz: `wdlk/<name>.wdlk` (with `EGDB_DEP=1` also `depk/<name>.depk`), byte for byte those of a dtz build. A win or a loss can go beyond 2K plies in the
  material itself, so round 1 counts: pass p acts on what is new in p − 1 plies (early) and in p (late), as the dtz does, and it ends at 2K. A win beyond that is "at
  least C", and a loss beyond it a candidate of round 2.

## The generic engine (the default)

```
tbgen build <dir> wp bp wm bm dtm [bits=8|4] [primary=depth|wdl] [material|tempi|configuration] [mem=MB] ...
tbver <dir> wp bp wm bm [seq|par|threads=N]
```

`solve_group_signed` builds `dtm`, `dtz` and `dtc`, over one signed byte per position, 0 unknown, positive a win and negative a loss, the
faster the further from 0, so that a step back turns a loss into a win by its sign:

| byte | meaning |
|---|---|
| `-128` | a certain draw: every move leaves the group |
| `-127 .. -3` | a loss, 125 depths |
| `-2` | a loss deeper than the window, its depth in a waiting list |
| `-1` | perhaps lost, checked in the next sweep |
| `0` | unknown; a draw at the end |
| `+1` | at least a draw |
| `+2` | a win deeper than the window, its depth in a waiting list |
| `+3 .. +127` | a win, 125 depths |

A window holds 250 plies and moves on by 246. The finished depths then go to a scratch file and become `+-127`, and the
waiting list of the new window (from pass 0, or from a sweep that found a loss behind a slow promotion) takes its place in the
table; the final values are read from the bytes and the scratch file, block by block. The positions are counted by depth as
they are found: the counts choose the next sweep and the next window, are written as the `.stats` file, and must equal what the
dependency file holds.

`engine=generic` takes the loop before it (`solve_group_engine`, synthesis 7.9): rtbgen's sweeps with rtbgenp's codes, a sliding
window with reductions, a direction (forward or retrograde) chosen per sweep, over cells of 8, 4 or 3 bits.
* `dtm`: 8 bits. `dtz`: without the K-move rule only (`EGDB_K=0`). `dtc` too. (The wdl target
  waits for probe files of its own; `build` refuses it for now.)
* `tempi` and `configuration` cut a material into finer groups (man moves become exits with their depths).
* The older loops (`cell8`, `rtb`, `frontier`, `scan`, `wdl3`, `wdl2`, `wdlz`) were references; the program no longer takes
  those options since its move to Ludi-dctl. They are in the history, last in commit 32b3d28.
* `EGDB_RTB_WINDOW=k` forces a small window, `EGDB_RTB_DIR=retro|forward|auto` the direction.
* `tbprobe <dir> [FEN...|-]` (`<toolchain>-tbprobe`, a program of its own as tbver; `tbgen probe` does the same): the
  value of positions and of their moves from a store's probe files; `-` reads the FENs from stdin, one per line.
* `tbgen/Snakefile` drives a whole run: the large materials one at a time on all cores, the small ones side by side (`policy=auto`), by number of pieces (`order=chain`: the longest chain first),
  and `granularity=auto`: a material is cut into finer groups only if it does not fit the budget whole.

## rtbgen's sweeps (`rtb`) and the WDL loops (`wdl3`, `wdl2`)

What these loops did, up to commit 32b3d28; the program no longer has them. Instead of `cell8`, the build options took (synthesis §7.6–7.8):

* **`rtb`** (`solve_group_rtb`, dtm, dtz and dtc, a sliding window with reductions; `EGDB_RTB_WINDOW=k` forces a small
  one for tests): rtbgen's iteration with rtbgenp's codes and names, its `PAWN_WIN` and `PAWN_DRAW` renamed
  (`WIN_IN_ONE + k`, `MATE − k`, `EXIT_WIN`, `EXIT_DRAW`, `CAPT_DRAW`, `CHANGED`, `UNKNOWN`): one sweep per ply over
  one colour, fused win marking, the loss depth from the successors' codes, no exit lists (provisional exit wins as
  `EXIT_WIN` with their depths in a zstd snapshot per block), no test of compulsory capture. Byte-identical to `cell8`.
  `EGDB_RTB_DIR=retro|forward|auto` (default auto) chooses each sweep's direction per table, `EGDB_RTB_ALPHA` (default
  2) its threshold, `EGDB_RTB_TRACE` prints a line per sweep.
* **`wdl3`, `wdl2`** (`solve_group_wdl`): win, draw or loss only, as rule tables on one loop; wdl3 with 8 states
  (fresh and candidate states in the cell, retrograde sweeps), wdl2 Chinook-style with 4 states (forward passes, then a
  queue). Both read only the successors' wdl files; for now they write placeholder depth files beside the wdl files,
  which are the results (identical to `cell8`'s). `EGDB_WDL_NIBBLES=1` stores a cell in a nibble (half the table).
* **`wdlz`** (`solve_group_wdlz`, dtz or dtc): WDL with the depth as a by-product. The WDL loop with rtbgen's ply
  discipline (every exit has depth 1, so a value's depth is the round that decides it), fresh codes in two generations
  (10 states, 4 bits per side), and a log of each round's decisions (a zstd bit map per block), merged at the end into
  the depths. Its dtz and wdl files are identical to `cell8`'s.

## Build and run

As a toolchain and a database project, the way a C++ project uses an installed compiler: build the toolchain here
(`cmake -B build`, `cmake --build build -j`), install it into a database project (`cmake --install build --prefix
<project>/toolchain`), and in the project `cmake -B build`, `cmake --build build`, `ctest --test-dir build`. The project
says what to build in its `src/CMakeLists.txt`, e.g. `egdb_databases(RULES international checkers OBJECTIVES standard
giveaway breakthrough BOARDS 6x6 PIECES 6v6)`; see [`examples/solving_6x6/`](../examples/solving_6x6/). The toolchain's
CMake targets fetch Boost 1.92 (Hash2 and Container) from source. By hand (Boost.Hash2's headers on the include path):

```bash
g++-14 -std=c++23 -O2 -march=native -I<boost-hash2>/include -I<xstd-bits>/include -I<xstd-ints>/include -I<xstd-misc>/include -I<ludi-geom>/include -I<ludi-tree>/include -I<ludi-dctl>/include -DEGDB_WIDTH=6 -DEGDB_HEIGHT=6 tbgen/tbgen.cpp -lzstd -ltbb -o build/international-6x6-tbgen
```

```bash
snakemake -s tbgen/Snakefile --cores 4 --config engine=build/international-6x6-tbgen dir=data/international/6x6 pieces=8
```

`policy=par` runs each job with `std::execution::par`; `rounds=scan` finds the frontiers by full scans. Development
checks, outside the run, on a finished store: `tbgen checkall <dir> n dtm` compares
every value of every material with its recomputation from the successors, and the `.wdl` with the values; `tbgen cmp86 <dir> <dir_thompson86> n dtm` compares, for every material with at most n
pieces, both colours, the `thompson86` files (`dmW` the White-to-move wins, `dmL` the Black-to-move losses) with the
two-sided values.

`tbgen serve <dir> [white black]` answers requests on stdin: the board, the value of a position, and its moves with their
values, the best first (the format is in `tbgen.cpp`). The generators of the companion sites use it. Those of the
kings-only sites compile the program for each board they need and keep it, with its databases, in `build/boards`; the
include folders of the libraries are read from `build/tbgen.flags` (or the file that `EGDB_FLAGS` names). The earlier
`egdb_fast` can still be given with `--engine`.

**Scalable storage.** The algorithm is rtbgen's; the storage is `thompson86`'s, so a build can shed memory:

| | state the rounds test | values | exit seeds |
|---|---|---|---|
| frontier mode (default) | cumulative bit planes `won`, `lost` (every position decided at a level below the round; pass-0 decisions join at their level), plus `has a move inside`, `every exit loses`, `exits lost by now` | write-only, into a **depth sink** | per-level lists from pass 0 |
| scan mode (rtbgen) | the 16-bit value array of the group, which its frontier scans | the same array, handed to the sink per group | the same lists |

* **depth sink** (`sink=auto|groups|array`, shared with `thompson86`): the material's values in RAM (`array`, rung 0) or
  only the current group's, each finished group appended to a group-order file and mapped read-only for the lookups
  into earlier groups (`groups`, rung 1, under `<dir>/groups/`, removed at the end); `auto` takes the array if rung 0
  fits the job's claim. The probe files are written from the sink.
* **granularity** (`granularity=material|tempi|configuration`, shared with `thompson86`, synthesis §1.1): the whole
  material class (the default), one (White tempo, Black tempo) cell, or one configuration of the men per group; below
  `material` every man move is an exit into an earlier group (rung 2). `tempi` gives the smallest largest group (rung 0
  at most 58 MB at 6 pieces, 2,652 groups, against 103 MB at `material` and 94 MB at `configuration`, where the
  all-men materials' ~100,000 one-position configurations dominate by their metadata).
* **memory-aware scheduling** (synthesis §7.3): `tbgen plan n <metric> [granularity]` prints each stored material's
  sizes and its MB at rung 0 and rung 1, counting the memory-mapped inputs and group-order files whose touched pages
  are resident; the Snakefile turns it into claims (`resources: mem_mb`) and critical-path priorities. Over 1,736
  logged 6-piece builds (both builders, granularities, sinks and modes) no peak exceeded its estimate, which averages
  about twice the peak (worst-case bounds for the lists and the inputs).

At 6 pieces the largest material's peak went from 69–73 MB to 49 MB (`material`, group files) or 58 MB
(`material`, array); with `configuration` groups the peak is 89 MB, set by 03-03-03-03's configuration metadata, and dtm CPU drops to 37.6 s. Every step of
the change left the files byte-identical (frontier and scan, both sinks, every granularity, seq and par, 4 and 6 pieces,
all metrics).

## Results (6 pieces, 4 cores)

82 materials, 53,366,312 positions (both sides to move), 2 × 53.8 MB of bytes and 2 × 13.5 MB of `wdl` per metric;
21,650,623 wins and 11,988,249 losses (both sides to move).

| metric | frontier: wall time, builds (4 jobs, `seq`) | frontier: CPU summed | scan: wall time | scan: CPU summed | longest win | longest loss |
|---|---|---|---|---|---|---|
| dtm | 11.8 s | 36.4 s | 18.0 s | 53.1 s | 69 plies (Black to move, 02-04-00-04) | 68 plies (White to move, 02-04-00-04) |
| dtc | 10.7 s | 33.3 s | 13.0 s | 39.1 s | 43 plies (Black to move, 02-03-01-02) | 42 plies (White to move, 02-03-01-02) |
| dtz | 9.5 s | 28.0 s | 10.1 s | 32.0 s | 27 plies (White to move, 03-03-01-02) | 28 plies (Black to move, 03-03-01-02) |

The two modes were timed back to back; a second frontier run gave 36.3, 32.6 and 27.1 s of CPU. One job at a time
with `par` takes 13–16 s wall: the small materials do not keep four threads busy.

* `checkall`: every material checks out for all three metrics;
* `cmp86`: all 97,762,498 positions of `thompson86`'s 155 materials agree, for all three metrics: the two-sided
  values contain the one-sided files exactly;
* `order`: dtz ≤ dtc ≤ dtm for every win and loss; the `wdl` files of the three metrics are identical;
* `frontier` and `scan` give identical files, and so do `seq` and `par`.

**Against `thompson86` and `egdb_6x6`** (dtm, 4 cores):

| | positions | CPU | per position | wall time |
|---|---|---|---|---|
| `egdb_6x6 build 6` (two-sided, slices, leapfrog) | 51,237,726 | 22.6 s | 0.44 µs | 6.6 s |
| `thompson86` (one-sided, bit planes, 1986 style, configurations) | 97,762,498 | 34.3 s | 0.35 µs | 10.0 s |
| `tbgen`, frontier (two-sided, bit planes) | 53,366,312 | 36.4 s | 0.68 µs | 11.8 s |
| `tbgen`, scan (two-sided, full scans) | 53,366,312 | 53.1 s | 1.00 µs | 18.0 s |

The scans cost dtm a third of its time: a dtm material is one group with up to 69 rounds, and every round scans the
whole group twice. With frontiers `tbgen` is level with `thompson86` for dtm and ahead for dtz. A position here
settles both colours, so per settled cell (positions × colours) the frontier build costs 0.34 µs for dtm and 0.26 µs
for dtz, against `thompson86`'s 0.35 and 0.32. (`egdb_6x6` stores a symmetric material with White to move only,
hence its slightly smaller count.)
