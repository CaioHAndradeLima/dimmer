# dimmer

a display dimming app for windows with multi-monitor support.

**dimmer** is a no-frills program written in vanilla win32 with a minimal user interface. it lives in the system tray and uses virtually no resources. click the icon to see a list of monitors, and adjust your desired brightness.

the app works by applying a semi-transparent overlay on top of all other running programs. note that, by default, the operating system will place popup menus on top of this overlay. if this annoys you, you can select the `dim popups` option in the tray menu. it's not enabled by default because it's a gross hack that eats a few cpu cycles.

**dimmer** is also has very basic support for adjusting color temperature -- you can select 4000, 4500, 5000, 5500, or 6000 kelvin emulation. just like brightness, temperature can be changed on a per-monitor basis. 

# round gradient (vignette) mode — added in this fork

instead of dimming the whole screen evenly, each monitor can use a **round gradient**: the center stays clear and it gets darker toward the edges. open the tray menu → pick a monitor:

| menu item | what it does |
|---|---|
| **shape** | `whole screen` (original behavior), `round gradient (circle)`, or `round gradient (fit screen)` (an ellipse stretched to the screen's aspect ratio) |
| **brightness (darkest point)** | how dark the edges get. in round mode it can go fully black (`5%`), the center stays visible |
| **clear center size** | radius of the untouched middle, as % of the distance from center to corner |
| **gradient width** | how far the fade stretches. `10%` = hard edge, `100%` = very soft |
| **how fast it gets dark** | the curve inside the fade: `very fast` darkens right away, `linear` is even, `very slow` stays light until near the edge |

settings are saved per monitor in `%APPDATA%\dimmer\config.json`.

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
