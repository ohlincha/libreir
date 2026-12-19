#!/usr/bin/env python3
"""Soldered Sally link adapter on stripboard: the layout, a connection check, and the drawings for SOLDER.md.
python3 solder.py   checks every net and hole, writes solder-full.svg and solder-day1..3.svg."""
# stripboard layout + checker. strips = rows (1..), holes = cols (1..). strips run left-right.
import sys, itertools, json
W, H = 30, 30
cuts = set()   # (strip, col)
parts = []     # (ref, kind, value, pins[(strip,col)], netnames per pin)
def cut(strip, col): cuts.add((strip, col))
def part(ref, kind, value, *pins): parts.append((ref, kind, value, list(pins)))
# ---- Pico 2: left header col 14 (pins 1..20 on strips 1..20), right header col 21 (pin 40..21 on strips 1..20)
PL, PR = 26, 33
pico_l = {1:'GP0',2:'GP1',3:'GND',4:'GP2',5:'GP3',6:'GP4',7:'GP5',8:'GND',9:'GP6',10:'GP7',11:'GP8',12:'GP9',13:'GND',
          14:'GP10',15:'GP11',16:'GP12',17:'GP13',18:'GND',19:'GP14',20:'GP15'}
pico_r = {40:'VBUS',39:'VSYS',38:'GND',37:'3V3_EN',36:'3V3',35:'ADC_VREF',34:'GP28',33:'AGND',32:'GP27',31:'GP26',30:'RUN',
          29:'GP22',28:'GND',27:'GP21',26:'GP20',25:'GP19',24:'GP18',23:'GND',22:'GP17',21:'GP16'}
pins = {}
for s in range(1, 21):
    pins[(s, PL)] = 'U1.' + pico_l[s]
    pins[(s, PR)] = 'U1.' + pico_r[41 - s]
for s in range(1, 21): cut(s, 30)          # under the Pico: left and right apart
# ---- cuts
for s in (1, 9, 10): cut(s, 25)            # free strips at the left: P2, GND (s9), P1 sense
for s in (14, 15): cut(s, 35)              # P8, P9 apart from GP21/GP20
for s in range(26, 33): cut(s, 10)         # under the 74AHCT125
# ---- U2 74AHCT125: left col 9 pins 1..7 (strips 26..32), right col 12 pins 14..8
U2L = {1:'1OE',2:'1A',3:'1Y',4:'2OE',5:'2A',6:'2Y',7:'GND'}; U2R = {14:'VCC',13:'4OE',12:'4A',11:'4Y',10:'3OE',9:'3A',8:'3Y'}
for i in range(7):
    pins[(26+i, 9)] = 'U2.' + U2L[1+i]; pins[(26+i, 12)] = 'U2.' + U2R[14-i]
# ---- parts: (ref, kind, value, (strip,col),(strip,col))  vertical: same col
P = [
 # right of the Pico
 ('W1','wire','5V',(1,34),(22,34)),
 ('W2','wire','',(7,35),(8,35)),
 ('R10','res','10k',(10,36),(13,36)),
 ('R12','res','10k',(9,37),(13,37)),
 ('R9','res','100k',(10,38),(14,38)),
 ('R11','res','100k',(9,39),(15,39)),
 # left of the Pico
 ('R6','res','2k',(4,20),(8,20)),
 ('W3','wire','',(8,10),(9,10)),
 ('R8','res','2k',(5,19),(9,19)),
 ('R5','res','1k',(4,21),(10,21)),
 ('R7','res','1k',(1,22),(5,22)),
 ('W4','wire','',(10,11),(35,11)),
 # down from the Pico
 ('W5','wire','',(18,25),(21,25)),
 ('W6','wire','',(19,23),(24,23)),
 ('W7','wire','',(20,24),(23,24)),
 ('C2','cap','100n',(21,30),(22,30)),
 ('W8','wire','',(21,39),(39,39)),
 # chip, left
 ('W9','wire','',(24,8),(26,8)),
 ('W10','wire','',(26,7),(29,7)),
 ('W11','wire','',(23,6),(27,6)),
 ('W12','wire','',(27,5),(30,5)),
 ('R4','res','10k',(22,4),(26,4)),
 ('W13','wire','',(32,4),(39,4)),
 ('R1','res','47',(28,3),(35,3)),
 ('R2','res','47',(31,2),(35,2)),
 ('R3','res','10k',(35,1),(39,1)),
 # chip, right
 ('W14','wire','',(22,13),(26,13)),
 ('C1','cap','100n',(26,14),(27,14)),
 ('W15','wire','',(27,15),(28,15)),
 ('W16','wire','',(28,14),(30,14)),
 ('W17','wire','',(30,15),(31,15)),
 ('W18','wire','',(31,13),(39,13)),
 # cable
 ('P1','cable','pin 1',(35,6)),
 ('P2','cable','pin 2',(1,1)),
 ('P8','cable','pin 8',(14,40)),
 ('P9','cable','pin 9',(15,40)),
 ('GND','cable','pins 3,4,6,7',(39,10)),
]
H = 39; W = 40
used = {}
for k,v in pins.items(): used[k] = v
errs = []
for p in P:
    ref = p[0]
    for j, h in enumerate(p[3:]):
        if h in used: errs.append(f'hole {h} used by {used[h]} and {ref}')
        if h in cuts: errs.append(f'{ref} on a cut {h}')
        used[h] = f'{ref}.{j+1}'
# physical overlap in one column
spans = [(p[0], p[3][1], min(p[3][0],p[4][0]), max(p[3][0],p[4][0])) for p in P if len(p) == 5]
for a, b in itertools.combinations(spans, 2):
    if a[1] == b[1] and not (a[3] < b[2] or b[3] < a[2]): errs.append(f'{a[0]} and {b[0]} overlap in col {a[1]}')
for p in P:
    if len(p)==5 and p[1]=='res' and abs(p[3][0]-p[4][0]) < 3: errs.append(f'{p[0]} span < 3')
# connectivity: union holes along strips unless cut between
par = {}
def f(x):
    par.setdefault(x, x)
    while par[x] != x: par[x] = par[par[x]]; x = par[x]
    return x
def u(a, b): par[f(a)] = f(b)
for s in range(1, H+1):
    for c in range(1, W):
        if (s,c) not in cuts and (s,c+1) not in cuts: u((s,c),(s,c+1))
for p in P:
    if len(p) == 5 and p[1] == 'wire': u(p[3], p[4])
net = {}
for h, name in used.items(): net.setdefault(f(h), []).append(name)

EXPECT = [  # every net and what must be on it (Pico GND pins are joined inside the Pico)
 {'U1.VBUS','U2.VCC','R4.1','C1.1','C2.2'},
 {'U1.GP14','U2.1OE','U2.2OE','R4.2'}, {'U1.GP15','U2.1A','U2.2A'},
 {'U2.1Y','R1.1'}, {'U2.2Y','R2.1'}, {'R1.2','R2.2','R3.1','R5.2','P1.1'},
 {'U1.GP2','R5.1','R6.1'}, {'U1.GP3','R7.2','R8.1'}, {'R7.1','P2.1'},
 {'U1.GP26','R9.1','R10.1'}, {'U1.GP27','R11.1','R12.1'}, {'R9.2','P8.1'}, {'R11.2','P9.1'},
 {'U1.GP28','U1.AGND'},
]
got = [ {n for n in v if not n.startswith('W')} for v in net.values() ]
for e in EXPECT:
    if e not in got: errs.append(f'net {sorted(e)} not as expected')
gnd = {'U2.GND','U2.4OE','U2.4A','U2.3OE','U2.3A','C1.2','C2.1','R3.2','GND.1'}
if not any(gnd <= g for g in got): errs.append('ground net wrong')
for g in got:   # nothing else may touch a Pico pin
    pico = [n for n in g if n.startswith('U1.')]
    if pico and len(g) > 1 and not all(n in ('U1.GND','U1.AGND') for n in pico) and g not in EXPECT and not (gnd <= g) \
       and not g <= {'U1.GND','R6.2','R8.2','R10.2','R12.2'}:
        errs.append(f'unexpected: {sorted(g)}')
if errs:
    print('\n'.join(errs)); sys.exit(1)
print('layout OK:', len(P), 'parts and wires,', len(cuts), 'cuts')

DAY1 = ['cuts'] + [p[0] for p in P if p[1] == 'wire']
DAY2 = [p[0] for p in P if p[1] in ('res', 'cap')]
DAY3 = ['U1', 'U2'] + [p[0] for p in P if p[1] == 'cable']
def draw(path, only=None, done=(), mirror=False):
    done = set(done)
    g = 20; ox, oy = 50, 40; W, H = 40, 39
    X = (lambda c: ox + (W-c)*g) if mirror else (lambda c: ox + (c-1)*g); Y = lambda s: oy + (s-1)*g
    o = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{ox+W*g+30}" height="{oy+H*g+40}" font-family="DejaVu Sans" font-size="11">',
         '<rect width="100%" height="100%" fill="white"/>']
    for s in range(1, H+1):
        o.append(f'<rect x="{min(X(1),X(W))-8}" y="{Y(s)-6}" width="{(W-1)*g+16}" height="12" fill="#e8c9a0"/>')
        o.append(f'<text x="{ox-30}" y="{Y(s)+4}" fill="#555">{s}</text>')
    for c in range(1, W+1):
        if c % 5 == 0 or c == 1: o.append(f'<text x="{X(c)-6}" y="{oy-18}" fill="#555">{c}</text>')
        for s in range(1, H+1): o.append(f'<circle cx="{X(c)}" cy="{Y(s)}" r="2.2" fill="#777"/>')
    for s, c in cuts:
        if only is None or 'cuts' in only or 'cuts' in done:
            col = '#d00' if (only is None or 'cuts' in only) else '#bbb'
            o.append(f'<path d="M{X(c)-6},{Y(s)-6}L{X(c)+6},{Y(s)+6}M{X(c)+6},{Y(s)-6}L{X(c)-6},{Y(s)+6}" stroke="{col}" stroke-width="2.5"/>')
    def show(ref): return only is None or ref in only or ref in done
    def colr(ref, c): return c if (only is None or ref in only) else '#bbb'
    # Pico and chip outlines
    if show('U1'):
        k = colr('U1', '#1a7f37')
        o.append(f'<rect x="{X(25.4)}" y="{Y(1)-14}" width="{X(33.6)-X(25.4)}" height="{Y(20)-Y(1)+28}" fill="none" stroke="{k}" stroke-width="2" rx="4"/>')
        o.append(f'<text x="{X(28)}" y="{Y(10)}" fill="{k}" font-size="14">Pico 2</text><text x="{X(28)}" y="{Y(1)+4}" fill="{k}">USB</text>')
        for s in range(1,21):
            o.append(f'<rect x="{X(26)-4}" y="{Y(s)-4}" width="8" height="8" fill="{k}"/><rect x="{X(33)-4}" y="{Y(s)-4}" width="8" height="8" fill="{k}"/>')
        for s, t in ((3,'GND'),(4,'GP2'),(5,'GP3'),(8,'GND'),(13,'GND'),(18,'GND'),(19,'GP14'),(20,'GP15')): o.append(f'<text x="{X(27)}" y="{Y(s)+4}" fill="{k}" font-size="9">{t}</text>')
        for s, t in ((1,'VBUS'),(3,'GND'),(7,'GP28'),(8,'AGND'),(9,'GP27'),(10,'GP26'),(13,'GND')): o.append(f'<text x="{X(31)-6}" y="{Y(s)+4}" fill="{k}" font-size="9">{t}</text>')
    if show('U2'):
        k = colr('U2', '#1a7f37')
        o.append(f'<rect x="{X(9)-7}" y="{Y(26)-10}" width="{X(12)-X(9)+14}" height="{Y(32)-Y(26)+20}" fill="none" stroke="{k}" stroke-width="2"/>')
        o.append(f'<path d="M{X(10)},{Y(26)-10} a{g/2-2},7 0 0 0 {g},0" fill="none" stroke="{k}" stroke-width="2"/>')
        for i in range(7): o.append(f'<rect x="{X(9)-4}" y="{Y(26+i)-4}" width="8" height="8" fill="{k}"/><rect x="{X(12)-4}" y="{Y(26+i)-4}" width="8" height="8" fill="{k}"/>')
        o.append(f'<text x="{X(9)-2}" y="{Y(33)+8}" fill="{k}" font-size="9">AHCT125</text>')
    for p in P:
        ref, kind, val = p[0], p[1], p[2]
        if not show(ref): continue
        if kind == 'cable':
            (s, c), = p[3:]
            k = colr(ref, '#7a3db8')
            o.append(f'<circle cx="{X(c)}" cy="{Y(s)}" r="6" fill="{k}"/><text x="{X(c)+8}" y="{Y(s)-6}" fill="{k}" font-weight="bold">{val}</text>')
            continue
        (s1, c1), (s2, c2) = p[3], p[4]
        x1, y1, x2, y2 = X(c1), Y(s1), X(c2), Y(s2)
        if kind == 'wire':
            k = colr(ref, '#1060d0')
            o.append(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{k}" stroke-width="3.5" stroke-linecap="round"/>')
            o.append(f'<circle cx="{x1}" cy="{y1}" r="4" fill="{k}"/><circle cx="{x2}" cy="{y2}" r="4" fill="{k}"/>')
            o.append(f'<text x="{x1+5}" y="{(y1+y2)/2+4}" fill="{k}" font-size="9">{ref}</text>')
        else:
            k = colr(ref, '#b5651d' if kind == 'res' else '#c08000')
            o.append(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{k}" stroke-width="1.5"/>')
            ym = (y1+y2)/2; h = min(28, abs(y2-y1)-8) if kind=='res' else 8
            o.append(f'<rect x="{x1-6}" y="{ym-h/2}" width="12" height="{h}" fill="{"#f3dcc0" if kind=="res" else "#ffe9a8"}" stroke="{k}" stroke-width="1.5" rx="3"/>')
            o.append(f'<circle cx="{x1}" cy="{y1}" r="3.5" fill="{k}"/><circle cx="{x2}" cy="{y2}" r="3.5" fill="{k}"/>')
            o.append(f'<text x="{x1+9}" y="{ym+4}" fill="{k}" font-size="10" font-weight="bold">{ref}</text>')
    o.append('</svg>')
    open(path, 'w').write('\n'.join(o))

draw('solder-full.svg')
draw('solder-day1.svg', set(DAY1))
draw('solder-cuts.svg', {'cuts'}, mirror=True)   # the copper side: holes counted from the right
draw('solder-day2.svg', set(DAY2), DAY1)
draw('solder-day3.svg', set(DAY3), DAY1 + DAY2)
