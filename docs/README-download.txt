Ponderosa: a 3D map of Fort Collins, Colorado

Walk or fly anywhere in Fort Collins, built only from open map, elevation and lidar data. Nothing to install.

To run it:
  1. Unzip this folder first (right-click the zip, "Extract All"). It will not run from inside the zip.
  2. Open the ponderosa folder and double-click ponderosa.exe. Keep the tiles folder beside it.

Windows may show "Windows protected your PC". That is because the program is new and not code-signed, which costs
money. Click "More info", then "Run anyway". The program does not connect to the internet or send anything anywhere;
everything it shows is in the tiles folder.

Each launch opens on a map of the whole city: Enter continues where you left off, S starts at Old Town, 1 to 9 pick a
landmark, "/" searches the street names, and a click on the map starts there. Then you are on foot. Press F to fly. The
map loads around you as you move. Press H for the controls at any time. To quit, press Esc (it frees the mouse), then Esc again.

Your speed, view distance and other settings are saved in %APPDATA%\ponderosa\settings.txt (paste that into the
Explorer address bar). Delete the file to start fresh. Screenshots (P) are saved in the folder you ran it from, normally the ponderosa folder.

Controls
  W A S D          move
  Mouse or arrows  look
  Shift            go faster (four times flying)
  Mouse wheel      slower or faster (Page Up and Page Down too)
  - and =          shorter or longer view
  , and .          mouse sensitivity
  9 and 0          field of view
  I                invert the mouse
  Z                hold to zoom
  Space            jump; in the air, climb
  F                fly, and F again to land
  E or Space       climb while flying
  Q or Ctrl        descend while flying
  [ and ]          time of day
  1 2 3 4          dawn, noon, dusk, night
  R                back to the start; R again straight away goes back to where you were
  P                save a screenshot
  B                save this spot as a bookmark (it is listed on the start screen)
  M                show or hide the corner map; Shift+M opens it large, and a click on it goes there
  G                list the landmarks: a number key, a click or Enter goes to one
  T                guided walk through the landmarks; T again skips one, Shift+T stops
  Tab              hide the status panel
  Backspace        put every setting back to its default; press it again straight away to undo
  H                show or hide the controls
  Esc              free the mouse (click to take it back); Esc again quits

It needs a graphics card with OpenGL 4.5, which most PCs from the last decade have. A longer view costs frames: if
it stutters, press - a few times.

Source code and how it is built: https://github.com/Preponderous-Software/ponderosa

See NOTICE.txt for the data licences. Map data is (c) OpenStreetMap contributors under the Open Database License.
Elevation and lidar data are courtesy of the U.S. Geological Survey.
