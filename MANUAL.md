# TALK & DEFUSE: Bomb Defusal Manual

You are the experts. The defuser can see the bomb but not this manual; you can read this manual but not the bomb. Talk them through it.

The bomb has one or more **modules**, shown one at a time. Solve each module to move on to the next. Every mistake costs you: a time penalty in Time Trial, a strike in 3 Strikes (three strikes and the bomb explodes).

## Bomb indicators

Some rules depend on the bomb itself. Ask the defuser about these; they stay the same for the whole bomb.

- **LAMP**: the single green light on the bomb, either lit or unlit. (Not part of the LED bar.)
- **LED bar**: on the back of the bomb, a row of blue LEDs. Count the lit LEDs (1 to 16).

<div style="page-break-before: always; break-before: page;"></div>

## Module: Wires

The bomb shows 3 to 6 horizontal wires. Cut exactly one: the right one disarms the module.

**Controls:** `*` and `#` move the selection box up and down. **0** or **Enter** cuts the selected wire.

- Wires are counted from the **top**: the top wire is the first wire.
- Each wire is exactly one of these types:

| Type | Looks like |
|---|---|
| Solid | a plain, unbroken straight line `─────` |
| Dashed | short dashes with gaps `── ── ──` |
| Dotted | single dots `· · · · ·` |
| Wavy | a smooth wave `∿∿∿∿∿` |
| Sawtooth | ramps that rise and drop straight down `/│/│/│` |

Count the wires, then use the matching list. Go down the rules in order and follow the **first** one that is true.

### 3 wires
1. If there are no dashed wires and an even number of LEDs is lit on the LED bar, cut the second wire.
2. Otherwise, if the last wire is wavy, cut the last wire.
3. Otherwise, if there is more than one dotted wire and more than 8 LEDs are lit on the LED bar, cut the last dotted wire.
4. Otherwise, cut the last wire.

### 4 wires
1. If there is more than one dashed wire and an odd number of LEDs is lit on the LED bar, cut the last dashed wire.
2. Otherwise, if the last wire is solid and there are no dashed wires, cut the first wire.
3. Otherwise, if there is exactly one sawtooth wire, cut the first wire.
4. Otherwise, if there is more than one solid wire and more than 8 LEDs are lit on the LED bar, cut the last wire.
5. Otherwise, cut the second wire.

### 5 wires
1. If the last wire is sawtooth and an odd number of LEDs is lit on the LED bar, cut the fourth wire.
2. Otherwise, if there is exactly one dashed wire and more than one solid wire, cut the first wire.
3. Otherwise, if there are no wavy wires and more than 8 LEDs are lit on the LED bar, cut the second wire.
4. Otherwise, cut the first wire.

### 6 wires
1. If there are no solid wires and an odd number of LEDs is lit on the LED bar, cut the third wire.
2. Otherwise, if there is exactly one solid wire and more than one dotted wire, cut the fourth wire.
3. Otherwise, if there are no dashed wires and an even number of LEDs is lit on the LED bar, cut the last wire.
4. Otherwise, cut the fourth wire.

<div style="page-break-before: always; break-before: page;"></div>

## Module: Button

The bomb shows one big round button with a word on it, and 4 small circles on its right.

**Controls:** **0** or **Enter** is the button.

- **Press and immediately release** means a quick tap: let go within half a second.
- **Hold** means keep it pressed, then follow "Releasing a Held Button" below.

Go down the rules in order and follow the **first** one that is true.

1. If the button says **HOLD**, press and immediately release the button.
2. If the button says **ABORT** and an even number of LEDs is lit on the LED bar, press and immediately release the button.
3. If the button says **ABORT**, hold the button and refer to "Releasing a Held Button".
4. If the button says **EXPLODE** and the LAMP is lit, press and immediately release the button.
5. If the button says **TAP** and the LAMP is lit, press and immediately release the button.
6. If the LAMP is unlit and more than 8 LEDs are lit on the LED bar, press and immediately release the button.
7. If the button says **DETONATE** and an odd number of LEDs is lit on the LED bar, press and immediately release the button.
8. Otherwise, hold the button and refer to "Releasing a Held Button".

### Releasing a Held Button

While the button is held, some of the 4 circles light up. Count the lit circles and release the button when the timer on the bomb's screen shows the matching digit in any position.

| Lit circles | Release when the timer has this number in any position |
|---|---|
| 1 | 4 |
| 2 | 1 |
| 3 | 5 |
| 4 | 2 |

<div style="page-break-before: always; break-before: page;"></div>

## Module: Code

The bomb shows a 4-digit code. Change it with the rules below, then have the defuser type the result.

**Controls:** type the 4 digits on the numpad (0 is a digit here). The code is checked as soon as the 4th digit is typed: there is no Enter. `*` clears the typing.

**Go through ALL five rules, top to bottom.** Do every rule that applies, each one to the code you have so far.

1. LAMP **lit**: add 1 to the first digit (9 becomes 0).
2. **More than 8** LEDs lit: change every 0 to 8.
3. **Even** number of LEDs lit: change every 2 to 1.
4. LAMP **unlit**: swap the first and last digits.
5. **Odd** number of LEDs lit: change the last digit to 2.

**Example:** code **9205**, LAMP lit, 10 LEDs lit on the LED bar.

| Rule | Applies? | Code |
|---|---|---|
| Start | | 9205 |
| 1. LAMP lit: first digit + 1 | yes | **0**205 |
| 2. More than 8 LEDs: 0s become 8s | yes | **8**2**8**5 |
| 3. Even: 2s become 1s | yes | 8**1**85 |
| 4. LAMP unlit: swap first and last | no | 8185 |
| 5. Odd: last digit becomes 2 | no | 8185 |

Type **8185**.

<div style="page-break-before: always; break-before: page;"></div>

## Module: Dial

The bomb shows **8 dots in two rows** (● lit, ○ unlit) and a **dial numbered 1 to 8**.

**Controls:** turn the knob to move the needle. **0** or **Enter** submits the position.

**Step 1.** Find the dot pattern. Its position is your starting answer.

| Top row | Bottom row | Position |
|---|---|---|
| ● ○ ● ○ | ○ ● ○ ● | 1 |
| ● ● ○ ○ | ○ ○ ● ● | 2 |
| ● ● ● ● | ○ ○ ○ ○ | 3 |
| ● ○ ○ ● | ○ ● ● ○ | 4 |
| ○ ● ● ○ | ● ● ● ● | 5 |
| ● ● ● ○ | ○ ● ○ ○ | 6 |
| ○ ○ ● ● | ● ○ ● ○ | 7 |
| ● ○ ○ ○ | ● ● ○ ● | 8 |

**Step 2.** Adjust it. Do each step that applies, in this order:

1. LAMP **lit**: add 1 (8 becomes 1).
2. **More than 8** LEDs lit: change to the opposite position on the dial:

| Position | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| **Opposite** | 5 | 6 | 7 | 8 | 1 | 2 | 3 | 4 |

**Example:** pattern for position 6, LAMP lit, 10 LEDs lit: 6 → 7 → **3**. Turn to 3.

<div style="page-break-before: always; break-before: page;"></div>

## Module: Radio

The bomb shows a **radio tuning scale** with a needle, and the frequency below it (138.70 to 141.30 MHz).

**Controls:** turn the knob to tune, in steps of 0.05 MHz. **0** or **Enter** locks in the frequency shown.

The **LAMP** is used by the radio during this module: ignore it as an indicator here.

**Step 1.** The defuser tunes until they find the station: the lamp will blink faster and the morse code will be louder near the station. **On** the station, the LAMP blinks as fast as it can. The defuser reads out that frequency.

**Step 2.** Look up the station's lock-in frequency.

| Station (MHz) | Lock-in (MHz) |
|---|---|
| 138.75 | 140.70 |
| 139.10 | 141.00 |
| 139.45 | 138.85 |
| 139.85 | 141.15 |
| 140.20 | 139.25 |
| 140.55 | 139.70 |
| 140.90 | 138.95 |
| 141.25 | 140.35 |

**Step 3.** An **even** number of LEDs lit: add 0.05 MHz to the lock-in frequency.

**Step 4.** The defuser tunes to that frequency and locks it in. The lock-in frequency makes no sound: read the number on the screen.

**Example:** station 139.85, 6 LEDs lit: 141.15 + 0.05 = **141.20**. Lock in 141.20.
