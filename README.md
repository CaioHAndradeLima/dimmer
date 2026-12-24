# dimmer

a display dimming app for windows with multi-monitor support.

**dimmer** is a no-frills program written in vanilla win32 with a minimal user interface. it lives in the system tray and uses virtually no resources. click the icon to see a list of monitors, and adjust your desired brightness.

the app works by applying a semi-transparent overlay on top of all other running programs. note that, by default, the operating system will place popup menus on top of this overlay. if this annoys you, you can select the `dim popups` option in the tray menu. it's not enabled by default because it's a gross hack that eats a few cpu cycles.

**dimmer** is also has very basic support for adjusting color temperature -- you can select 4000, 4500, 5000, 5500, or 6000 kelvin emulation. just like brightness, temperature can be changed on a per-monitor basis. 

# layers & profiles (added in this fork)

each monitor has one **layout**: a stack of **layers** plus a color temperature. the bottom layer is the whole screen. every other layer covers an area that you draw on the screen, like a screenshot selection. each layer has its own full settings, and inside its area it *replaces* the look of the layers below, so it can be lighter or darker than its surroundings.

tray icon → pick a monitor →
- **layout & profiles...** opens the layout window (changes apply live while you drag)
- **profiles** restores a saved profile onto that monitor (✓ = the profile the monitor currently matches)
- **brightness** (of the whole-screen layer) / **temperature** are quick presets, same as the original app

| control | what it does |
|---|---|
| **profile** box + **restore / save / delete** | pick a saved profile to restore or delete it, or type a new name and press save. a profile stores all the layers (saving under an existing name asks before overwriting) |
| **export / import** | **Export...** opens a menu: export the selected profile, or **all profiles** at once, to a `.json` file anywhere (to share, or to keep as a backup). **Import...** adds the profiles from such a file; if a profile with the same name but different settings exists, it asks whether to replace it or keep both |
| **backups** | dimmer keeps automatic backups in `%APPDATA%\dimmer\backups` (Export... → *Open the backups folder*, or *Get profiles back from an automatic backup...*): one per day, `last-saved.json` after every profile change, and a copy whenever another program changed the settings file |
| **add area / change area** | draw or adjust a layer's area: drag to draw, drag the edges or the inside to adjust, arrow keys move by 1 pixel (with shift: resize), enter or double-click = done, esc = cancel. dimming is off meanwhile so you can see dark parts |
| **duplicate / delete / move up / move down / name / visible** | manage the layers. the top one wins where they overlap |
| **color temperature** | warm tint, from default to 4500k. applies to the whole monitor |

settings of each layer:

| control | what it does |
|---|---|
| **brightness** | dims the whole layer evenly |
| **edge darkness** | extra darkness toward the layer's edges (round gradient). `0%` = gradient off |
| **clear center size** | size of the untouched middle. `100%` = reaches the closest edges |
| **gradient width** | how far the fade stretches. small = hard edge, large = very soft |
| **how fast it gets dark** | the curve inside the fade. left = stays light longer, right = darkens quickly |
| **gradient roundness** | `100%` = circle/ellipse … `0%` = square/rectangle |
| **gradient stretch** | `0%` = perfect circle, `100%` = stretched to the layer's shape |
| **area corners** | `0%` = square corners, `100%` = circle/capsule (not for the whole screen) |
| **area soft edge** | how gradually the area blends into its surroundings (not for the whole screen) |

**example, a profile for one game:** restore your normal profile, press *add area*, draw a box around the minimap, press enter, type a name such as `GTA VI` in the profile box and press save. switch between the two from tray → monitor → profiles. run the game in *borderless* / *windowed* mode; overlays may not show over exclusive fullscreen.

everything (current layouts + profiles) is saved in `%APPDATA%\dimmer\config.json`. a profile is not tied to a monitor, so you can restore it onto any of them. configs from older versions are converted automatically. the file is written safely (a crash cannot leave it half-written); if it is ever damaged, dimmer loads the newest good backup and tells you.

**the dimming keeps itself on.** windows can quietly drop or hide the dimming (sleep, a screen turning off and on, a game changing resolution or putting its own full-screen window on top, a graphics driver reset, explorer restarting) and it used to stay off until you changed a setting. dimmer now checks every two seconds and puts it back, along with the color temperature if windows reset it. if dimming is off on purpose (middle-click on the tray icon toggles it), the tray tooltip says so.  exclusive full-screen games draw past every window, so use borderless/windowed full screen in them.

**the log.** tray menu → *open log folder* (`%APPDATA%\dimmer`). `dimmer.log` records every start and exit, the screens, repairs, and every 10 minutes the memory and windows resources in use (to spot leaks). if dimmer crashes it writes what failed with a stack trace (function names come from `dimmer.pdb`, installed next to `dimmer.exe`) and a `crash-*.dmp` file; if it stops responding for 30 seconds it writes where it is stuck. a run that ended without a word (killed, or a crash windows does not let a program report) is noticed at the next start, which also copies what the windows event log says about it. when something goes wrong, send `dimmer.log` (and the newest `.dmp` file if there is one).

**only one copy runs.** starting dimmer closes any other copy, whatever its version or folder, and dimmer also closes an older copy that starts later (for example an old `dimmer.exe` in your startup folder) and shows a notice with its path. two copies used to dim twice and overwrite each other's profiles.

to preview a layout without windows: `c++ -std=c++17 -O2 -Isrc scripts/preview.cpp -o build/preview && build/preview out.pgm 3440 1440 0.9 0.5 1.0 1.0 1.0 0.5 0.3`

# building

- **visual studio 2022** (with "desktop development with c++"): open `src\dimmer.sln`, choose `Release` / `x86`, build. output: `src\Release\dimmer.exe`.
- **from macos/linux**: install mingw-w64 (`brew install mingw-w64`) and run `scripts/build-mingw.sh`. output: `build/dimmer.exe`.
- **github actions**: every push builds `dimmer.exe`, downloadable from the run's *artifacts* section.

# screenshot

it works like this:

![dimmer screenshot](https://raw.githubusercontent.com/clangen/clangen-projects-static/master/dimmer/screenshots/screenshot.png)

# installation

download `dimmer-setup.exe` from the [releases page](https://github.com/CaioHAndradeLima/dimmer/releases) and run it. to update, do the same with the newer one: it closes the running dimmer, replaces it and keeps your profiles. no administrator rights needed.

windows may warn about an unknown publisher because the file isn't signed: *more info* → *run anyway*.

prefer no installer? `dimmer-portable.zip` has just the program: exit dimmer, unzip and run.

to publish a new version: change `version` in `src/TrayMenu.cpp`, then push a matching tag (`git tag v0.8 && git push origin v0.8`). github builds, tests and publishes it.

# license

standard 3-clause bsd. do whatever you want with it, just don't blame me if it breaks something.
