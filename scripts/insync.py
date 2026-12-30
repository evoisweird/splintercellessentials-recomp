"""Compare the two copies' SCE_NET_POSITIONS lines: insync.py A.txt B.txt"""
import struct, sys
def read(path):
    d = {'own': {}, 'other': {}}
    for line in open(path, errors='replace'):
        if line.startswith('[net-position] '):
            _, who, frame, *v = line.split(); d[who][int(frame)] = v
    return d
f = lambda h: struct.unpack('<f', struct.pack('<I', int(h, 16)))[0]
a, b = read(sys.argv[1]), read(sys.argv[2])
for name, x, y in (("A's player", a['own'], b['other']), ("B's player", b['own'], a['other'])):
    both = sorted(set(x) & set(y)); far = [max(abs(f(p) - f(q)) for p, q in zip(x[n][:3], y[n][:3])) for n in both]
    moved = len({tuple(x[n][:3]) for n in both})
    first = next((n for n in both if x[n][:3] != y[n][:3]), None)
    print(f"{name}: {len(both)} frames, {moved} places, {sum(x[n] == y[n] for n in both)} identical, places differ in {sum(d > 0 for d in far)}, "
          f"at most {max(far, default=0):.3f}, first at {first}")
