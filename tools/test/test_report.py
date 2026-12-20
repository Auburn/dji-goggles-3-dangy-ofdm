"""python3 tools/test/test_report.py: flight_report.py on made-up log lines, old and new, of both engines."""
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import flight_report as fr

E3T = 'open_ofdm: 5658MHz ant=2 locked=1 mode=720p60 frames=%d shown=%d rep=0 evm=-18.0dB drop=%d osd=1/%d/%d rx=v4 dc=1%s\n'
DSP = ('open_ofdm (s2): 5658MHz engine=dsp ants=4 rt=100.0%% lost=0 skips=0 resets=0 locked=1 frames=%d shown=%d evm=-17.0dB '
       'drop=%d(+0) level=1 osd=1/%d/%d%s\n')
NEW = ' q=-19.0/-16.2/-9.2dB bad=8.0/2.0% n=12000 odd=0.40%'
PICS = ' pwr=1.0dB ng=2.0% pics=1/1 kept=3(40) gaps=1(4) twice=0 ph=2/0'


def write(lines):
    f = tempfile.NamedTemporaryFile('w', suffix='.log', delete=False)
    f.writelines(lines)
    f.close()
    return f.name


def lines_of(form, n, extra, shown=0):
    return [form % (shown + 120 * i, shown + 120 * i, 2, 320 * i, i, extra) for i in range(1, n + 1)]


a = lines_of(DSP, 6, PICS + NEW)
path = write(['open_ofdm (s2): engine DSP, 4 antennas\n'] + a[:2] + ['open_ofdm: record switch on\n'] + a[2:5]
             + ['open_ofdm: record switch off\n'] + a[5:] + lines_of(E3T, 2, NEW) + ['open_ofdm: record switch on\n']
             + lines_of(E3T, 4, NEW)[2:] + lines_of(E3T, 1, ''))
g = fr.groups(fr.read_log(path), False)
assert [len(x) for x in g] == [3, 2], g             # the last run never said where its switch is
r = fr.row(g[0], 0)
assert r[0] == 'DSP4' and r[3] == '100.0' and r[4] == '0' and r[6] == '-19.0' and r[8] == '-9.2' and r[9] == '8.0', r
assert r[11] == '0.40' and r[12] == '0.31' and r[13] == '3' and r[14] == '9', r
r = fr.row(g[1], 0)
assert r[0] == 'E3T v4' and r[6] == '-19.0' and r[13] == '-', r
assert len(fr.groups(fr.read_log(path), True)) == 3
old = write(lines_of(E3T, 3, ''))
r = fr.row(fr.groups(fr.read_log(old), False)[0], 0)
assert r[5] == '-18.0' and r[6] == '-' and r[11] == '-', r
out = subprocess.run([sys.executable, fr.__file__, path, old, '--lines'], capture_output=True, text=True, check=True).stdout
assert 'DSP4' in out and '2 recordings' in out and '1 runs' in out
os.unlink(path)
os.unlink(old)
print('report ok')
