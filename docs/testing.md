# Testing

```sh
pip install ziglang pillow PySide6 "unicorn>=2"
python build.py
python build.py --fake30
```

| | What it runs |
|---|---|
| `python tests/test_unit.py` | the very file for the car, in an ARM emulator |
| `python tests/test_page.py` | the example's page |
| `python tests/test_graph30.py` | [core/graph30.c](../core/graph30.c), which drives the filters of an IHU 3.0, on the PC; with [core/plane.c](../core/plane.c) the first picture after the start, and what is tried before it stays; and [core/direct.c](../core/direct.c), which draws straight into the display |
| `python tests/test_h264.py` | whether a picture is understood the same by its lengths and by its start codes, on the PC |
| `python tests/test_trace.py` | [core/trace.c](../core/trace.c), the `[path]` lines in the log of an IHU 3.0, and whether [tests/path.py](../tests/path.py) can read them |
| `python tests/test_a9.py` | whether the build notices an instruction that the processor of an IHU 3.0 lacks |
| `python tests/test_speed.py` | how much the program does for each picture |
| `python tests/test_memory.py` | memory leaks and memory that is used wrongly, with Valgrind: the map's decoder, the parsers and the log's text. Needs Linux, or Podman or Docker |

They show that the program does the right thing with the stand-ins, not that a car behaves like those.

## The stories

`test_unit.py` has stand-ins for Windows CE, Qt, the decoder, `DiPO.exe`, the car's menu and the iPhone. Each story is a run of its own; all of
them take several minutes. A single one, with the program's log:

```sh
python tests/test_unit.py tile -v
```

Those that end in `_30` are for an IHU 3.0. `build.py --fake30` makes the program for them, with a stand-in for `core/graph30.c`. That file has
`test_graph30.py`, which runs it as ARM code where qemu-arm or Docker is there, and as x86 code on Windows and Linux.

It can test your own app as well, if that has the example's window and kept the names of the page's properties and commands:

```sh
python build.py --app path/to/MyApp
python build.py --app path/to/MyApp --fake30
APP_PKG=path/to/MyApp/build/pkg python tests/test_unit.py
```

If your page is not made for an IHU 3.0, the `_30` stories fail, as the app leaves such a unit alone.

## Speed

`test_speed.py` counts what the program does for each picture (code run, bytes copied, OpenGL calls, redraws, wake-ups) and for each second without
one, and fails if that is more than noted in [tests/speed.json](../tests/speed.json). The counts are the same on every PC. If more work is worth it,
or you made it less, run it with `--accept` and commit `speed.json`. Another version of the compiler can change the counts too; they are noted with
ziglang 0.17.1.

It does not show pictures a second or the delay in a car. Look at the `[speed]` and `[delay]` lines of a [log from the car](#logs-from-the-car) for that.

To have it run before each push (about half a minute): `git config core.hooksPath .githooks`

## Logs from the car

Make a folder on a USB stick with the name that the app gives as `stick_logs` (`CarPlay-logs` in the example), and leave the stick in the car. Every ten
seconds, while no iPhone or adapter is plugged in, it gets what is new: `view-NNNN.log` of this run and of up to nine before it, and as `shared-<date>-<time>-….log` the older runs from the folder
that all apps share, also those of an earlier version of the app. The same run can be there under both names. What the stick has already is not written
again. The unit forgets the oldest run at each start, so have the stick in it from the first one.
