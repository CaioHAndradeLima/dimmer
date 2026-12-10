# dimmer

a display dimming app for windows with multi-monitor support.

**dimmer** is a no-frills program written in vanilla win32 with a minimal user interface. it lives in the system tray and uses virtually no resources. click the icon to see a list of monitors, and adjust your desired brightness.

the app works by applying a semi-transparent overlay on top of all other running programs. note that, by default, the operating system will place popup menus on top of this overlay. if this annoys you, you can select the `dim popups` option in the tray menu. it's not enabled by default because it's a gross hack that eats a few cpu cycles.

**dimmer** is also has very basic support for adjusting color temperature -- you can select 4000, 4500, 5000, 5500, or 6000 kelvin emulation. just like brightness, temperature can be changed on a per-monitor basis. 

# round gradient mode (added in this fork)

instead of dimming the whole screen evenly, each monitor can use a **round gradient**: the center stays clear and it gets darker toward the edges. it is always centered and works well on ultrawide screens.

tray icon → pick a monitor →
- **round gradient** turns the mode on or off quickly
- **gradient settings (sliders)...** opens a window with live sliders:

| slider | what it does |
|---|---|
| **round gradient** (checkbox) | on = gradient, off = original whole-screen dim |
| **darkness at the edges** | how dark the darkest part gets (can go fully black, the center stays visible) |
| **clear center size** | size of the untouched middle. `100%` = reaches the top/bottom edge |
| **gradient width** | how far the fade stretches. small = hard edge, large = very soft |
| **how fast it gets dark** | the curve inside the fade. left = stays light longer, right = darkens quickly |
| **roundness** | `100%` = circle/ellipse … `0%` = square/rectangle |
| **stretch to screen** | `0%` = perfect circle, `100%` = stretched to the full screen width (good for ultrawide) |

changes apply while you drag and are saved per monitor in `%APPDATA%\dimmer\config.json`.

to preview settings without windows: `c++ -std=c++17 -O2 -Isrc scripts/preview.cpp -o build/preview && build/preview out.pgm 3440 1440 0.9 0.5 1.0 1.0 1.0 0.5`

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
