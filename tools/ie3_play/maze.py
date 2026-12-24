"""maze.py X Z [seconds] [cell]: walks to a world point of a map whose walls are unknown (the Condor tower).

Each step that is blocked is remembered as a wall, and the way is planned again (A*) around the walls met so far.
The walls are kept in a file of the session folder, so a second run starts with what the first one learned.
`maze.py mr32b12` walks to the door that leads to that map (see doors.py). The other doors are avoided.
Usage (with IE3_PLAY_SESSION set): maze.py -3 -17.6 400. Random battles are fled, which costs Prestige Points."""
import heapq
import json
import sys
import time

import ie3lib as m
from doors import doors
from walkxy import position, walk

HALF = 27  # world units from the centre to the edge of the largest map seen
STEPS = ((1, 0), (-1, 0), (0, 1), (0, -1))


def plan(start, goal, walls, reach):
    """Cells from start to goal by the shortest way that crosses no known wall, or None."""
    queue, cost, parent = [(0, start)], {start: 0}, {}
    while queue:
        _, cell = heapq.heappop(queue)
        if cell == goal:
            break
        for dx, dz in STEPS:
            after = (cell[0] + dx, cell[1] + dz)
            if max(abs(after[0]), abs(after[1])) > reach or (*cell, *after) in walls:
                continue
            new = cost[cell] + 1
            if new < cost.get(after, 1 << 30):
                cost[after], parent[after] = new, cell
                heapq.heappush(queue, (new + abs(after[0] - goal[0]) + abs(after[1] - goal[1]), after))
    if goal != start and goal not in parent:
        return None
    way = [goal]
    while way[-1] != start:
        way.append(parent[way[-1]])
    return way[::-1]


def straight(way, longest=4):
    """How many cells of the way go in the first direction, `longest` at most."""
    n = 1
    first = (way[1][0] - way[0][0], way[1][1] - way[0][1])
    while n + 1 < len(way) and n < longest and (way[n + 1][0] - way[n][0], way[n + 1][1] - way[n][1]) == first:
        n += 1
    return n


def add_wall(walls, a, b):
    walls.add((*a, *b))
    walls.add((*b, *a))


def close_doors(walls, goal_xz, to_cell, exits):
    """Doors other than the goal are walls: walking into one leaves the map."""
    for _, x, z in exits:
        if abs(x - goal_xz[0]) + abs(z - goal_xz[1]) <= 4:
            continue
        cx, cz = to_cell(x, z)
        for i in range(-1, 2):
            for j in range(-1, 2):
                for dx, dz in STEPS:
                    add_wall(walls, (cx + i, cz + j), (cx + i + dx, cz + j + dz))


def go(goal_xz, seconds, size):
    here = m.get_state()["map"]
    path = m.CTL.parent / f"maze_{here}_{size}.json"
    walls = set(map(tuple, json.loads(path.read_text()))) if path.exists() else set()

    def to_cell(x, z):
        return round(x / size), round(z / size)

    goal, missed, end, t0 = to_cell(*goal_xz), {}, "TIME", time.monotonic()
    close_doors(walls, goal_xz, to_cell, doors())
    while time.monotonic() - t0 < seconds:
        start = to_cell(*position())
        if start == goal:
            end = "THERE"
            break
        way = plan(start, goal, walls, HALF / size)
        if not way:
            end = "NO WAY"
            break
        n = straight(way)
        walk(way[n][0] * size, way[n][1] * size, 0.45, 12)
        now = m.get_state()["map"]
        if now != here:
            end = f"MAP {now}"
            break
        cell = to_cell(*position())
        if cell in way[:n]:
            i = way.index(cell)
            add_wall(walls, way[i], way[i + 1])
        elif cell != way[n]:  # slid along a wall: a wall only if it happens twice at the same place
            step = (way[0], way[1])
            missed[step] = missed.get(step, 0) + 1
            if missed[step] > 1:
                add_wall(walls, *step)
    path.write_text(json.dumps(sorted(walls)))
    return end


def main():
    args = sys.argv[1:]
    if args and args[0].startswith("mr"):
        points = [(x, z) for name, x, z in doors() if name == args[0]]
        if not points:
            sys.exit(f"no door to {args[0]} on this map: {doors()}")
        goal, rest = points[0], args[1:]
    else:
        goal, rest = (float(args[0]), float(args[1])), args[2:]
    end = go(goal, float(rest[0]) if rest else 100, float(rest[1]) if len(rest) > 1 else 1.5)
    x, z = position()
    print(end, f"({x:.1f}, {z:.1f})")


if __name__ == "__main__":
    main()
