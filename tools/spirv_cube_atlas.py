"""SPIR-V lowering of cube directions to a 3x2 atlas (+X,-X,+Y / -Y,+Z,-Z).
Face transforms follow https://docs.vulkan.org/spec/latest/chapters/textures.html
Replicated 1/8-face borders prevent filtering into a neighbouring atlas cell.
"""
import struct

class CubeAtlas:
    def __init__(self, insts, bound, float_type, vec2_type, ext):
        self.bound = bound
        self.declarations = []
        self.existing = {(op, *i[2:]): i[1] for op, i in insts if op in (20, 21, 23)}
        self.f, self.v2, self.ext = float_type, vec2_type, ext
        self.b = self.type(20)
        self.c = {n: self.declare(43, self.f, struct.unpack('<I', struct.pack('<f', n))[0])
                  for n in (0., .1, .5, .8, 1., 2., 3., 1.e-20)}

    def allocate(self):
        i = self.bound
        self.bound += 1
        return i

    def type(self, op, *args):
        key = (op, *args)
        if key in self.existing:
            return self.existing[key]
        i = self.allocate()
        self.declarations.append((op, [((2 + len(args)) << 16) | op, i, *args]))
        self.existing[key] = i
        return i

    def declare(self, op, typ, *args):
        i = self.allocate()
        self.declarations.append((op, [((3 + len(args)) << 16) | op, typ, i, *args]))
        return i

    def coordinates(self, output, coord, sampler, image_type):
        def emit(op, typ, *args):
            i = self.allocate()
            output.append((op, [((3 + len(args)) << 16) | op, typ, i, *args]))
            return i
        def f(op, *args): return emit(op, self.f, *args)
        def ext(op, *args): return f(12, self.ext, op, *args)
        def select(cond, yes, no): return f(169, cond, yes, no)
        def ge(a, b): return emit(190, self.b, a, b)
        x, y, z = [f(81, coord, axis) for axis in range(3)]
        ax, ay, az = [ext(4, v) for v in (x, y, z)] # FAbs
        nx, ny, nz = [f(127, v) for v in (x, y, z)]
        xp, yp, zp = [ge(v, self.c[0.]) for v in (x, y, z)]
        # Z wins ties, then Y. This also chooses a deterministic zero direction.
        zx = ge(az, ax)
        zy = ge(az, ay)
        isz = emit(167, self.b, zx, zy) # LogicalAnd
        isy = ge(ay, ax)
        sc = select(isz, select(zp, x, nx), select(isy, x, select(xp, nz, z)))
        tc = select(isz, ny, select(isy, select(yp, z, nz), ny))
        major = ext(40, ext(40, ax, ay), az)
        major = ext(40, major, self.c[1.e-20])
        # Atlas column/row for face order +X,-X,+Y,-Y,+Z,-Z.
        col = select(isz, select(zp, self.c[1.], self.c[2.]),
                     select(isy, select(yp, self.c[2.], self.c[0.]),
                            select(xp, self.c[0.], self.c[1.])))
        row = select(isz, self.c[1.], select(isy, select(yp, self.c[0.], self.c[1.]), self.c[0.]))
        uv = []
        for component, offset, divisor in ((sc, col, self.c[3.]), (tc, row, self.c[2.])):
            unit = f(129, f(133, f(136, component, major), self.c[.5]), self.c[.5])
            unit = f(129, f(133, unit, self.c[.8]), self.c[.1])
            uv.append(f(136, f(129, unit, offset), divisor))
        return emit(80, self.v2, *uv)
