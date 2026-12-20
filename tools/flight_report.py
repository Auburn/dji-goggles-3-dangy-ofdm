#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A table of the recordings in open_ofdm.log, the same figures for both reception engines.

    python3 flight_report.py open_ofdm.log [more logs] [--lines] [--all]

A recording goes from "record switch on" to "record switch off" (Record by radio switch); the log has a line every two
seconds, so its ends are that coarse. Without the switch, or with --all, every run of an engine on a channel is one row.
--lines prints the two-second lines as well. Logs from before the figures q, bad and odd came in show "-" there; "evm"
is a single look every two seconds and no measure of a flight. Needs nothing but Python 3.8."""
import argparse
import math
import re
import statistics

NUM = r'(-?\d+(?:\.\d+)?)'
LINE = re.compile(r'open_ofdm(?: \(s2\))?: (\d+)MHz ')
PICTURES = 120                     # in two seconds


def value(line, key):
    m = re.search(r'(?<![\w/])' + re.escape(key) + '=' + NUM, line)
    return float(m[1]) if m else None


def read_line(line):
    m = LINE.match(line)
    if not m or ' shown=' not in line:
        return None
    d = {k: value(line, k) for k in ('evm', 'shown', 'drop', 'locked', 'n', 'odd', 'lost', 'skips', 'resets', 'pwr', 'ng', 'ovr', 'rlost', 'qdrop', 'rdrop')}
    d['freq'] = int(m[1])
    dsp = 'engine=dsp' in line
    ants = value(line, 'ants')
    rx = re.search(r' rx=(\S+)', line)
    d['engine'] = ('DSP%d' % ants if ants else 'DSP') if dsp else 'E3T ' + (rx[1] if rx else '?')
    for key, names in (('q', ('mean', 'p90', 'max')), ('bad', ('b16', 'b13'))):
        m = re.search(r' ' + key + '=' + '/'.join([NUM] * len(names)), line)
        d.update(zip(names, map(float, m.groups())) if m else dict.fromkeys(names))
    m = re.search(r' osd=\d+/(\d+)/(\d+)', line)
    d['osd'], d['osd_bad'] = (int(m[1]), int(m[2])) if m else (None, None)
    m = re.search(r' pics=(\d+)/(\d+) kept=(\d+)\((\d+)\) gaps=(\d+)\((\d+)\) twice=(\d+) ph=(\d+)/(\d+)', line)
    d.update(zip(('short', 'lostpic', 'keptpic', 'kept', 'gappic', 'gaps', 'twice', 'phodd', 'phturn'),
                 map(int, m.groups()) if m else [None] * 9))
    return d


def since(now, was, key):
    """What a counter gained; one that fell has started anew."""
    if now[key] is None:
        return None
    return now[key] - was[key] if was and was[key] is not None and was[key] <= now[key] else now[key]


def read_log(path):
    """The log's two-second lines, each with: rec (None: no switch seen yet), run."""
    out, rec, told, run, was = [], None, False, 0, None
    with open(path, errors='replace') as f:
        for line in f:
            m = re.search(r'record switch (on|off)\s*$', line)
            if m:
                rec, told = m[1] == 'on', True
                continue
            if re.search(r'open_ofdm(?: \(s2\))?: (engine|stopped|receiver)\b', line):
                was = None
            d = read_line(line)
            if not d:
                continue
            fresh = was is None or was['engine'] != d['engine'] or was['freq'] != d['freq'] or d['shown'] < was['shown']
            run += fresh
            if fresh:
                was = None
                if not told:
                    rec = None         # a new viewer says it again once it has read the switch
            told = False
            for key in ('shown', 'drop', 'osd', 'osd_bad'):
                d['d_' + key] = since(d, was, key)
            d['rec'], d['run'] = rec, run
            out.append(d)
            was = d
    return out


def groups(lines, whole):
    """Recordings if there are any, otherwise runs."""
    by_rec = not whole and any(d['rec'] for d in lines)
    out, last = [], None
    for d in lines:
        key = (d['run'], d['rec'])
        if not by_rec:
            key = d['run']
        if by_rec and not d['rec']:
            last = None
            continue
        if key != last:
            out.append([])
            last = key
        out[-1].append(d)
    return out


def power_mean(ds):
    """The mean error in dB: the mean of the powers, by the number of symbols counted."""
    ds = [d for d in ds if d['mean'] is not None and d['n']]
    n = sum(d['n'] for d in ds)
    if not n:
        return None
    return 10 * math.log10(sum(d['n'] * 10 ** (d['mean'] / 10) for d in ds) / n)


def weighed(ds, key):
    ds = [d for d in ds if d[key] is not None and d['n']]
    n = sum(d['n'] for d in ds)
    return sum(d[key] * d['n'] for d in ds) / n if n else None


def total(ds, key):
    v = [d[key] for d in ds if d[key] is not None]
    return sum(v) if v else None


def show(v, form='%.1f'):
    return '-' if v is None else form % v


HEAD = ('engine', 'from', 's', 'shown%', 'drop', 'evm med', 'q mean', 'p90 med', 'worst', '>-16%', '>-13%', 'odd%', 'osd bad%', 'cut', 'kept')


def row(ds, at):
    osd, bad = total(ds, 'd_osd'), total(ds, 'd_osd_bad')
    p90 = [d['p90'] for d in ds if d['p90'] is not None]
    worst = [d['max'] for d in ds if d['max'] is not None]
    odd = [d['odd'] for d in ds if d['odd'] is not None]
    kept, cut = total(ds, 'keptpic'), total(ds, 'lostpic')
    return (ds[0]['engine'], '%d' % at, '%d' % (2 * len(ds)),
            show(100 * (total(ds, 'd_shown') or 0) / (PICTURES * len(ds))), show(total(ds, 'd_drop'), '%d'),
            show(statistics.median(d['evm'] for d in ds)), show(power_mean(ds)),
            show(statistics.median(p90) if p90 else None), show(max(worst) if worst else None),
            show(weighed(ds, 'b16')), show(weighed(ds, 'b13')), show(statistics.mean(odd) if odd else None, '%.2f'),
            show(100 * bad / (osd + bad) if osd else None, '%.2f'), show(cut, '%d'), show(kept, '%d'))


def table(rows):
    wide = [max(len(r[i]) for r in rows) for i in range(len(rows[0]))]
    for r in rows:
        print('  '.join(c.ljust(w) if i == 0 else c.rjust(w) for i, (c, w) in enumerate(zip(r, wide))).rstrip())


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('log', nargs='+')
    p.add_argument('--lines', action='store_true', help='every two-second line as well')
    p.add_argument('--all', action='store_true', help='whole runs, not only the recordings')
    a = p.parse_args()
    for path in a.log:
        lines = read_log(path)
        if not lines:
            print('%s: no status lines' % path)
            continue
        at = {id(d): 2 * i for i, d in enumerate(lines)}
        gs = groups(lines, a.all)
        print('%s: %d %s' % (path, len(gs), 'runs' if a.all or not any(d['rec'] for d in lines) else 'recordings'))
        table([HEAD] + [row(g, at[id(g[0])]) for g in gs])
        if a.lines:
            for g in gs:
                print()
                table([HEAD] + [row([d], at[id(d)]) for d in g])
    print('\nfrom, s: seconds of log lines. q, p90, worst: symbol error in dB, less is better; >-16%, >-13%: symbols worse than that.\n'
          'odd: blocks with an impossible code, about a fifth of the visibly broken ones. cut: pictures more than a row short,\n'
          'kept: pictures that would have been cut before (both DSP only).')


if __name__ == '__main__':
    main()
