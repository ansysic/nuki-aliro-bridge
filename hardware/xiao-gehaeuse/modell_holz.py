"""Two-colour wall case: dark tray + wooden lid, XIAO ESP32-S3 and one 18650 (mm).
Usage: modell_holz.py [board.step workdir]
Origin: board centre, +Y = USB, +X = side with the four wires, Z=0 = wall."""
import math, sys
from pathlib import Path
import cadquery as cq

OUT = Path(__file__).parent
WALL, FLOOR, RIM = 2.6, 2.6, 20.3
GAP, PLATE, FACE = 1.2, 4.0, 2.0          # shadow gap, lid thickness, thickness of the front
TOP = RIM + GAP + PLATE
BX, BY = 17.8, 21.0
Z_PCB = 12.5; Z_TOP = Z_PCB + 1.25
IX, IY1 = 10.9, 10.7
DX1, DX0 = -10.1, -11.9                   # divider between board and cell
CELL_W, CELL_L = 20.6, 74.0
CX0 = DX0 - CELL_W; CXM = DX0 - CELL_W/2
STOP1, STOP0 = -0.3, -1.9                 # rib between upper screw and cell
CY0 = STOP0 - CELL_L
L, R, T, B = CX0-WALL, IX+WALL, IY1+WALL, CY0-WALL
COL = 0.4                                 # middle of the cable compartment
SCREWS = [(CXM, 5.2), (COL, -50)]
CELL_TIES = (-20, -56); CABLE_TIES = (-27, -65)
LIP = 3.5; SNAP_Z = RIM - 1.9; SNAP_Y = (-9, -44)
ANT_X = -4.73
LEDS = ((-5.93, 6.7), (5.93, 6.7))

def box(x0, x1, y0, y1, z0, z1):
    return cq.Workplane("XY").box(x1-x0, y1-y0, z1-z0, centered=False).translate((x0, y0, z0))

def rbox(inset, z0, z1, r, x=(L, R), y=(B, T)):
    return box(x[0]+inset, x[1]-inset, y[0]+inset, y[1]-inset, z0, z1).edges("|Z").fillet(r)

def ridge(s, y, x, depth, half_h, length):
    p = [(s*(x-0.4), SNAP_Z-half_h), (s*x, SNAP_Z-half_h), (s*(x+depth), SNAP_Z), (s*x, SNAP_Z+half_h), (s*(x-0.4), SNAP_Z+half_h)]
    return cq.Workplane("XZ").polyline(p).close().extrude(length/2, both=True).translate((0, y, 0))

def tie(x, y, span):
    """Cable tie loop: two slots, connected by a groove on the back, so nothing sticks out to the wall."""
    c = box(x-span/2-1.8, x+span/2+1.8, y-2.3, y+2.3, -1, 1.6)
    for s in (-1, 1):
        x0, x1 = sorted((x+s*span/2, x+s*(span/2+1.8)))
        c = c.union(box(x0, x1, y-2.3, y+2.3, -1, FLOOR+1))
    return c

def base():
    b = rbox(0, 0, RIM, 8).faces("<Z").edges().chamfer(0.6)
    b = b.cut(rbox(WALL, FLOOR, RIM+1, 3))
    b = b.union(box(DX0, DX1, CY0-0.1, IY1+0.1, FLOOR-0.1, 16))                  # divider
    b = b.union(box(CX0-0.1, DX0+0.1, STOP0, STOP1, FLOOR-0.1, 16))              # cell stop
    cell = cq.Workplane("XZ").center(CXM, FLOOR+9.6).circle(9.6).extrude(200, both=True)
    for y in (-11, -65):
        b = b.union(box(CX0-0.1, DX0+0.1, y-2, y+2, FLOOR-0.1, FLOOR+6).cut(cell))
    for y in CELL_TIES:
        b = b.cut(tie(CXM, y, 15.2))
        b = b.cut(box(CX0-0.9, CX0+1, y-3, y+3, 5, RIM+1)).cut(box(DX0-1, DX1+1, y-3, y+3, 5, 17))
    for x, y in SCREWS:
        b = b.union(cq.Workplane("XY").center(x, y).circle(5.4).extrude(4.2))
        b = b.cut(cq.Workplane("XY").center(x, y).circle(2.1).extrude(5))
        b = b.cut(cq.Workplane("XY").workplane(offset=2.1).center(x, y).circle(2.1).workplane(offset=2.11).circle(4.15).loft())
    # board: four corner posts, end stops, two fixed noses at the USB end, one spring hook
    posts = None
    for s in (-1, 1):
        w = IX+0.1 if s > 0 else -DX1+0.1
        x0, x1 = sorted((s*6.3, s*w))
        p = box(x0, x1, 8.75, IY1+0.1, FLOOR-0.1, Z_PCB).union(box(x0, x1, -12.8, -8.75, FLOOR-0.1, Z_TOP+0.4))
        x0, x1 = sorted((s*7.4, s*w))
        p = p.union(box(x0, x1, 9.0, IY1+0.1, Z_TOP+0.3, Z_TOP+2.3))
        posts = p if posts is None else posts.union(p)
    b = b.union(posts.cut(box(-9.15, 9.15, -10.8, IY1+0.2, Z_PCB, Z_TOP+0.3)).cut(box(-9.15, 9.15, -10.8, 0, Z_PCB, 30)))
    hook = (cq.Workplane("YZ").polyline([(-12.0, FLOOR-0.1), (-12.0, Z_TOP+2.9), (-11.5, Z_TOP+2.9), (-9.95, Z_TOP+1.1),
            (-9.95, Z_TOP+0.2), (-10.85, Z_TOP+0.2), (-10.85, FLOOR-0.1)]).close().extrude(6).translate((-1, 0, 0)))
    b = b.union(hook).union(box(-1, 5, -13.2, -11.9, FLOOR-0.1, FLOOR+1.2))
    # antenna cable clip
    b = b.union(box(ANT_X-3.2, ANT_X+3.2, -19, -16, FLOOR-0.1, Z_TOP+1))
    b = b.cut(box(ANT_X-0.6, ANT_X+0.6, -20, -15, Z_TOP-3.5, 30))
    b = b.cut(cq.Workplane("XZ").polyline([(ANT_X-1.6, Z_TOP+1.1), (ANT_X+1.6, Z_TOP+1.1), (ANT_X, Z_TOP-0.8)]).close().extrude(5).translate((0, -15, 0)))
    # battery wires: press through the slit into the wider hole
    for y, z in ((4.2, 9.0), (-72.0, 6.0)):
        b = b.cut(cq.Workplane("YZ").center(y, z).circle(2.0).extrude(4).translate((DX0-1, 0, 0)))
        b = b.cut(box(DX0-1, DX1+1, y-0.75, y+0.75, z, 17))
    b = b.cut(box(CXM-1.5, CXM+1.5, STOP0-1, STOP1+1, 9, 17))
    for y in CABLE_TIES: b = b.cut(tie(COL, y, 9))
    # cable exit with a roof that prints without support and a slit to insert the wires from above
    e = [(COL-4.5, FLOOR), (COL+4.5, FLOOR), (COL+4.5, FLOOR+3.6), (COL+1.1, FLOOR+7), (COL+1.1, RIM+1),
         (COL-1.1, RIM+1), (COL-1.1, FLOOR+7), (COL-4.5, FLOOR+3.6)]
    b = b.cut(cq.Workplane("XZ").polyline(e).close().extrude(WALL+2).translate((0, CY0+1, 0)))
    # USB
    b = b.cut(box(-4.9, 4.9, IY1-0.1, T+1, Z_PCB+0.6, Z_PCB+5.3))
    b = b.cut(cq.Workplane("XZ").center(0, Z_PCB+2.85).slot2D(13.4, 7.2).extrude(-9).translate((0, IY1+1.3, 0)))
    for y in (-6, -3, 0, 3, 6): b = b.cut(box(IX-1, R+1, y-0.8, y+0.8, 5, 11.5))
    for y in SNAP_Y:
        b = b.cut(ridge(1, y, IX, 0.6, 0.9, 8.8)).cut(ridge(-1, y, -CX0, 0.6, 0.9, 8.8))
    return b

def lid():
    r = 5.0; z = TOP + r*(1-math.sqrt(0.5))
    l = rbox(0, RIM+GAP, z, 8).faces(">Z").edges().fillet(r).cut(box(-99, 99, -99, 99, TOP, 99))
    l = l.union(rbox(1.6, RIM, RIM+GAP+0.1, 6.4)).union(rbox(WALL+0.2, RIM-LIP, RIM+0.1, 2.8))
    l = l.cut(rbox(WALL+1.8, RIM-LIP-1, TOP-FACE, 1.2))
    gap = lambda x0, x1, y0, y1: box(x0, x1, y0, y1, RIM-LIP-1, RIM)
    l = l.cut(gap(-6.5, 6.5, 8, T))                                             # USB socket
    for y in CELL_TIES: l = l.cut(gap(L, CX0+3, y-4, y+4))
    for y in SNAP_Y:
        l = l.union(ridge(1, y, IX-0.2, 0.55, 0.75, 8)).union(ridge(-1, y, -CX0-0.2, 0.55, 0.75, 8))
    for x, y in LEDS:                                                           # light tubes
        l = l.union(cq.Workplane("XY").workplane(offset=Z_TOP+3.2).center(x, y).circle(2.1).extrude(TOP-1-Z_TOP-3.2))
        l = l.cut(cq.Workplane("XY").workplane(offset=Z_TOP).center(x, y).circle(1.1).extrude(20))
    return l

if __name__ == "__main__":
    b, l = base(), lid()
    flat = l.rotate((0, 0, 0), (0, 1, 0), 180).translate((0, 0, TOP))
    ex = lambda o, n: cq.exporters.export(o, str(n), tolerance=0.01, angularTolerance=0.08)
    ex(b, OUT/"Holz_01_Wanne_PLA-dunkel.stl"); ex(flat, OUT/"Holz_02_Deckel_Holzfilament.stl")
    cq.Assembly().add(b, name="Wanne").add(l, name="Deckel").export(str(OUT/"XIAO-18650-Holz.step"))
    vol = lambda p, q: round(sum(s.Volume() for s in p.val().intersect(q.val()).Solids()), 3)
    for n, o in (("base", b), ("lid", l)):
        bb = o.val().BoundingBox(); print(n, o.solids().size(), o.val().isValid(), [round(v, 2) for v in (bb.xlen, bb.ylen, bb.zlen)])
    print("total height", TOP, "base/lid overlap", vol(b, l), "screws", SCREWS)
    for d, n in ((18.5, 65.2), (19.0, 70.0)):
        c = cq.Workplane("XZ").center(CXM, FLOOR+9.62-(19.2-d)/2).circle(d/2).extrude(n).translate((0, (CY0+STOP0+n)/2, 0))
        print("cell", d, n, "collisions", vol(b, c), vol(l, c))
    # inserting the board: USB end first, tilted, slides under the noses; only the spring hook may touch
    rigid = b.cut(box(-1.1, 5.1, -12.1, -9.9, FLOOR+1.3, 30))
    pcb = box(-8.9, 8.9, -10.475, 10.475, Z_PCB, Z_TOP).edges("|Z").fillet(1.9).union(box(-4.47, 4.47, 4.6, 12.0, Z_TOP, Z_TOP+3.2))
    for a in (0, 2, 4, 6, 8, 10):
        t = pcb.rotate((0, 10.475, Z_PCB), (1, 10.475, Z_PCB), -a)
        print("tilt", a, "overlap", min((vol(rigid, t.translate((0, dy, dz))), dy, dz) for dy in (0, .1, .2) for dz in (.02, .15, .3)))
    if len(sys.argv) > 2:
        s = cq.importers.importStep(sys.argv[1]).solids().vals()
        m = cq.Matrix([[0, 0, 1, 6.11], [1, 0, 0, -1.805], [0, 1, 0, Z_PCB+0.25], [0, 0, 0, 1]])
        s = [v.transformGeometry(m) for v in s]
        print("board collisions", [(n, i) for n, o in (("base", b), ("lid", l)) for i, v in enumerate(s)
              if sum(q.Volume() for q in o.val().intersect(v).Solids()) > 0])
        w = Path(sys.argv[2])
        ex(cq.Workplane(cq.Compound.makeCompound(s)), w/"board4.stl"); ex(l, w/"lid4.stl"); ex(c, w/"cell4.stl")
