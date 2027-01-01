"""maze.py <cartridge> X Z [seconds]: walks to a world point through a maze (the Condor tower), on the map's own plan.

The plan is the minimap picture of the player's cartridge, whole even where the game shows it in the dark: dark
blue-grey lines are walls. A step that is blocked although the plan shows none is remembered until the end of the run.
`maze.py <cartridge> mr32b12` walks to the door that leads to that map (see doors.py). The other doors are avoided.
With `-` for the cartridge the plan is empty, and Mark learns the walls by being stopped: for the outdoor maps, whose
plans have other scales. Usage (with IE3_PLAY_SESSION set): maze.py ie3.3ds -3 -17.6 400. Random battles are fled,
which costs Prestige Points."""
import heapq
import math
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie3_data  # noqa: E402
import ie3_images  # noqa: E402
import ie3lib as m  # noqa: E402
from doors import doors  # noqa: E402
from walkxy import position, walk  # noqa: E402

SIZE = 256
SCALE, MID_X, MID_Z = 16 / 3, 127.5, 129.3  # pixels per world unit and the pixel of (0, 0), measured on the tower
WALL = 400  # what a wall pixel costs: the steps of a staircase, dark too, can still be crossed
NEAR = {0: WALL, 1: 45, 2: 35, 3: 25, 4: 15, 5: 7, 6: 3}  # keep away from walls: Mark is about ten pixels wide
LEG = 3.0  # world units walked in one go
AROUND = [(dx, dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1) if dx or dy]


def to_pixel(x, z):
    return round(MID_X + x * SCALE), round(MID_Z + z * SCALE)


def to_world(px, py):
    return (px - MID_X) / SCALE, (py - MID_Z) / SCALE


def is_wall(rgb):
    r, g, b = rgb[:3]
    return r <= 70 and b > r


def costs(walls):
    """What each pixel costs, from the set of wall pixels: more and more near a wall."""
    cost = [[1] * SIZE for _ in range(SIZE)]
    reach = max(NEAR)
    for wx, wy in walls:
        for dy in range(-reach, reach + 1):
            for dx in range(-reach, reach + 1):
                x, y, d = wx + dx, wy + dy, max(abs(dx), abs(dy))
                if 0 <= x < SIZE and 0 <= y < SIZE and cost[y][x] < NEAR[d]:
                    cost[y][x] = NEAR[d]
    return cost


def plan(start, goal, cost, shut):
    """Pixels from start to goal by the cheapest way that crosses no pixel of `shut`, or None."""
    queue, best, parent = [(0, start)], {start: 0}, {}
    while queue:
        _, at = heapq.heappop(queue)
        if at == goal:
            way = [goal]
            while way[-1] != start:
                way.append(parent[way[-1]])
            return way[::-1]
        for dx, dy in AROUND:
            x, y = after = (at[0] + dx, at[1] + dy)
            if not (0 <= x < SIZE and 0 <= y < SIZE) or after in shut:
                continue
            new = best[at] + cost[y][x] * (math.sqrt(2) if dx and dy else 1)
            if new < best.get(after, math.inf):
                best[after], parent[after] = new, at
                heapq.heappush(queue, (new + math.dist(after, goal), after))
    return None


def leg(way, cost):
    """The farthest pixel of the way that a straight walk reaches without going nearer to a wall than the way does."""
    first = min(int(1.2 * SCALE), len(way) - 1)  # nearer than this, Mark would count as arrived
    good = way[first]
    worst = cost[way[0][1]][way[0][0]]
    for i, at in enumerate(way[1:], 1):
        far = math.dist(way[0], at)
        if far > LEG * SCALE:
            break
        worst = max(worst, cost[at[1]][at[0]])
        line = [(round(way[0][0] + (at[0] - way[0][0]) * k / far), round(way[0][1] + (at[1] - way[0][1]) * k / far))
                for k in range(int(far) + 1)]
        if i > first and all(cost[y][x] <= worst for x, y in line):
            good = at
    return good


def disc(centre, radius):
    r = int(radius)
    return {(centre[0] + dx, centre[1] + dy) for dx in range(-r, r + 1) for dy in range(-r, r + 1)
            if dx * dx + dy * dy <= radius * radius}


def picture(cartridge, name):
    """The walls of a map, from its minimap picture."""
    if cartridge == "-":
        return set()
    f, arc = ie3_data._open(cartridge)
    with f:
        path = max((p for p in arc.files if "/minimap/data/" in p and p.endswith(f"_minimap_{name}.arc")),
                   key=lambda p: f"/{ie3_data.TREES[0]}/" in p, default=None)
        if not path:
            sys.exit(f"no plan of {name} on the cartridge")
        raw = arc.read(path)
    if raw[:4] == b"SSZL":
        raw = ie3_data.sszl_decompress(raw)
    image = ie3_images.decode_texture(raw, ie3_images.ctpk_textures(raw)[0])
    return {(x, y) for y in range(SIZE) for x in range(SIZE) if is_wall(image.get(x, y))}


def go(cartridge, goal_xz, seconds):
    here, goal, t0 = m.get_state()["map"], to_pixel(*goal_xz), time.monotonic()
    cost = costs(picture(cartridge, here) - disc(goal, 3))  # a door is not a wall, dark or not
    others = [to_pixel(x, z) for _, x, z in doors() if (x or z) and math.dist((x, z), goal_xz) > 4]
    shut = set().union(*(disc(p, (2.6 if cartridge == "-" else 1.5) * SCALE) for p in others))
    shut -= disc(to_pixel(*position()), 2.6 * SCALE)  # Mark may have just come through one of them
    met, seen = set(), {}  # blocked although the plan shows no wall; pixels where a walk stopped
    while time.monotonic() - t0 < seconds:
        at = to_pixel(*position())
        if math.dist(at, goal) < 0.5 * SCALE:
            return "THERE"
        way = plan(at, goal, cost, (shut | met) - disc(at, 2))
        if not way:
            if not met:
                return "NO WAY"
            met = set()  # a passer-by or a battle, not a wall
            continue
        to = leg(way, cost)
        said = walk(*to_world(*to), 0.3, 12)
        if said.startswith("STUCK"):  # perhaps only the message after a battle fled
            m.send(["hold b 2g", "wait 20g"] * 2)
            said = walk(*to_world(*to), 0.3, 12)
        if said.startswith("STUCK"):  # a corner stops a diagonal walk whole: one axis after the other
            (x, z), before = to_world(*to), position()
            walk(x, before[1], 0.3, 12)
            walk(position()[0], z, 0.3, 12)
            seen[at] = seen.get(at, 0) + 1
            if math.dist(before, position()) > 0.3 and seen[at] < 3:
                said = "MOVED"
        now = m.get_state()["map"]
        if now != here:
            return f"MAP {now}"
        if said.startswith("STUCK"):
            size = 2 + 2 * seen.get(at, 0)  # larger each time Mark comes back to be stopped there
            at = to_pixel(*position())
            far, ahead = max(math.dist(at, to), 1), size + 2
            met |= disc((round(at[0] + (to[0] - at[0]) * ahead / far), round(at[1] + (to[1] - at[1]) * ahead / far)), size)
    return "TIME"


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    cartridge, args = sys.argv[1], sys.argv[2:]
    if cartridge == "-":  # room for the largest maps
        global SIZE, SCALE, MID_X, MID_Z
        SIZE, SCALE, MID_X, MID_Z = 320, 4, 160, 160
    if args[0].startswith("mr"):
        points = [(x, z) for name, x, z in doors() if name == args[0] and (x or z)]
        if not points:
            sys.exit(f"no door to {args[0]} on this map: {doors()}")
        goal, rest = points[0], args[1:]
    else:
        goal, rest = (float(args[0]), float(args[1])), args[2:]
    end = go(cartridge, goal, float(rest[0]) if rest else 100)
    x, z = position()
    print(end, f"({x:.1f}, {z:.1f})")


if __name__ == "__main__":
    main()
