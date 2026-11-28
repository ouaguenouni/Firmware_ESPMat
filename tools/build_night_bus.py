#!/usr/bin/env python3
"""Build Le dernier 11 from Kenney's CC0 Cube Pets GLBs. The ESP32 places the sprites from live data.

Regenerate with Python, numpy, scipy and Pillow:
  python3 tools/build_night_bus.py "../Pixel Art/kenney_cube-pets_1.0" --gif "../Pixel Art/Le dernier 11.gif"
"""
import argparse
import json
import math
import subprocess
import tempfile
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy.spatial.transform import Rotation, Slerp


COLORS = {
    'clear': '000000', 'ink': '101222', 'night': '151d39', 'sky': '202844',
    'dusk': '323450', 'hill': '49405a', 'violet': '715979', 'berry': '9c5869',
    'brick': 'b56a5b', 'coral': 'f08a76', 'blush': 'ffc2a5', 'lamp': 'ffdb82',
    'ivory': 'fff2d5', 'honey': 'f2ad50', 'orange': 'e98440', 'rust': 'af5739',
    'umber': '733e35', 'wood': '4a3035', 'road': '242938', 'lead': '353e50',
    'marine': '193440', 'pine': '21535a', 'ocean': '306b72', 'teal': '439395',
    'jade': '65b9ab', 'mint': 'a6e3cf', 'slate': '4d637b', 'fog': '8595a2',
    'sand': 'd4b598', 'pearl': 'e8d9c3', 'gold': 'd78a49', 'lilac': 'ac99ae',
}
# Architecture, glass and sky use a day/night pair. Character colours retain their identity.
SURFACES = {
    'ridge': ('2c3454','9cc2be'), 'spire': ('323951','839ca3'),
    'town': ('343953','9aa9ac'), 'windows': ('e9a667','687e88'),
    'canopy': ('32565c','216774'), 'copper': ('76b9a9','89cfba'),
    'frame': ('47616a','417583'), 'glass': ('203943','a2c5c1'),
    'glint': ('30525d','c6ddce'), 'panel': ('14252b','19383e'),
    'lampglass': ('ffd188','d7bb7f'), 'kerb': ('838094','c4c2a7'),
    'asphalt': ('252c42','737d87'), 'lane': ('495269','a7aa9e'),
    'puddle': ('597186','9ebbc1'), 'cloudshade': ('4a506e','a5b8c5'),
    'cloudlight': ('606580','d1d9d4'), 'leaf': ('28454f','648775'),
    'leaflight': ('34555d','83a486'),
}
COLORS.update({name: pair[0] for name, pair in SURFACES.items()})
P = {name: i for i, name in enumerate(COLORS)}
RGB = [bytes.fromhex(value) for value in COLORS.values()]
TABLE = np.array([list(c) for c in RGB], dtype=float)
DAY_RGB = [bytes.fromhex(SURFACES[name][1]) if name in SURFACES else rgb for name, rgb in zip(COLORS, RGB)]


class Drawing:
    """Draw at the actual LED resolution. Unpainted pixels are transparent."""
    def __init__(self, size, background='clear'):
        self.img = Image.new('L', size, P[background])
        self.pen = ImageDraw.Draw(self.img)

    def rect(self, x, y, w, h, color):
        self.pen.rectangle((x, y, x+w-1, y+h-1), fill=P[color])

    def line(self, points, color):
        self.pen.line(points, fill=P[color])

    def poly(self, points, color):
        self.pen.polygon(points, fill=P[color])

    def dot(self, x, y, color):
        self.pen.point((x, y), fill=P[color])

    def eleven(self, x, y, color='lamp'):
        for i in (0, 3):
            self.rect(x+i+1, y, 1, 4, color)
            self.dot(x+i, y+1, color)


class Pet:
    """Project the original textured, articulated model onto the panel's pixel grid."""
    def __init__(self, folder, species):
        raw = (folder / ('animal-' + species + '.glb')).read_bytes()
        json_length = struct.unpack_from('<I', raw, 12)[0]
        self.asset = json.loads(raw[20:20+json_length])
        self.data = raw[28+json_length:]
        self.texture = np.asarray(Image.open(folder / self.asset['images'][0]['uri']).convert('RGB'))
        self.light = np.array([-0.45, 0.85, 0.55])
        self.meshes = []
        for mesh in self.asset['meshes']:
            primitive, = mesh['primitives']
            attr = primitive['attributes']
            points, uv = self.access(attr['POSITION']), self.access(attr['TEXCOORD_0'])
            faces = self.access(primitive['indices']).reshape(-1, 3)
            coords = np.clip(uv[faces].mean(axis=1), 0, 0.999999)
            h, w = self.texture.shape[:2]
            colors = self.texture[(coords[:, 1]*h).astype(int), (coords[:, 0]*w).astype(int)]
            self.meshes.append((points, faces, colors))

    def access(self, index):
        a = self.asset['accessors'][index]
        v = self.asset['bufferViews'][a['bufferView']]
        width = {'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'SCALAR': 1}[a['type']]
        dtype = {5121: 'u1', 5123: '<u2', 5125: '<u4', 5126: '<f4'}[a['componentType']]
        offset = v.get('byteOffset', 0) + a.get('byteOffset', 0)
        return np.frombuffer(self.data, dtype=dtype, offset=offset, count=a['count']*width).reshape(-1, width)

    def pose(self, name, phase):
        anim = next(a for a in self.asset['animations'] if a['name'] == name)
        nodes = [dict(n) for n in self.asset['nodes']]
        duration = max(self.access(s['input'])[-1, 0] for s in anim['samplers'])
        for channel in anim['channels']:
            sampler = anim['samplers'][channel['sampler']]
            times = self.access(sampler['input'])[:, 0]
            values = self.access(sampler['output'])
            t = np.clip(phase * duration, times[0], times[-1])
            target = channel['target']
            if len(times) == 1:
                value = values[0]
            elif target['path'] == 'rotation':
                value = Slerp(times, Rotation.from_quat(values))(t).as_quat()
            else:
                value = [np.interp(t, times, dim) for dim in values.T]
            nodes[target['node']][target['path']] = value
        return nodes

    def sprite(self, size, zoom, camera, action, phase):
        width, height = size
        forward = np.array(camera, dtype=float)
        forward /= np.linalg.norm(forward)
        right = np.cross([0, 1, 0], forward)
        right /= np.linalg.norm(right)
        up = np.cross(forward, right)
        pixels = np.zeros((height, width), dtype=np.uint8)
        depth = np.full((height, width), -np.inf)
        nodes = self.pose(action, phase)

        def draw_node(index, parent):
            n = nodes[index]
            matrix = np.eye(4)
            matrix[:3, :3] = Rotation.from_quat(n.get('rotation', [0, 0, 0, 1])).as_matrix() @ np.diag(n.get('scale', [1, 1, 1]))
            matrix[:3, 3] = n.get('translation', [0, 0, 0])
            matrix = parent @ matrix
            if 'mesh' in n:
                points, faces, tex = self.meshes[n['mesh']]
                world = points @ matrix[:3, :3].T + matrix[:3, 3]
                screen = np.stack((width/2 + zoom*(world @ right), height-2-zoom*(world @ up), world @ forward), axis=1)
                normals = np.cross(world[faces[:, 1]]-world[faces[:, 0]], world[faces[:, 2]]-world[faces[:, 0]])
                normals /= np.maximum(np.linalg.norm(normals, axis=1)[:, None], 1e-8)
                shades = np.clip(0.79 + 0.22 * (normals @ self.light), 0.58, 1.05)
                # Warm the shadows so the characters read against the blue night sky.
                rgb = np.clip(tex*shades[:, None]*[1.05, 0.99, 0.93] + [5, 2, 3], 0, 255)
                ink = 1 + np.argmin(((rgb[:, None] - TABLE[None, 1:32])**2).sum(axis=2), axis=1)
                for face, color in zip(screen[faces], ink):
                    a, b, c = face
                    low = np.maximum(np.floor(face[:, :2].min(axis=0)).astype(int), 0)
                    high = np.minimum(np.ceil(face[:, :2].max(axis=0)).astype(int), [width, height])
                    x0, y0 = low
                    x1, y1 = high
                    det = (b[0]-a[0])*(c[1]-a[1]) - (c[0]-a[0])*(b[1]-a[1])
                    if x0 >= x1 or y0 >= y1 or abs(det) < 1e-8:
                        continue
                    y, x = np.ogrid[y0:y1, x0:x1]
                    x = x + 0.5 - a[0]
                    y = y + 0.5 - a[1]
                    u = (x*(c[1]-a[1]) - y*(c[0]-a[0]))/det
                    v = ((b[0]-a[0])*y - (b[1]-a[1])*x)/det
                    z = a[2] + u*(b[2]-a[2]) + v*(c[2]-a[2])
                    region = depth[y0:y1, x0:x1]
                    visible = (u >= -1e-7) & (v >= -1e-7) & (u+v <= 1.0000001) & (z > region)
                    region[visible] = z[visible]
                    pixels[y0:y1, x0:x1][visible] = color
            for child in n.get('children', []):
                draw_node(child, matrix)

        for root in self.asset['scenes'][self.asset.get('scene', 0)]['nodes']:
            draw_node(root, np.eye(4))
        return Image.fromarray(pixels)


def station():
    d = Drawing((64, 32))
    # Nancy's skyline, seen through the shelter and around the freestanding departure sign.
    d.poly([(0,20),(11,15),(20,18),(31,14),(40,17),(49,11),(57,13),(63,10),(63,27),(0,27)], 'ridge')
    for x, y, w in [(0,19,6),(6,17,9),(16,20,8),(24,18,7),(31,16,9),(41,17,6),(48,15,10),(59,16,5)]:
        d.rect(x,y,w,25-y,'town')
        d.line([(x,y),(x+2,y-2),(x+w-2,y-2),(x+w-1,y)], 'spire')
        for wx in range(x+1,x+w-1,3):
            d.dot(wx,y+2,'windows')
    for x in (40,45):
        d.rect(x,11,3,9,'spire')
        d.line([(x,11),(x+1,8),(x+2,11)], 'spire')
        d.dot(x+1,12,'windows')
    d.poly([(57,21),(57,18),(59,16),(58,14),(61,12),(63,13),(63,23)],'leaf')
    d.line([(59,16),(61,14),(63,15)],'leaflight')
    d.rect(0,25,64,2,'kerb')
    d.rect(0,27,64,5,'asphalt')
    for x in (0,14,30,47,62):
        d.rect(x,31,5,1,'lane')

    # Cast-metal roof, clock case, glazed panes, rivets and a slatted bench.
    d.rect(3,17,27,8,'glass')
    for x in (6,18,24):
        d.line([(x,22),(x+5,17)],'glint')
    for x in (2,15,29):
        d.rect(x,15,1,11,'frame')
    d.rect(1,7,30,11,'frame')
    d.rect(2,8,28,9,'panel')
    d.rect(2,17,28,1,'copper')
    d.poly([(0,7),(3,4),(26,4),(32,7),(32,8),(0,8)],'canopy')
    d.line([(0,7),(3,5),(26,5),(31,7)],'copper')
    for x in (5,25):
        d.dot(x,18,'lampglass')
    d.rect(7,21,17,1,'wood')
    d.rect(6,23,19,1,'gold')
    for x in (8,23):
        d.rect(x,24,1,2,'frame')

    # A freestanding two-row display. The gap at x33–37 opens onto the skyline.
    d.rect(38,8,17,14,'canopy')
    d.rect(39,9,15,12,'panel')
    d.rect(39,14,15,1,'frame')
    d.rect(39,21,15,1,'copper')
    d.rect(46,22,1,4,'frame')

    # Two separately mounted enamel flags across an air gap from the electronic display.
    # Their route numbers are ink in the artwork, visible even without an ETA or source LED.
    d.rect(59,8,1,18,'frame')
    d.rect(57,25,5,1,'slate')
    d.poly([(56,8),(61,8),(63,10),(63,11),(61,13),(56,13)],'coral')
    d.rect(56,8,5,1,'blush')
    d.eleven(57,9,'ink')
    d.poly([(57,15),(62,15),(63,16),(63,19),(62,20),(57,20),(56,19),(56,16)],'jade')
    d.rect(57,15,5,1,'mint')
    d.line([(59,16),(57,16),(57,19),(59,19)],'ink')
    d.line([(60,17),(61,16),(61,19)],'ink')
    return d.img


def bus(open_door, corol):
    d = Drawing((31, 12))
    d.poly([(0, 3), (2, 1), (24, 1), (28, 2), (30, 5), (30, 9),
            (28, 10), (1, 10), (0, 9)], 'marine')
    d.poly([(1, 3), (3, 2), (24, 2), (27, 3), (29, 5), (29, 9), (1, 9)], 'jade')
    d.rect(3, 1, 20, 1, 'mint')
    for x in (2, 7, 12):
        d.rect(x, 3, 4, 4, 'pine')
        d.line([(x, 5), (x+2, 3)], 'teal')
    d.rect(16, 0, 8, 6, 'ink')
    if corol:
        d.line([(19,1),(17,1),(17,4),(19,4)],'mint')
        d.line([(20,2),(21,1),(21,4)],'mint')
    else:
        d.eleven(17, 1)
    d.rect(1, 7, 29, 2, 'teal' if corol else 'coral')
    d.rect(1, 9, 28, 1, 'brick')
    d.rect(21, 5, 4, 5, 'marine')
    if open_door:
        d.rect(22, 5, 2, 4, 'wood')
        d.rect(21, 9, 4, 1, 'lamp')
    else:
        d.rect(22, 6, 1, 3, 'teal')
    d.poly([(25, 3), (27, 3), (29, 5), (29, 6), (25, 6)], 'pine')
    d.dot(27, 4, 'jade')
    d.rect(29, 7, 2, 1, 'ivory')
    d.dot(0, 6, 'coral')
    for x in (4, 25):
        d.rect(x, 9, 4, 3, 'ink')
        d.rect(x+1, 10, 2, 1, 'fog')
    return d.img


def motif(rows, key):
    d = Drawing((len(rows[0]), len(rows)))
    for y, row in enumerate(rows):
        for x, ch in enumerate(row):
            if ch in key:
                d.dot(x, y, key[ch])
    return d.img


def encode_runs(data):
    """PackBits with seven-bit lengths. Runs may cross a scanline."""
    i, packed, literal = 0, bytearray(), bytearray()

    def flush():
        if literal:
            packed.append(len(literal)-1)
            packed.extend(literal)
            literal.clear()

    while i < len(data):
        run = 1
        while i+run < len(data) and run < 128 and data[i+run] == data[i]:
            run += 1
        if run >= 3:
            flush()
            packed.extend((0x80 | (run-1), data[i]))
        else:
            for b in data[i:i+run]:
                literal.append(b)
                if len(literal) == 128:
                    flush()
        i += run
    flush()
    return packed


def build_scene(assets):
    folder = assets/'Models/GLB format'
    animals = {name: Pet(folder, name) for name in ('fox','bunny')}
    sky = {'a':'cloudlight', 'b':'cloudshade'}
    images = [station(),
              motif(['....aaa.....','..aaaaaa....','.aaaaaaaabb.','bbbbbbbbbbbb'],sky),
              motif(['..aa..','.aaaa.','aaaaaa','aaaaaa','.aaaa.','..aa..'],{'a':'lamp'}),
              motif(['..aa..','.aa...','aaa...','aaa..a','.aaaaa','..aaa.'],{'a':'pearl'})]
    for corol in (False,True):
        vehicle = bus(False,corol)
        images += [vehicle.resize(size, Image.Resampling.NEAREST) for size in ((11,5),(19,8))]
        images += [vehicle,bus(True,corol)]

    # Small silhouettes drawn at panel resolution. Their flight paths are shared by
    # the ESP32 and the remote through the atlas, like the animals' choreography.
    sky_ink={'b':'marine','w':'ivory','r':'coral','g':'lamp','t':'wood','v':'violet'}
    def sky_sprite(rows):
        images.append(motif(rows,sky_ink))
        return len(images)-1
    birds=[sky_sprite(rows) for rows in (
        ['b.b.......','.b....b.b.','.......b..'],
        ['..........','bbb.......','......bbb.'])]
    swift=[sky_sprite(rows) for rows in (['b...b','.bbb.','..w..'],['.....','bbbbb','..w..'])]
    plane=[sky_sprite(['...w.....','w..ww....','.wwwwwww.','...w.....','..w......'])]
    kite=[sky_sprite(rows) for rows in (
        ['..g..','.grr.','..r..','..t..','.t...','..g..'],
        ['..g..','.grr.','..r..','...t.','..t..','.g...'])]
    bat=[sky_sprite(rows) for rows in (['v...v','vv.vv','.vbv.'],['.....','.v.v.','vvbvv'])]
    cues=[[],birds,swift,plane,kite,bat,[]]
    poses,identical = {},{}
    def actor(species,action,frame,left=False):
        key = species,action,frame,left
        if key in poses:
            return poses[key]
        animation = {'book':'idle','hello':'gesture-positive','sniff':'eat'}.get(action,action)
        fox = species=='fox'
        img = animals[species].sprite((14,11) if fox else (12,12),5.2 if fox else 4.3,
                                       (-2.6,1.3,4),animation,(frame+0.25)/4)
        if not fox:
            fur = {'coral':'pearl','gold':'sand','brick':'lilac','rust':'slate','orange':'pearl','blush':'ivory','hill':'ink'}
            tint = list(range(256))
            for original,colour in fur.items():
                tint[P[original]] = P[colour]
            img = img.point(tint)
        pen = ImageDraw.Draw(img)
        if fox:
            tip = 4+frame%3
            pen.line([(4,8),(2,7),(1,tip)],fill=P['rust'],width=2)
            pen.point((1,tip),fill=P['ivory'])
        else:
            top = img.getbbox()[1]
            pen.line([(5,top+1),(5,top-1),(5+(frame==2),max(0,top-2))],fill=P['pearl'])
            pen.line([(8,top+1),(8+(frame==1),max(0,top-1))],fill=P['pearl'])
            pen.point((5,top),fill=P['coral'])
        if action=='book':
            pen.line([(5,7),(7,8),(10,7)],fill=P['pine'],width=2)
            pen.line([(5,6),(7,7),(9,6-(frame==2))],fill=P['ivory'])
            pen.point((7,8),fill=P['teal'])
        elif action=='hello':
            paw = (6 if frame%2 else 4)+(0 if fox else 2)
            pen.line([(9,8),(11,paw)],fill=P['orange' if fox else 'sand'])
            pen.point((11,paw),fill=P['ivory'])
        if left:
            img = img.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        content = (img.size,img.tobytes())
        if content not in identical:
            identical[content] = len(images)
            images.append(img)
        poses[key] = identical[content]
        return poses[key]

    # Both tracks share a 48-second loop at the default tempo. The cast walks into each
    # meeting and back to its starting position. The bus itself is driven only by Stan.
    def glide(n,start,end,duration):
        return start+round((end-start)*n/(duration-1))

    frames = bytearray()
    for n in range(160):
        f = (n//2)%4
        if n<31: fox = actor('fox','walk',f,True),glide(n,49,30,31),19
        elif n<51: fox = actor('fox','sniff',f,True),30,19
        elif n<69: fox = actor('fox','hello',f,True),30,18
        elif n<83: fox = actor('fox','dance',f,True),30,19-(f==1)
        elif n<115: fox = actor('fox','walk',f),glide(n-83,30,49,32),19
        elif n<140: fox = actor('fox','sniff',f),49,19
        else: fox = actor('fox','idle',f,True),49,19

        if n<24: rabbit = actor('bunny','book',f),9,17
        elif n<51: rabbit = actor('bunny','walk',f),glide(n-24,9,22,27),18-(0,1,2,1)[n%4]
        elif n<69: rabbit = actor('bunny','hello',f),22,18
        elif n<86: rabbit = actor('bunny','dance',f),22,18-(0,1,2,1)[n%4]
        elif n<116: rabbit = actor('bunny','walk',f,True),glide(n-86,22,7,30),18-(0,1,2,1)[n%4]
        elif n<147: rabbit = actor('bunny','book',f),7,17
        else: rabbit = actor('bunny','walk',f),glide(n-147,7,9,13),18-(f==1)
        angle = n*2*math.pi/160
        flier = (round(18+13*math.sin(3*angle)), round(20+2*math.sin(7*angle)))
        frames.extend((*fox,*rabbit,*flier))
    return images,frames,sky_track(cues)


def sky_track(cues):
    # For each solar phase: four horizon bands per forecast, celestial sprite + position,
    # then 48 half-beat poses (sprite, x biased by 16, y). Sprite 0 means empty here.
    # Order follows Acacias::Light: night, dawn, morning, noon, afternoon, dusk, unknown.
    themes=[
        ('141d38 1b2948 293857 41435c','2d354c 363e59 424a61 53576a',(3,52,1)),
        ('545477 907691 d99b99 ffc89c','626379 847c90 b29a9c d7b6a7',(2,38,6)),
        ('77b9ce 8bcbd7 a5d9d8 cce5da','86a8b5 9ab7c1 b1c9ce c6d6d1',(2,43,2)),
        ('69adcc 82c1d5 a0d5db c4e4da','809eac 94b0bd abc2c8 c6d4cf',(2,34,0)),
        ('6ea8bf 93c4ca b6d3bd e2dab0','879fa8 9cb1b1 b6c1b5 ced0b9',(2,50,2)),
        ('53496e 956982 d28a83 f3b16e','56576c 796b7e 9f8184 c69e8e',(2,49,6)),
        ('4f6672 5a707b 647e86 73858a','4f6672 5a707b 647e86 73858a',(0,0,0))]
    out=bytearray()
    for phase,(clear,covered,sun) in enumerate(themes):
        out.extend(bytes.fromhex(clear+' '+covered));out.extend(sun)
        for frame in range(48):
            angle=frame*2*math.pi/48
            x=round(-12+frame*78/47);y=round(2+math.sin(angle*2))
            if phase==2:x,y=52-x,round(3+2*math.sin(angle))
            if phase==3:y=round(1+math.sin(angle))
            if phase==4:x,y=round(44+9*math.sin(angle)),round(2+1.5*math.cos(angle*2))
            if phase==5:x,y=round(33+17*math.sin(angle)),round(2+2*math.sin(3*angle))
            cue=cues[phase]
            out.extend((cue[frame%len(cue)] if cue else 0,x+16,y))
    return out


def atlas(images,frames,sky):
    records = [bytes(img.size) + encode_runs(img.tobytes()) for img in images]
    count,remainder = divmod(len(frames),8)
    assert not remainder and len(records)<256
    header = b'AC13' + bytes((len(RGB),len(records))) + b''.join(RGB + DAY_RGB)
    position = len(header) + 2*(len(records)+1)
    offsets = bytearray()
    for record in records:
        offsets += struct.pack('<H',position)
        position += len(record)
    return header + offsets + struct.pack('<H',position) + b''.join(records) + struct.pack('<H',count) + frames + sky


def example_gif(root, path):
    # Use the firmware's compositor so the example stays faithful to the installed face.
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/'scene'
        subprocess.run(['c++','-std=c++11','-Iinclude','tests/night_bus_dump.cpp','-o',exe], cwd=root,check=True)
        raw = subprocess.check_output([exe,'--examples'], cwd=root)
    size = 64*32*3
    frames = [Image.frombytes('RGB',(64,32),raw[i:i+size]).resize((512,256),Image.Resampling.NEAREST)
              for i in range(0,len(raw),size)]
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=300, loop=0, disposal=1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    root = Path(__file__).resolve().parents[1]
    parser.add_argument('--output', type=Path, default=root/'media/dernier11.bin')
    parser.add_argument('--gif', type=Path)
    args = parser.parse_args()
    images,frames,sky = build_scene(args.assets)
    data = atlas(images,frames,sky)
    args.output.write_bytes(data)
    if args.gif:
        example_gif(root, args.gif)
    print(f'{len(images)} sprites, {len(data)} bytes')


if __name__ == '__main__':
    main()
