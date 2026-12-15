# Scripted input

`ponderosa --script FILE [--settings SETTINGS] [--tiles DIR] [--width W --height H] [--east M --north M ...]` runs the
interactive loop with no window. Each line of the script becomes a Strata event (`strata_push_event`) that the same
event handling as the real window reads, so what a key or click does here is what it does for a player. Frames are
fixed at 1/60 s, so a run does not depend on how fast the machine is, and nothing is drawn (a scripted frame checks
what the loop does, not how it looks; `--screenshot` renders do that).

`--settings FILE` is read but never written, and a script run never touches the settings of whoever runs it: without
the option it starts from the defaults. A file with only `last_*` lines starts "where you left off", one with
`markN_*` lines holds bookmarks (see `tests/script/*.settings`). The program prints the final state as one line of
JSON and exits 1 if an `expect` failed (each failure is described on stderr), or if the program ended before the
script did (Esc on the start screen, for example), and 2 for a script that does not parse.

Like the window, a run begins on the start screen, unless `--east`, `--north`, `--yaw`, `--pitch` or `--fly` is
given: those start in play, where the options say.

## Lines

`[TIME] STEP`, `#` starts a comment. TIME is a frame (`30`), milliseconds (`1500ms`) or frames after the previous
step (`+30`). A line without TIME happens on the same frame as the line before. Steps on a frame run in order,
each after the events before it were handled; frame N's movement happens after its steps.

| step | does |
|---|---|
| `key NAME` | press and release; `shift+m` holds shift around it |
| `down NAME`, `up NAME` | hold a key (movement keys, shift) / let go |
| `type TEXT` | text input, a character at a time (the street search reads this) |
| `click X Y [BUTTON]` | move the mouse and click, in pixels |
| `click place N` | click landmark N (from 1) on the large map |
| `click row N` | click row N (from 0) of the start screen's list |
| `click map FX FY` | click a spot on the map that is up (the start screen's or the large map), as fractions (0 to 1) of it |
| `move X Y`, `wheel Y` | mouse move, scroll |
| `pad axis NAME V` | set a controller stick or trigger (`leftx lefty rightx righty lt rt`; sticks -1 to 1, up and left negative, triggers 0 to 1) until the next `pad axis` |
| `pad button NAME`, `pad down NAME`, `pad up NAME` | a controller button, tapped for a frame, or held and let go (`a b x y lb rb back start ls rs dpup dpdown dpleft dpright`) |
| `pad connect [NAME]`, `pad disconnect` | plug a controller in (the status line says so) or out |
| `expect FIELD ...` | check the state (below) |
| `dump` | print the state as JSON now |
| `quit` | close the window |

Key names: `a`-`z`, `0`-`9`, `enter`, `esc`, `backspace`, `delete`, `tab`, `space`, `slash`, `minus`, `equals`,
`lbracket`, `rbracket`, `comma`, `period`, `pageup`, `pagedown`, arrows (`left`, `up`, ...), `ctrl`, `shift`.

`expect FIELD VALUE` (numbers within 0.001, otherwise exact), `FIELD != VALUE`, `FIELD ~ TEXT` (contains), `FIELD !~ TEXT` (does not contain),
`FIELD < N`, `FIELD > N`, `FIELD near N TOLERANCE`.

Fields: `frame screen searching query rows row_count picked picked_label east north yaw pitch height from_start_m mode
time panel minimap hud mouse_held walk_active walk_stop walk_next walk_count place_sel place_count nearest_place nearest_place_m
street status status_visible settings_undo start_undo bookmarks panel_query panel_rows panel_row panel_undo settings walk_speed fly_speed view_radius fov
sensitivity invert_look pad`.

`pad` is the name a `pad connect` gave, empty with none connected. A controller step feeds the same code the real controller does
(`app/gamepad.h`): the sticks are read each frame, and a button press becomes the key press it stands for, handled with the next
frame's events, so check its result a frame later. `screen` is `start` or `play`. `rows` is the start screen's list, every label joined with ` | `, and `picked` the chosen
row from 0 (`picked_label` its label); while the street search is open it is the matching streets. `east` and `north` are
metres from the map's usual start, `from_start_m` the distance from where R goes, `mode` is walk or fly, `panel` is
none, help, bigmap, places, streets or bookmarks (`panel_query`, `panel_rows` joined with ` | `, `panel_row` the chosen row from 0 and `panel_undo` describe the last two), `walk_stop` is the guided walk's stop from 0 (-1 when there is none), `walk_next` the landmark it heads for, `street` is the
named street within 60 m, `status` is the last message shown, and `settings` is what would be saved (a scripted run
does not save it): the settings file, on one line.

## Running them

The scripts in `tests/script/` run under `ctest` against `build/tiles` (`script_NAME`). Comment lines at the top of a
script set up its run:

- `# args: --east 0 --north 0` adds program options.
- `# tiles: named` runs on a copy of the tiles that also has the start screen's landmarks (`data/start-landmarks.csv`) and whose manifest names three streets and gives them roads
  (`tests/script/named_tiles.cmake`), because the small tile set `ponderosa build` writes has neither, and the Places panel,
  guided walk, large-map landmarks, street search and "Bookmark N near STREET" need them.
- `NAME.settings` beside `NAME.script` is passed as `--settings`.
