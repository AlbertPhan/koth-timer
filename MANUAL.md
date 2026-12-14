# TALK & DEFUSE: Bomb Defusal Manual

You are the experts. The defuser can see the bomb but not this manual; you can read this manual but not the bomb. Talk them through it.

The bomb has one or more **modules**, shown one at a time. Solve each module to move on to the next. Every mistake costs you: a time penalty in Time Trial, a strike in 3 Strikes (three strikes and the bomb explodes).

## Bomb indicators

Some rules depend on the bomb itself. Ask the defuser about these; they stay the same for the whole bomb.

- **Green LED**: on the bomb, either lit or unlit.
- **LED bar**: on the back of the bomb, a row of blue LEDs. Count the lit LEDs (1 to 16).

## Module: Wires

The bomb shows 3 to 6 horizontal wires. Cut exactly one: the right one disarms the module.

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

## Module: Button

The bomb shows one big round button with a word on it, and 4 small circles on its right. The defuser presses the button with **0** or **Enter**.

- **Press and immediately release** means a quick tap: let go within half a second.
- **Hold** means keep it pressed, then follow "Releasing a Held Button" below.

Go down the rules in order and follow the **first** one that is true.

1. If the button says **HOLD**, press and immediately release the button.
2. If the button says **ABORT** and an even number of LEDs is lit on the LED bar, press and immediately release the button.
3. If the button says **ABORT**, hold the button and refer to "Releasing a Held Button".
4. If the button says **EXPLODE** and the green LED is lit, press and immediately release the button.
5. If the button says **TAP** and the green LED is lit, press and immediately release the button.
6. If the green LED is unlit and more than 8 LEDs are lit on the LED bar, press and immediately release the button.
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
