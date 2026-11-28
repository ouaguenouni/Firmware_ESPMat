#!/usr/bin/env python3
"""Build seven 64×32 station sets from Kenney's original tiles with Pillow."""
from itertools import groupby
from pathlib import Path
import argparse
import struct
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / 'media/kenney-streets'
# Index 0 is transparent (the live sky shines through); 10 is the display glass,
# 11 and 12 are the orange and mint route signs. Other inks belong to the set.
THEMES = [
    ('Jetée des corsaires', '17313d 25475b 368698 82c6be 76503d a66c42 d2ab74 ce7159 f9dc94 172d39 f99e73 9ae0c3 fff1c6 728d92 456575', '286687'),
    ('Verger des lucioles', '293e35 435b39 759351 b0bb75 73482f a56a3e e1b86c 9e4950 f9d35e 253934 f9a76b a9dea7 f4e1a0 77865b 44704f', '83ac62'),
    ('Col des neiges', '253849 547085 8bafbe d9edef 813f3c bd5344 f1955e 528897 f7d999 253a4b f49e73 94d7c8 fff8ed aacacb 637685', '8cc5e0'),
    ('Forges de cuivre', '2e3037 4e4850 696369 988278 814533 a95837 dc8955 d7aa70 ffce67 292b34 ff9e6e 96d6ba fbe1a0 92786e 59505c', 'c08465'),
    ('Donjon de garde', '2e3549 47485f 64647b 9c9caf 513f66 775780 a9829c 936065 f9bb6a 292c42 f39b70 a6dac2 ead3a2 9b8f96 66647a', '796993'),
    ('Boulevard néon', '182945 283c5a 455671 708099 4d416f 81508c c272ac 66bdc0 ffcd82 1b2b41 ff9d78 86e7c8 f7decb 7a799c 45586f', '8056af'),
    ('Marché aux lanternes', '483933 695449 968370 cdb991 8b4940 bc654f eaa76f 739a92 fadc8c 323541 f9a76c a7e0bf ffe7b0 c1a47f 927765', 'e2ab76')
]
PHASES = [
    ('141d38 1b2948 293857 41435c','2d354c 363e59 424a61 53576a'),
    ('545477 907691 d99b99 ffc89c','626379 847c90 b29a9c d7b6a7'),
    ('77b9ce 8bcbd7 a5d9d8 cce5da','86a8b5 9ab7c1 b1c9ce c6d6d1'),
    ('69adcc 82c1d5 a0d5db c4e4da','809eac 94b0bd abc2c8 c6d4cf'),
    ('6ea8bf 93c4ca b6d3bd e2dab0','879fa8 9cb1b1 b6c1b5 ced0b9'),
    ('53496e 956982 d28a83 f3b16e','56576c 796b7e 9f8184 c69e8e'),
    ('4f6672 5a707b 647e86 73858a','4f6672 5a707b 647e86 73858a')
]


def mix(a, b, amount):
    return bytes(round(x*(1-amount)+y*amount) for x,y in zip(a,b))


def colors(theme):
    _, inks, tint = THEMES[theme]
    day = [bytes(3)]+[bytes.fromhex(c) for c in inks.split()]
    night = [mix(c, bytes.fromhex('19213c'), 0.50 if i not in (7,9,11,12,13) else 0.12)
             for i,c in enumerate(day)]
    night[0]=bytes(3)
    bands=bytearray()
    for phase, pair in enumerate(PHASES):
        for row in pair:
            for c in row.split():
                base=bytes.fromhex(c)
                # Colour-grade the local sky without bleaching the night.
                tint_color=mix(bytes.fromhex(tint),bytes(3), 0.75 if phase==0 else 0.24 if phase in (1,5) else 0.02)
                bands.extend(mix(base,tint_color,0.28))
    return b''.join(night+day)+bands


class Stage:
    def __init__(self):
        self.image=Image.new('L',(64,32))
        self.draw=ImageDraw.Draw(self.image)

    def box(self,x0,y0,x1,y1,i):
        self.draw.rectangle((x0,y0,x1,y1),fill=i)

    def line(self,points,i):
        self.draw.line(points,fill=i)

    def poly(self,points,i):
        self.draw.polygon(points,fill=i)

    def dot(self,x,y,i):
        self.draw.point((x,y),i)

    def tile(self,name,x,y,size,inks,flip=False):
        # Preserve the source alpha and shapes; remap source luminance to the set's inks.
        with Image.open(ASSETS/(name+'.png')) as source:
            tile=source.convert('RGBA')
        unique=sorted((c[:3] for _,c in tile.getcolors() if c[3]>127),
                      key=lambda c: (3*c[0]+6*c[1]+c[2],c))
        if flip:tile=tile.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        tile=tile.resize(size,Image.Resampling.NEAREST)
        if not unique:raise ValueError(name+' is blank')
        ramp={p:inks[round(n*(len(inks)-1)/max(1,len(unique)-1))] for n,p in enumerate(unique)}
        for j in range(tile.height):
            for i in range(tile.width):
                *c,a=tile.getpixel((i,j))
                if a>127:self.dot(x+i,y+j,ramp[tuple(c)])

    def displays(self, trim, rim, mount):
        # The clock and countdown glass are deliberately quiet. Their furnishings
        # are drawn separately by each station; the live renderer supplies digits.
        self.box(2,8,28,16,10)
        self.box(38,8,54,21,rim)
        self.box(39,9,53,20,10)
        self.line([(39,14),(53,14)],rim)
        self.box(39,21,53,21,trim)
        self.box(59,14,59,25,mount)
        self.poly([(56,8),(61,8),(63,10),(63,11),(61,13),(56,13)],11)
        for x in (57,60):
            self.line([(x,10),(x+1,9),(x+1,12)],1)
        self.poly([(57,15),(62,15),(63,16),(63,19),(62,20),(57,20),(56,19),(56,16)],12)
        self.line([(59,16),(57,16),(57,19),(59,19)],1)
        self.line([(60,17),(61,16),(61,19)],1)


def jetty(s):
    # A taut rig, a lateen sail and a chained gangway over the water.
    s.poly([(0,21),(13,20),(25,21),(37,18),(49,20),(63,17),(63,31),(0,31)],3)
    for x,y,w in [(1,22,3),(18,23,4),(30,21,3),(35,24,5),(45,22,4),(53,23,6)]:
        s.line([(x,y),(x+w,y)],4)
    s.box(33,1,33,24,5);s.dot(33,1,7)
    s.poly([(32,3),(22,17),(32,15)],13)
    s.line([(32,3),(22,17),(32,15)],7)
    s.poly([(35,5),(35,16),(43,16)],4)
    s.line([(1,4),(16,6),(33,1),(50,5),(63,4)],5)
    s.box(0,23,63,25,2);s.box(0,23,63,23,7)
    for x in range(2,64,8):
        s.box(x,24,x+1,31,5);s.dot(x,24,13)
    s.box(0,27,63,29,6);s.line([(0,28),(63,28)],7)
    for x in range(2,64,7):s.dot(x,27,5)
    s.box(0,7,30,17,5);s.box(1,7,29,7,7);s.box(1,17,29,17,6)
    s.box(1,18,2,23,5);s.box(28,18,29,23,5)
    s.tile('pirate-berth',0,18,(12,9),[5,7,13])
    s.tile('pirate-berth',52,22,(11,8),[5,7,13],True)
    s.box(46,21,48,25,5)
    s.displays(7,2,5)


def orchard(s):
    # Terraced rows, a timber-framed grower's shed and a fruit tree at the crossing.
    s.poly([(0,20),(12,16),(23,19),(33,13),(48,19),(58,15),(63,17),(63,31),(0,31)],3)
    s.poly([(0,23),(20,21),(35,24),(55,18),(63,20),(63,31),(0,31)],2)
    s.box(0,26,63,31,6)
    for x in range(-4,68,6):
        s.line([(x,31),(x+6,27)],5)
    s.box(0,25,63,25,4)
    s.box(1,8,28,24,5)
    s.line([(1,21),(8,17),(16,23),(24,17),(29,21)],7)
    s.poly([(0,7),(8,3),(23,3),(31,7),(29,9),(1,9)],2)
    s.line([(0,7),(8,3),(23,3),(31,7)],4)
    s.line([(1,17),(28,17)],7)
    s.tile('orchard-tree',29,6,(11,17),[1,8,2,7,3])
    s.tile('orchard-crop',48,21,(9,8),[2,3,7,9])
    s.tile('orchard-crop',1,23,(8,7),[2,3,7,9],True)
    for x in (38,45,54,61):s.box(x,22,x,25,7)
    s.line([(36,23),(63,23)],7)
    s.box(45,21,46,25,5)
    s.displays(7,2,5)


def alpine(s):
    # Glacier peaks, chalet gable and the lift cable on its tall steel pylon.
    for x,y,w in [(-8,11,22),(10,8,25),(23,2,25),(39,8,24),(53,6,20)]:
        s.poly([(x,22),(x+w//2,y),(x+w,22)],3)
        s.poly([(x+w//2,y),(x+w,22),(x+w//2+2,15),(x+w//2,11)],2)
        s.poly([(x+w//2,y),(x+w//2+4,y+6),(x+w//2+1,y+4),(x+w//2,y+6),(x+w//2-2,y+5),(x+w//2-4,y+6)],13)
    s.poly([(0,23),(15,21),(30,23),(46,19),(63,22),(63,31),(0,31)],4)
    s.box(0,27,63,31,3);s.line([(0,28),(63,28)],4)
    s.line([(2,31),(25,31),(30,30),(49,30)],14)
    s.box(0,8,30,23,5)
    for y in (17,19,21,23):s.box(0,y,30,y,6)
    s.poly([(0,8),(13,2),(16,2),(32,8),(31,10),(16,5),(1,10)],5)
    s.line([(0,8),(13,2),(16,2),(32,8)],13)
    s.tile('alpine-pine',29,12,(10,14),[1,2,8,4,13])
    s.tile('alpine-pine',53,18,(9,10),[1,2,8,4,13])
    s.box(33,6,34,23,2);s.box(31,5,36,6,2)
    s.line([(0,0),(34,6),(63,1)],1)
    s.box(45,21,47,25,2);s.line([(44,24),(49,24)],14)
    s.displays(13,2,2)


def foundry(s):
    # Sawtooth roof, two brick smokestacks and a grated iron gantry.
    s.box(0,19,63,31,2)
    for x,h in [(15,12),(29,9),(55,7),(60,12)]:
        s.box(x,h,x+3,23,5);s.box(x-1,h,x+4,h+1,6)
        for y in range(h+4,23,4):s.box(x,y,x+3,y,6)
    for x in (0,10,20):
        s.poly([(x,8),(x+8,3),(x+9,3),(x+9,10),(x,10)],3)
        s.line([(x,8),(x+8,3),(x+9,3)],8)
    s.box(0,9,30,23,3)
    for x in (1,7,13,19,25):s.box(x,18,x+2,21,9)
    s.tile('foundry-engine',29,8,(10,14),[1,2,5,6,7,8])
    s.tile('foundry-engine',3,21,(9,8),[1,2,5,6,7,8],True)
    s.box(0,25,63,26,8);s.box(0,27,63,31,1)
    for x in range(-2,67,6):
        s.line([(x,30),(x+3,27)],3)
    s.box(0,31,63,31,2);s.box(45,21,48,25,5)
    s.displays(7,2,3)


def keep(s):
    # Crenellated gatehouse above a stone viaduct; a royal banner hangs in the gap.
    s.poly([(0,24),(8,18),(14,21),(24,13),(31,17),(45,11),(58,16),(63,13),(63,31),(0,31)],15)
    s.box(0,24,63,31,3)
    for y in (25,29):
        s.line([(0,y),(63,y)],2)
        for x in range((y%3)*2,64,8):s.line([(x,y+1),(x,y+3)],2)
    s.box(0,6,31,24,3)
    for x in range(0,32,7):s.box(x,3,x+3,6,3);s.box(x,3,x+3,3,4)
    s.box(0,7,31,7,4);s.box(0,17,31,17,2)
    for x in range(2,31,8):s.box(x,20,x+3,23,1);s.box(x+1,19,x+2,19,1)
    s.box(31,4,31,21,2);s.line([(31,5),(37,5)],7)
    s.poly([(32,6),(37,6),(37,13),(35,11),(32,14)],6)
    s.line([(35,7),(35,10)],9)
    s.tile('keep-stone',30,19,(9,7),[1,2,3,4,14])
    s.tile('keep-relic',54,21,(9,7),[1,5,6,8,9])
    s.box(44,21,48,25,3)
    s.displays(4,2,3)


def boulevard(s):
    # Layered towers, luminous marquee and a double-track elevated railway.
    for x,y,w in [(0,11,7),(7,6,8),(16,12,9),(23,9,6),(30,4,7),(40,11,9),(52,4,7),(60,9,4)]:
        s.box(x,y,x+w-1,25,2);s.box(x,y,x+w-1,y,3)
        for yy in range(y+2,22,3):
            for xx in range(x+1,x+w-1,3):s.dot(xx,yy,8 if yy%2 else 7)
    s.tile('city-tower',29,6,(10,17),[1,2,3,8,7,13])
    s.tile('city-tower',49,8,(12,17),[1,2,3,6,8,14],True)
    s.box(0,24,63,31,1);s.box(0,24,63,25,3)
    s.line([(0,27),(63,27)],8);s.line([(0,30),(63,30)],6)
    for x in range(2,64,8):s.line([(x,31),(x+3,30)],4)
    s.poly([(0,7),(3,5),(28,5),(31,7),(31,16),(28,18),(1,18),(0,17)],5)
    s.line([(0,7),(3,5),(27,5),(30,7)],7)
    s.line([(0,18),(26,18),(30,16)],8)
    for x in (3,26):s.box(x,19,x+1,23,3)
    s.box(45,21,46,24,8)
    s.displays(8,5,3)


def market(s):
    # Striped canvas awning over the stalls, hanging paper lanterns and tiled plaza.
    s.poly([(0,20),(0,13),(7,8),(14,11),(22,8),(28,11),(38,5),(45,10),(55,8),(63,12),(63,26)],3)
    s.box(0,24,63,31,4)
    for y in (26,29):
        s.line([(0,y),(63,y)],14)
        for x in range((y%2)*5,64,9):s.line([(x,y+1),(x,y+2)],14)
    s.box(1,8,29,23,5)
    s.box(0,20,29,21,7);s.box(0,23,30,24,5)
    for x in range(0,31,4):
        s.poly([(x+2,4),(min(x+5,31),4),(min(x+4,31),8),(x,8)],6 if x%8 else 13)
        s.box(x,8,min(x+3,31),9,5 if x%8 else 7)
    s.line([(0,4),(30,4)],5)
    s.line([(22,1),(37,5),(50,3),(63,6)],1)
    for x,y in ((27,3),(44,4),(60,6)):
        s.box(x,y,x,y+1,5);s.box(x-1,y+2,x+1,y+3,9)
    s.tile('market-goods',0,19,(9,7),[1,5,6,7,13])
    s.tile('market-goods',29,18,(9,8),[1,5,6,7,13],True)
    s.tile('market-sign',54,21,(9,7),[1,2,8,7,13])
    s.box(45,21,47,25,5)
    s.displays(7,5,5)


STATIONS=[jetty,orchard,alpine,foundry,keep,boulevard,market]


def motion(theme,frame):
    """The four poses are drawn in an 8×8 transparent window between the signs."""
    a=Stage()
    lift=(0,1,2,1)[frame]
    if theme==0:  # Lantern buoy rolls in the water.
        x,y=31+lift,17-(frame==2)
        a.poly([(1,5),(3,4),(5,4),(7,5),(5,6),(2,6)],6)
        a.line([(4,1),(4,4)],5);a.box(3,1,5,2,9 if frame<2 else 7)
        a.dot(4,0,1);a.line([(1,7),(3,7)],4)
    elif theme==1:  # A bee carries pollen over the trees.
        x,y=[28,31,34,30][frame],[3,2,4,5][frame]
        a.box(2,3,5,4,9);a.line([(4,3),(4,4)],1);a.dot(6,3,1)
        a.line([(2,2),(3,2-lift//2)],13);a.dot(1,4,8)
    elif theme==2:  # Suspended gondola following the lift cable.
        x,y=28+2*lift,4
        a.line([(3,0),(3,2)],1);a.tile('alpine-lift',0,1,(8,7),[1,5,6,7,4,13])
    elif theme==3:  # Turning flywheel at the side of the engine house.
        x,y=30,13
        a.tile('foundry-wheel',0,0,(8,8),[1,3,7,8])
        wheel=a.image.crop((0,0,8,8)).rotate(frame*11.25,resample=Image.Resampling.NEAREST)
        a.image.paste(wheel,(0,0));a.dot(4,4,9)
    elif theme==4:  # Wind bends the flame of the gatehouse brazier.
        x,y=31,13
        a.poly([(1,6),(2,4),(3+frame%2,2),(3+lift,0),(5,4),(6,3),(6,6)],6)
        a.poly([(2,6),(3,4),(4+frame%2,2),(5,6)],9)
        a.line([(0,6),(7,6),(5,7),(2,7)],1);a.dot(3,5,13)
    elif theme==5:  # A shuttle pulses above the towers.
        x,y=29+2*lift,1+frame%2
        a.box(1,3,6,4,6);a.box(2,2,5,2,4);a.line([(3,2),(5,2)],8)
        a.dot(7,3,9);a.dot(0,4,7);a.dot(2,5,8);a.dot(5,5,8)
    else:  # Paper lantern, carried by a gust above the market.
        x,y=31,5
        c=(3,4,5,4)[frame];a.line([(3,0),(c,2)],1)
        a.box(c-1,2,c+1,6,6);a.box(c-2,3,c+2,5,7)
        a.line([(c,3),(c,5)],9);a.dot(c,7,9)
    return x,y,a.image.crop((0,0,8,8))


def station_runs(image):
    out=bytearray()
    for y in range(32):
        for color,group in groupby(image.crop((0,y,64,y+1)).tobytes()):
            count=sum(1 for _ in group)
            while count:
                n=min(count,16);out.append((n-1)*16+color);count-=n
    return out


def record(index):
    s=Stage();STATIONS[index](s)
    data=bytearray(colors(index))+station_runs(s.image)
    for frame in range(4):
        x,y,picture=motion(index,frame);pixels=picture.tobytes()
        data.extend((x,y))
        data.extend(a*16+b for a,b in zip(pixels[::2],pixels[1::2]))
    return data


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,default=ROOT/'media/street-designs.bin')
    args=parser.parse_args()
    records=[record(i) for i in range(len(THEMES))]
    offsets=[5+2*(len(records)+1)]
    for item in records:offsets.append(offsets[-1]+len(item))
    args.output.write_bytes(b'KD01'+bytes([len(records)])+struct.pack('<8H',*offsets)+b''.join(records))
    print(f'{len(records)} Kenney station designs, {offsets[-1]} bytes')


if __name__=='__main__':
    main()
