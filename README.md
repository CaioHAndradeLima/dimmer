# dimmer

a display dimming app for windows with multi-monitor support.

**dimmer** is a no-frills program written in vanilla win32 with a minimal user interface. it lives in the system tray and uses virtually no resources. click the icon to see a list of monitors, and adjust your desired brightness.

the app works by applying a semi-transparent overlay on top of all other running programs. note that, by default, the operating system will place popup menus on top of this overlay. if this annoys you, you can select the `dim popups` option in the tray menu. it's not enabled by default because it's a gross hack that eats a few cpu cycles.

**dimmer** is also has very basic support for adjusting color temperature -- you can select 4000, 4500, 5000, 5500, or 6000 kelvin emulation. just like brightness, temperature can be changed on a per-monitor basis. 

# layouts & profiles (added in this fork)

each monitor has one **layout** that combines whole-screen brightness, a centered **round gradient** (clear in the middle, darker toward the edges, works well on ultrawide screens) and color temperature. the two dims stack: brightness dims everything evenly, and the gradient adds extra darkness toward the edges.

tray icon → pick a monitor →
- **layout & profiles...** opens the layout window (changes apply live while you drag)
- **profiles** restores a saved profile onto that monitor (✓ = the profile the monitor currently matches)
- **brightness** / **temperature** are quick presets, same as the original app

| control | what it does |
|---|---|
| **profile** box + **restore / save / delete** | pick a saved profile to restore or delete it, or type a new name and press save to store the current layout (saving under an existing name asks before overwriting) |
| **export / import** | export writes the selected profile to a `.json` file you can share; import adds the profiles from such a file (it never overwrites yours) |
| **brightness (whole screen)** | dims the entire screen evenly |
| **edge darkness (round gradient)** | extra darkness at the edges. `0%` = gradient off (classic dimmer) |
| **clear center size** | size of the untouched middle. `100%` = reaches the top/bottom edge |
| **gradient width** | how far the fade stretches. small = hard edge, large = very soft |
| **how fast it gets dark** | the curve inside the fade. left = stays light longer, right = darkens quickly |
| **roundness** | `100%` = circle/ellipse … `0%` = square/rectangle |
| **stretch to screen** | `0%` = perfect circle, `100%` = stretched to the full screen width |
| **color temperature** | warm tint, from default to 4500k |
| **highlight an area** | keeps one rectangle/circle of the screen bright while the rest stays dimmed, e.g. a game's minimap. set its light, position (from the bottom-left corner), size, soft edge and roundness. saved in the profile |

**example, a profile for one game:** restore your normal profile, tick *highlight an area*, move it over the minimap, type a name such as `GTA VI` and press save. switch between the two from tray → monitor → profiles. the game must run in *borderless* / *windowed* mode; overlays can't draw over exclusive fullscreen.

everything (current layouts + profiles) is saved in `%APPDATA%\dimmer\config.json`. a profile is not tied to a monitor, so you can restore it onto any of them. configs from older versions are converted automatically.

to preview a layout without windows: `c++ -std=c++17 -O2 -Isrc scripts/preview.cpp -o build/preview && build/preview out.pgm 3440 1440 0.9 0.5 1.0 1.0 1.0 0.5 0.3`

# building

- **visual studio 2022** (with "desktop development with c++"): open `src\dimmer.sln`, choose `Release` / `x86`, build. output: `src\Release\dimmer.exe`.
- **from macos/linux**: install mingw-w64 (`brew install mingw-w64`) and run `scripts/build-mingw.sh`. output: `build/dimmer.exe`.
- **github actions**: every push builds `dimmer.exe`, downloadable from the run's *artifacts* section.

# screenshot

it works like this:

![dimmer screenshot](https://raw.githubusercontent.com/clangen/clangen-projects-static/master/dimmer/screenshots/screenshot.png)

# installation

download, unzip, and run! no installation or additional runtimes required.

# license

standard 3-clause bsd. do whatever you want with it, just don't blame me if it breaks something.
