#!/usr/bin/env python3
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""The companion site 8x8 Frisian Draughts Is a Draw (_site/8x8_frisian_draughts): the value of the start position and of
White's seven first moves, how they were proven and how that was checked. English by default, Dutch in nl/. The numbers come
from results.txt (solve.cpp); no database is needed to render the page.

usage: site.py [--out _site/8x8_frisian_draughts]
"""

import argparse
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / 'common'))
from sitekit import Page, esc, lang_link, write_page   # noqa: E402

START = 'W:W21,22,23,24,25,26,27,28,29,30,31,32:B1,2,3,4,5,6,7,8,9,10,11,12'
REPO = 'https://github.com/rhalbersma/egdb-draughts'
TITLE = {'en': '8×8 Frisian Draughts Is a Draw', 'nl': 'Fries dammen op 8×8 is remise'}
GEOM = {'w': 8, 'h': 8, 'lake': [], 'sq': {n: [(n - 1) % 4 * 2 + (1 if (n - 1) // 4 % 2 == 0 else 0), 7 - (n - 1) // 4] for n in range(1, 33)}}
WINS = {'D': 'D', 'L': 'W'}                               # the value for White after its move -> for Black, to move


def results():
    rows = []
    for line in (HERE / 'results.txt').read_text().splitlines():
        if line and line[0] != '#':
            move, value, reply, checked, _, plies = line.split()
            rows.append((move, value, reply, int(checked), plies))
    return rows


def play(fen, move):
    """the position after a move of a man without a capture"""
    a, b = move.split('-')
    side = {part[0]: part[1:].split(',') for part in fen.split(':')[1:]}
    mover = fen[0]
    side[mover] = [b if x == a else x for x in side[mover]]
    return f'{"B" if mover == "W" else "W"}:W{",".join(sorted(side["W"], key=int))}:B{",".join(sorted(side["B"], key=int))}'


def men_moves(fen):
    """the moves of the men of the side to move without a capture: all there is in the first two plies"""
    side = {part[0]: [int(x) for x in part[1:].split(',')] for part in fen.split(':')[1:]}
    taken = set(side['W'] + side['B'])
    at = {tuple(v): k for k, v in GEOM['sq'].items()}
    up = 1 if fen[0] == 'W' else -1
    for n in sorted(side[fen[0]]):
        f, r = GEOM['sq'][n]
        for df in (-1, 1):
            to = at.get((f + df, r + up))
            if to and to not in taken:
                yield f'{n}-{to}'


class Results:
    """the values that are known, for the board beside the text: '?' where a move was not decided by itself"""
    def __init__(self):
        self.known = {START: ('D', {m: v for m, v, *_ in results()})}
        for move, value, reply, *_ in results():
            self.known[play(START, move)] = (WINS[value], {reply: 'W'})
            if reply != '-':
                self.known[play(play(START, move), reply)] = ('L', {})

    def analyse(self, fen):
        value, moves = self.known[fen]
        return value, [(m, moves.get(m, 'L' if value == 'L' else '?'), play(fen, m)) for m in men_moves(fen)]


def val(v):
    return f'<span class="val {({"W": "v-win", "D": "v-draw", "L": "v-loss"})[v[0]]}">{v}</span>'


class Site:
    def __init__(self, out, lang):
        self.out, self.lang = out, lang

    def t(self, nl, en):
        return nl if self.lang == 'nl' else en

    def number(self, n):
        return f'{n:,}'.replace(',', '.') if self.lang == 'nl' else f'{n:,}'

    def table(self, pg, start):
        t = self.t
        rows = ''
        for move, value, reply, checked, plies in results():
            after = pg.add(play(START, move), [int(x) for x in move.split('-')], start)
            link = f'<a class="m1" href="#" data-i="{after}">{pg.label("8x8", (move, None, None))}</a>'
            how = t('zwart kan niet winnen', 'Black cannot win')
            if reply != '-':
                won = pg.add(play(play(START, move), reply), [int(x) for x in reply.split('-')], after)
                how = t('zwart wint met ', 'Black wins with ') + f'<a class="m1" href="#" data-i="{won}">{pg.label("8x8", (reply, None, None))}</a>' \
                    + t(f', binnen {plies} ply', f', within {plies} plies')
            rows += f'<tr><td>{link}</td><td>{val(value)}</td><td>{how}</td><td>{self.number(checked)}</td></tr>'
        return (f'<table class="tbl"><tr><th>{t("Zet van wit", "White’s move")}</th><th>{t("Waarde", "Value")}</th><th></th>'
                f'<th>{t("Stellingen in de controle", "Positions in the check")}</th></tr>{rows}</table>')

    def others(self):
        t = self.t
        rows = ''
        for name, winner, plies, walked, pieces in re.findall(r'^# (suicide|breakthrough): (White|Black) wins within (\d+) plies, (\d+) positions in the proof, databases up to (\d) pieces',
                                                              (HERE / 'results.txt').read_text(), re.M):
            game = {'suicide': t('Weggeefdammen', 'Suicide'), 'breakthrough': t('Doorbraak', 'Breakthrough')}[name]
            who = t({'White': 'Wit', 'Black': 'Zwart'}[winner] + f' wint, binnen {plies} ply', f'{winner} wins, within {plies} plies')
            rows += f'<tr><td>{game}</td><td>{who}</td><td>{self.number(int(walked))}</td><td>{pieces}</td></tr>'
        return (f'<table class="tbl"><tr><th>{t("Spel", "Game")}</th><th>{t("Uitslag", "Result")}</th>'
                f'<th>{t("Stellingen in het bewijs", "Positions in the proof")}</th><th>{t("Stukken in de databases", "Pieces in the databases")}</th></tr>{rows}</table>')

    def index(self):
        t = self.t
        pg = Page()
        pg.use('8x8', Results(), GEOM)
        fig, start = pg.diagram(START, t('de beginstand van 8×8, wit aan zet', 'the start position of 8×8, white to move'))
        body = [f'<h1>{TITLE[self.lang]}</h1>', fig, t(
            '<p>Fries dammen op het 8×8-bord, met twaalf schijven per kant en de officiële regels, is <strong>remise</strong>: geen van '
            'beide partijen kan vanuit de beginstand de winst afdwingen. Het spel is daarmee <strong>zwak opgelost</strong>. Vier van '
            'de zeven eerste zetten van wit houden remise, de andere drie verliezen.</p>',
            '<p>Frisian draughts on the 8×8 board, with twelve men per side and the official rules, is a <strong>draw</strong>: neither '
            'side can force a win from the start position. That makes the game <strong>weakly solved</strong>. Four of White\'s seven '
            'first moves hold the draw, the other three lose.</p>'),
            t('<h2 id="moves">De zeven eerste zetten</h2>', '<h2 id="moves">The seven first moves</h2>'),
            self.table(pg, start),
            t('<p class="note">Waarden voor wit. Het aantal ply is dat van de langste variant in het bewijs, niet van de snelste winst. '
              'Op het bord betekent ? dat een zet niet apart is beslist.</p>',
              '<p class="note">Values for White. The number of plies is that of the longest line in the proof, not of the fastest win. '
              'On the board ? means that a move was not decided by itself.</p>'),
            t('<p>Op het <a href="../../6x6_is_strongly_solved/nl/index.html#games">6×6-bord</a> wint zwart, in 28 ply. Die winst '
              'gaat op 8×8 niet mee.</p>',
              '<p>On the <a href="../6x6_is_strongly_solved/index.html#games">6×6 board</a> Black wins, in 28 plies. That win does not '
              'carry over to 8×8.</p>'),
            t('<h2 id="others">Weggeefdammen en doorbraak</h2><p>Twee andere spellen met dezelfde stukken en dezelfde beginstand zijn wel beslist:</p>',
              '<h2 id="others">Suicide and breakthrough</h2><p>Two other games with the same pieces and the same start position do have a winner:</p>'),
            self.others(),
            t('<p class="note">Bij weggeefdammen wint wie geen zet of geen stukken meer heeft, bij doorbraak wie het eerst een dam '
              'haalt. Doorbraak kan geen remise worden: schijven gaan alleen vooruit. Het aantal ply is weer dat van de langste variant in '
              'het bewijs. Bij weggeefdammen wint wit met 21-17 en met 23-18; na de andere vijf zetten wint wit niet meer.</p>',
              '<p class="note">In suicide the side without a move or without pieces wins, in breakthrough the side that makes the '
              'first king. Breakthrough can not end in a draw: men only go forward. The number of plies is again that of the longest line '
              'in the proof. In suicide White wins with 21-17 and with 23-18; after the other five moves White no longer wins.</p>'),
            t('<h2 id="rules">De regels</h2><p>Een stuk slaat diagonaal en ook recht, en slaan is verplicht, naar de zwaarste waarde. '
              'Twee regels van het Friese spel tellen mee in elke stelling:</p>'
              '<ul><li>een dam doet hooguit <strong>drie</strong> zetten achter elkaar zolang zijn kant nog een schijf heeft;</li>'
              '<li>twee dammen tegen één moeten binnen <strong>zeven</strong> zetten winnen, anders is het remise.</li></ul>',
              '<h2 id="rules">The rules</h2><p>A piece captures diagonally and also along the ranks and files, and capturing is compulsory, for the most value. '
              'Two rules of the Frisian game count in every position:</p>'
              '<ul><li>a king makes at most <strong>three</strong> moves in a row while its side still has a man;</li>'
              '<li>two kings against one have to win within <strong>seven</strong> moves, or the game is a draw.</li></ul>'),
            t('<h2 id="proof">Het bewijs</h2><p>Proof-number search beantwoordde twee vragen: kan zwart winnen, en kan wit winnen? '
              'Twee keer nee is remise. Onder de zoekboom liggen exacte databases van alle stellingen tot en met 5 stukken: 1,36 miljard '
              'stellingen, die alle nog eens tegen hun zetten zijn gecontroleerd, zonder één verschil. Het kostte ongeveer drie uur op '
              'vier processorkernen.</p>',
              '<h2 id="proof">The proof</h2><p>Proof-number search answered two questions: can Black win, and can White win? Two '
              'times no is a draw. Below the search tree are exact databases of all positions up to 5 pieces: 1.36 billion positions, '
              'every one of them checked once more against its moves, without a single difference. It took about three hours on four '
              'processor cores.</p>'),
            t(f'<h2 id="check">De controle</h2><p>Elke uitkomst is daarna apart gecontroleerd.</p>'
              '<ul><li><strong>De winst van zwart</strong>: het hele bewijs is nagelopen. Na elke zet van wit heeft zwart een antwoord, en '
              'elke variant eindigt in een gewonnen stelling van de databases, zonder ooit in een kringetje te lopen.</li>'
              '<li><strong>De remises</strong>: een gesloten verzameling stellingen. Wat de aanvaller ook speelt, de verdediger '
              'heeft een zet die in de verzameling blijft, of naar een stelling in de databases gaat die niet verloren is. '
              f'Voor de vraag of wit wint waren dat {self.number(WHITE)} stellingen.</li></ul>'
              '<p>Het antwoord van de verdediger hangt alleen af van de stelling zelf. Gaat de partij eeuwig door, dan heeft de '
              'aanvaller niet gewonnen. Daardoor speelt <em>graph-history-interactie</em>, het probleem dat een waarde kan afhangen van de '
              'weg naar een stelling, hier geen rol. De controle gebruikt wel dezelfde zettengenerator als de zoektocht.</p>',
              f'<h2 id="check">The check</h2><p>Each result was then checked separately.</p>'
              '<ul><li><strong>Black\'s wins</strong>: the whole proof was walked. Black has a reply to every move of White, and every '
              'line ends in a won position of the databases, without ever going round in a circle.</li>'
              '<li><strong>The draws</strong>: a closed set of positions. Whatever the attacker plays, the defender has a move that '
              'stays in the set, or goes to a position in the databases that is not lost. For the question whether White wins that '
              f'took {self.number(WHITE)} positions.</li></ul>'
              '<p>The defender\'s reply depends on the position alone. If the game goes on for ever, the attacker has not won. That is why '
              '<em>graph-history interaction</em>, the problem that a value may depend on the way to a position, plays no part here. '
              'The check does use the same move generator as the search.</p>'),
            '<p class="src">' + t('Het programma en de resultaten', 'The program and the results')
            + f': <a href="{REPO}/tree/main/8x8_frisian_draughts">{REPO}/tree/main/8x8_frisian_draughts</a>.</p>']
        home = '../index.html' if self.lang == 'en' else '../../nl/index.html'
        nav = (f'<a class="brand" href="index.html">{esc(TITLE[self.lang])}</a><a href="{home}">{t("Alle sites", "All sites")}</a>'
               + lang_link(self.lang, 'nl/index.html' if self.lang == 'en' else '../index.html'))
        path = self.out / 'index.html'
        write_page(path, t('Overzicht', 'Overview'), nav, '\n'.join(body), pg, TITLE[self.lang], self.lang)
        # the legend of the other sites explains lines and depths, which this page does not have
        path.write_text(re.sub(r'<p class="legend">.*?</p>', '<p class="legend">' + t(
            'Klik op een zet om de stelling op het bord te zien. Waarden gelden voor de partij aan zet, bij een zet voor wie hem doet: '
            'W = winst, D = remise, L = verlies.',
            'Click a move to see the position on the board. Values are for the side to move; for a move, for the side making it: '
            'W = win, D = draw, L = loss.') + '</p>', path.read_text(), flags=re.S))


WHITE = 0


def main():
    global WHITE
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=ROOT / '_site' / '8x8_frisian_draughts')
    args = ap.parse_args()
    WHITE = int(re.search(r'^# White does not win: (\d+)', (HERE / 'results.txt').read_text(), re.M).group(1))
    for lang in ('en', 'nl'):
        Site(args.out if lang == 'en' else args.out / 'nl', lang).index()


if __name__ == '__main__':
    main()
