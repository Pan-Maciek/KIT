# Advent of Code 2026 in kit

Solutions live in this directory. Each program reads its puzzle input from stdin.

## Day 1: Dusty Shed

- Puzzle: https://adventofcode.com/2026/day/1
- Solution: [`day01.kit`](day01.kit)

The program counts each ID with `Counter<Int>` from `kit.collection`, looks up
the three most and three least common IDs with `topK`/`bottomK`, and prints
their products for Part 1 and Part 2.

```sh
kit run examples/aoc-2026/day01.kit < inputs/day01.txt
```

Example input:

```text
57
57
55
57
76
78
57
45
43
78
43
76
43
78
57
45
57
76
43
43
76
```

```text
$ kit run examples/aoc-2026/day01.kit < example.txt
Part 1: 186276
Part 2: 193050
```

## Day 2: Fulminating Farmland

- Puzzle: https://adventofcode.com/2026/day/2
- Solution: [`day02.kit`](day02.kit)

The program tracks the robot's current waypoint color (red, orange, yellow,
green, blue, violet, repeating with period 6) and adds the forward distance to
the next requested color for each instruction (Part 1). For Part 2 it counts
the available colors and observes that the greedy arrangement always groups
all instructions of each color into blocks ordered `r, v, b, g, y, o`, so the
distance follows directly from the six counts.

```sh
kit run examples/aoc-2026/day02.kit < inputs/day02.txt
```

Example input:

```text
obbvb
```

```text
$ kit run examples/aoc-2026/day02.kit < example.txt
Part 1: 16
Part 2: 25
```

## Day 3: Foggy Forest

- Puzzle: https://adventofcode.com/2026/day/3
- Solution: [`day03.kit`](day03.kit)

The program parses the forest map into a flat tree grid and checks the four
corners of every square. Part 1 counts grid-aligned squares; Part 2 enumerates
each square by its bounding box and edge split, covering all rotations.

```sh
kit run examples/aoc-2026/day03.kit < inputs/day03.txt
```

Example input:

```text
#...#
.....
.....
.....
#...#
```

```text
$ kit run examples/aoc-2026/day03.kit < example.txt
Part 1: 1
Part 2: 1
```

## Day 4: Perilous Pier

- Puzzle: https://adventofcode.com/2026/day/4
- Solution: [`day04.kit`](day04.kit)

The program finds the shortest instruction period for each barcode by trying
periods in order and checking that known colors sharing a residue class agree.
Part 2 removes the newlines first and runs the same search on the single giant
barcode.

```sh
kit run examples/aoc-2026/day04.kit < inputs/day04.txt
```

Example input:

```text
rgbrgbrgbr
?rv
o??v???y
??bg?v??
??b?????
???
```

```text
$ kit run examples/aoc-2026/day04.kit < example.txt
Part 1: 16
Part 2: 29
```

## Day 5: Rhythmic Factory

- Puzzle: https://adventofcode.com/2026/day/5
- Solution: [`day05.kit`](day05.kit)

The program models each microwave button with a `Button` trait, then runs a
three-step breadth-first search from `0` (Part 1). For Part 2 it runs a full
breadth-first search over the 0–9999 screen range, treating any button result
above 9999 as a no-op.

```sh
kit run examples/aoc-2026/day05.kit < inputs/day05.txt
```

Example input:

```text
[9] [*9] [/2] [1->9] [oct] [bksp]
```

```text
$ kit run examples/aoc-2026/day05.kit < example.txt
Part 1: 4268
Part 2: 35332647
```

## Day 6: Obscured Airfield

- Puzzle: https://adventofcode.com/2026/day/6
- Solution: [`day06.kit`](day06.kit)

The program reconstructs the square grid from its adjacency graph. Part 1 uses
BFS distances from two adjacent corners to find the middle light; Part 2 tries
the eight grid orientations to align lights `1`, `2`, and `3` with the given
coordinates, then reads off light `2026`.

```sh
kit run examples/aoc-2026/day06.kit < inputs/day06.txt
```

Example input:

```text
7-8
6-9,8
1-4,6
5-7,6,2
9-2,4
3-1
8-3
```

```text
$ kit run examples/aoc-2026/day06.kit < example.txt
Part 1: 6
```

## Day 7: Lava Flows

- Puzzle: https://adventofcode.com/2026/day/7
- Solution: [`day07.kit`](day07.kit)

The program propagates coordinate constraints for `SHOVEL` (Part 1). For `X`
(Part 2), it compresses translation-connected locations and solves the
resulting midpoint equations with modular Gaussian elimination.

```sh
kit run examples/aoc-2026/day07.kit < inputs/day07.txt
```

Example input:

```text
A is at 10606,13707
B is +17,-161 from A
C is -91,+60 from D
E is at 10379,13888
G is +0,-0 from H
SHOVEL is between F and C
F is at 9960,13817
D is between E and B
```

```text
$ kit run examples/aoc-2026/day07.kit < example.txt
Part 1: 10185,13797
```

## Day 8: Word Pass

- Puzzle: https://adventofcode.com/2026/day/8
- Solution: [`day08.kit`](day08.kit)

The program extends the seed for Part 1. Part 2 jumps to index 100000000000000+
by locating the extension step containing the index, then tracing the copied
character back through earlier steps without materializing the giant string.

```sh
kit run examples/aoc-2026/day08.kit < inputs/day08.txt
```

Example input:

```text
Seed: abcde
Password start: 60
Password length: 8
```

```text
$ kit run examples/aoc-2026/day08.kit < example.txt
Part 1: dceacbed
Part 2: edebcaac
```

## Day 9: Peaceful Parlor

- Puzzle: https://adventofcode.com/2026/day/9
- Solution: [`day09.kit`](day09.kit)

The program models each tile by a bitmask of possible shapes and propagates
adjacent connection constraints (Part 1). For Part 2 it contracts fixed traces
into mandatory links, then backtracks over remaining tile domains with AC-3
propagation and union-find cycle pruning to find the single closed loop.

```sh
kit run examples/aoc-2026/day09.kit < inputs/day09.txt
```

Example input:

```text
...#..
......
F...F.
L..7..
......
...#..
```

```text
$ kit run examples/aoc-2026/day09.kit < example.txt
Part 1: 290521
Part 2: 662985
```

## Day 10: Icy Expanse

- Puzzle: https://adventofcode.com/2026/day/10
- Solution: [`day10.kit`](day10.kit)

For Part 1, each region runs BFS distances between robots and shelters and a
bitmask assignment DP. Part 2 models each robot's disconnected maze component
as a DFA and runs A* over the packed product state using each robot's distance
to its shelter as an admissible heuristic.

```sh
kit run examples/aoc-2026/day10.kit < inputs/day10.txt
```

Example input:

```text
###################
#@#...#@....#@....#
#.#.#.#.###.#.#####
#...#.#.#.#.#.#...#
#.#####.#.#.#.#.#.#
#....S#...#S#...#S#
###################

#########################
#@..#.#@....#@..#.#@....#
#.###.#.#####.#.#.#####.#
#.....#.#...#.#.#.#.#...#
#####.#.#.###.###.#.#.###
#....S#....S#....S#....S#
#########################

#########################
#@..#...#@....#.#@......#
#.#.#.#.#.#####.#.#.#####
#.#...#.#.#.....#.#.....#
#.#######.#.###.#.#####.#
#...#...#.#...#.#.#...#.#
#.#.#.###.###.#.#.###.#.#
#.#....S#.....#S#...#..S#
#########################
```

```text
$ kit run examples/aoc-2026/day10.kit < example.txt
Part 1: 48384
Part 2: 11424
```

## Day 11: Sprawling Warehouse

- Puzzle: https://adventofcode.com/2026/day/11
- Solution: [`day11.kit`](day11.kit)

The program runs the accumulator program from `2026` for Part 1. Part 2 walks
the instructions backwards, maintaining unions of sorted input intervals that
produce the target item and applying the conditional affine maps in reverse.

```sh
kit run examples/aoc-2026/day11.kit < inputs/day11.txt
```

Example input:

```text
acc = acc + 48 if acc < 460
acc = 1538 - acc
acc = 2109 - acc if acc > 1055
acc = acc + 513
acc = acc + -8 if acc > 1554
acc = 3937 - acc
acc = 4773 - acc if acc > 2385
acc = acc + 1 if acc > 2380
acc = 4765 - acc if acc < 2382
acc = acc + -1 if acc < 2384
acc = 4769 - acc if acc < 2385
acc = acc + -359
```

```text
$ kit run examples/aoc-2026/day11.kit < example.txt
Part 1: 3545
Part 2: 40
```

## Day 12: Unfathomable Workshop

- Puzzle: https://adventofcode.com/2026/day/12
- Solution: [`day12.kit`](day12.kit)

The program summarizes each room type at each expansion level by a 4×4
distance matrix between its four central doorways. Expanding a room composes
the 19×19 child-block matrices on a graph and runs Dijkstra from each parent
doorway. After nine levels, the answer is room `T`'s west-to-east distance.

```sh
kit run examples/aoc-2026/day12.kit < inputs/day12.txt
```

Example input is the four-room example from the puzzle statement; the
expected answer is `19472200`.

## Verifying solutions

`verify.sh` automatically discovers every `dayNN.kit` and runs it against the
example cases in `tests/dayNN/*.in`, comparing stdout with the matching `.out`
file. When `inputs/dayNN.txt` has been downloaded, it also checks the full
output against `answers/dayNN.txt`.

```sh
./examples/aoc-2026/verify.sh       # verify all days
./examples/aoc-2026/verify.sh 1     # verify selected day(s)
```

To add a new day:

1. Add `dayNN.kit` reading its puzzle input from stdin.
2. Add an example input/output pair under `tests/dayNN/` (one or more
   `NAME.in` and `NAME.out` files).
3. Add the expected full-input output as `answers/dayNN.txt`.
4. Download the input with `fetch-input.sh` and run `verify.sh`.

## Downloading inputs

Puzzle inputs are tied to your Advent of Code account, so you need the
`session` cookie from a logged-in browser on https://adventofcode.com/.

The included `fetch-input.sh` script downloads an input into `inputs/` and
reuses the cached file unless `--force` is passed. It reads the cookie from the
`AOC_SESSION` environment variable and defaults to year 2026:

```sh
export AOC_SESSION='...' # value of the `session` cookie from adventofcode.com
./examples/aoc-2026/fetch-input.sh 1
kit run examples/aoc-2026/day01.kit < examples/aoc-2026/inputs/day01.txt
```

You can find the cookie in your browser's developer tools under Cookies for
`adventofcode.com`. Alternatively, the Python
[`advent-of-code-data`](https://github.com/wimglenn/advent-of-code-data)
package (`pip install advent-of-code-data`) offers `aocd 2026 1` after saving
your token to `~/.config/aocd/token`.

Puzzle inputs, example test cases, and answers under `inputs/`, `tests/`, and
`answers/` are git-ignored.
