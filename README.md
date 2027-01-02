# King Of The Hill Timer and Game Box

Firmware for a Raspberry Pi Pico game box for airsoft/paintball/nerf games. It runs a King of the Hill timer and several objective games (bomb defusal, safe cracking), using an OLED screen, an LED rope pole, a buzzer, an indictor led, a numpad, and a knob (potentiometer). There is also a power bank thrown inside the enclosure which is wired to a power switch and usb port, allowing charging and programming.

## Video of Nerf game featuring the timer ##
[![Nerf game featuring the timer](https://img.youtube.com/vi/ahBiZuCHP-w/hqdefault.jpg)](https://youtu.be/ahBiZuCHP-w)

![Koth Timer setup up in field](Pictures/Koth-timer-in-field.png)

## Talk and Defuse Mode ##
![Bomb Setup with no footswitches or large led bar pole.](Pictures/talk-and-defuse.jpg)
![Top of bomb showing LED BAR](Pictures/talk-and-defuse-led-bar.jpg)

## Hardware

| Part | Pin(s) | Notes |
|---|---|---|
| Raspberry Pi Pico (RP2040) | | |
| SSD1309 OLED, 128x64, I2C | GP4 (SDA), GP5 (SCL) | Address `0x3C` - SSD1306 OLEDs also supported |
| WS2812 LED rope | GP3 | 70 LEDs used (`NUM_LEDS`) - Black PCB 1M 144leds/m IP65 (with silicone coating for protection)|
| Generic 4x3 matrix numpad (7pins)| Rows GP15, GP16, GP18, GP19; Cols GP20, GP21, GP22 | No diodes needed |
| Potentiometer (knob) | GP26 / ADC0 | 270° pot |
| Active buzzer | GP7 | Driven by PWM for volume/tone |
| Green indicator LED | GP14 | Mirrors beeps, key presses |
| Blue team button | GP2 | Active low, internal pull-up - Metal Footswitch with common 16mm dia circular aviation plug |
| Red team button| GP6 | Active low, internal pull-up - Metal Footswitch with common 16mm dia circular aviation plug |
| Enter button | GP17 | Active low, internal pull-up |
| Boot button | GP12 | Enters the USB bootloader |

## Controls

- **Knob**: on a menu item that has a value, turning the knob changes it directly (the value blinks while the knob controls it).
- **Numpad digits**: on a number value, type a new value and press **Enter** to save it. `*` deletes a digit (cancels when empty) and `#` cancels. Values are kept within the setting's range and rounded to its step (e.g. BOMB TIME 45 saves as 50).
- **`*` / `#`**: move up / down in menus.
- **Enter**: select, and confirm in games. `0` is only ever a digit (or Safe Pick's TRY key).

Menus show no controls line: the controls are marked on the box.

## Game modes

- **Classic KOTH**: after a 10 s countdown, teams hold their foot switch to capture. First to reach WIN TIME wins. If ROUND TIME runs out, overtime starts: the losing team keeps it alive by capping, and each lead change shortens the overtime window. The LED rope shows each team's progress from the centre outwards.
- **Bomb Defuse**: one player arms the bomb by typing the arm code, then the other team must type the defuse code before the timer runs out. Beeps speed up as time runs out, and drop to a quieter HIGH tone after the first 10 s to protect the defuser's ears. Options: code lengths, bomb time, SHOW TIME (show the countdown), and **(Trouble in Terrorist Town)TTT MODE**, where the knob sets the bomb time while arming and longer bombs beep quieter, with a longer defuse code (4 digits at the shortest time up to 32 at the longest, whatever CODE LEN is set to) and a short silent start.
- **Safe Pick**: turn the knob to find a hidden number, guided by beeps and the LED rope (faster beeps and blue flashes as you get closer). Press `0` to try; a wrong try locks you out for 5 s. Crack the set number of ROUNDS as fast as you can.
- **SAFE+BOMB**: the bomb is armed immediately. Crack the safe, then type the defuse code, all before the bomb goes off.
- **TALK & DEFUSE**: a team game where the defuser sees the bomb and the experts read the manual (see [Talk & Defuse manual](#talk--defuse-manual)). Solve the modules (Wires, Button, Code, Dial, Radio) one at a time. TRIAL adds a time penalty per mistake; 3 STRIKES has a bomb timer and explodes on the third mistake. In both, the bomb beeps once every 5 s. MODULES picks EACH (one of every type), a single type for testing, or 1-10 random modules.
- **System**: numpad, LED rope and green LED tests, beeper settings (TEST BEEP, VOLUME, TONE, EAR VOL, SOUND on/off), enter bootloader. EAR VOL (default 30) caps the sound level in SAFE+BOMB and Talk & Defuse, where your head is next to the box; the knob sets it and Enter plays a beep at that level.

Menu settings are kept in RAM and reset to their defaults at power-off.

## System Settings ##

Under the settings submenu, there are various functions for testing hardware and for entering the bootloader.

## Hidden key combos

| Combo | Effect |
|---|---|
| Hold `0` while powering on | Starts with VOLUME at 1% (two extra green LED blinks confirm it) |
| Hold `ENTER` + `*` + `#` | Enters the USB bootloader |

## Adjusting settings and defines

Everything tunable is a `#define` near the top of [koth-timer.cpp](koth-timer.cpp), grouped by section with comments: pins, pot deadzones/smoothing, beeper volumes and tones, and per-game limits, defaults and timings (e.g. `DEFAULT_ROUND_TIME`, `BOMB_TIME_MAX_SECONDS`, `SAFE_TOLERANCE`). Change the value and rebuild.

Menu-editable settings are a `configured_*` variable plus a `MenuValue` entry in `menu_value()` giving its min, max, step and unit. Keep menu labels and values within 16 characters (the display is 16 x 8 characters).

## Adding a game mode

1. Add the mode to `enum class GameMode`.
2. Add `MenuItemID`s for its START action and any settings, with `configured_*` variables and `menu_value()` entries.
3. Build a `MenuItem` array and `MenuScreen` for it, and add it to `main_menu_items`.
4. In the `ACTION` handler, set `active_mode` and a start-request flag for your START item.
5. Write the game's state (a struct with a phase enum) and its `start_`, `update_`, `draw_`, LED render and sound functions, then call them from the main loop alongside the existing modes (search for `GameMode::SAFE` to find each spot).

## Talk & Defuse manual

The experts' rules are in [MANUAL.md](MANUAL.md), with a printable copy in [MANUAL.pdf](MANUAL.pdf) (one module per page). Print the PDF for the experts.

After changing MANUAL.md, rebuild the PDF from the repo folder:
```
python tools/manual_pdf.py
```
It needs Python and Chrome or Edge (found automatically). The rules in MANUAL.md must match the firmware: each module's rule function in [koth-timer.cpp](koth-timer.cpp) (`wires_solve`, `button_solve`, `code_solve`, `dial_solve`) says to keep them in step.

## Building

1. Install [VS Code](https://code.visualstudio.com/) and the **Raspberry Pi Pico** extension. It downloads the Pico SDK (2.3.0), toolchain and picotool.
2. Clone with submodules (the `pico-oled` display library):
   ```
   git clone --recurse-submodules https://github.com/AlbertPhan/koth-timer
   ```
3. Open the folder in VS Code and use the extension's **Compile Project** (or run `ninja -C build`).
4. Flash `build/koth-timer.uf2`: enter the bootloader (Boot button, the hidden combo, ENTER BOOT in the System menu) and copy the file to the `RPI-RP2` drive, or use the extension's **Run Project**, or the auto flasher below.

### Auto flasher (Windows)

`auto-pico-flasher.py` copies `build/koth-timer.uf2` onto every Pico that shows up in bootloader mode, so you don't have to drag the file each time.

1. Install [Python](https://www.python.org/) 3. The first run installs `pywin32` itself.
2. Run it from the repo (or double-click it) and leave it open:
   ```
   python auto-pico-flasher.py
   ```
3. Put a Pico in bootloader mode. The script flashes it, waits for it to reboot, then waits for the next one.
4. Rebuild whenever you like: the script reads the UF2 fresh each time and prints when it was built, so you can tell the new firmware went on. Press Ctrl+C to stop.

USB serial (stdio) prints debug info such as key presses and safe targets.

## AI disclosure
[AI:W]

Several aspects of this koth-timer and game modes were code-assisted by AI. I made all the decisions of what to add and how the game modes should feel.
