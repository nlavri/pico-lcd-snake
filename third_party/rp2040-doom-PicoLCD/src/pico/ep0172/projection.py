"""Generate fixed Doom projection tables in flash using the engine's Q16 math."""
import re
import sys
from pathlib import Path


def projection(width, source):
    def values(name):
        body = source.split(name, 1)[1].split('{', 1)[1].split('}', 1)[0]
        return [int(n) for n in re.findall(r'-?\d+', body)]

    tangents = values('_finetangent[4096]')
    sines = values('_finesine[10240]')
    assert len(tangents) == 4096 and len(sines) == 10240
    center = width // 2 << 16
    focal = (center << 16) // tangents[3072]
    # R_InitTextureMapping inverts the table before clipping the fenceposts.
    xs = [(center - ((t * focal) >> 16) + 65535) >> 16 for t in tangents]
    indices = [next(i for i, t in enumerate(xs) if t <= x) for x in range(width + 1)]
    angles = [((i - 2048) * 8) & 65535 for i in indices]
    distances = [(1 << 32) // abs(sines[i]) for i in indices[:-1]]
    assert all(65536 <= d < 131072 for d in distances)
    return angles, [min(width, max(0, x)) for x in xs], [d & 65535 for d in distances]


def table(decl, entries):
    lines = [', '.join(map(str, entries[i:i + 16])) for i in range(0, len(entries), 16)]
    return 'const ' + decl + ' = {\n' + ',\n'.join(lines) + '\n};\n'


if __name__ == '__main__':
    source = (Path(__file__).resolve().parents[2] / 'tables.c').read_text()
    width = int(sys.argv[2])
    angles, xs, distances = projection(width, source)
    out = Path(sys.argv[1])
    (out / 'ep0172_angles.inc').write_text(
        f'static_assert(SCREENWIDTH == {width}, "projection width");\n' +
        table('uint16_t xtoviewangle_[SCREENWIDTH + 1]', angles) +
        table('int16_t viewangletox[FINEANGLES / 2]', xs))
    (out / 'ep0172_distances.inc').write_text(table('uint16_t _distscale[SCREENWIDTH]', distances))
