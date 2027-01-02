/**
 * koth-timer.cpp
 * Albert Phan 2026-08-31
 * This is a koth timer/game box using a Pi Pico 1 featuring:
 * Oled 128*64 display
 * Led bar
 * Numpad
 * Potentiometer
 * Enter Button
 * 2 Foot switches
 *
 * Uses WS2812 PIO code and color blending logic inspired by the auto-feeder project.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <algorithm>

#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/clocks.h"
#include "hardware/pio.h"
#include "ws2812.pio.h"
#include "hardware/i2c.h"
#include "hardware/pwm.h"

#include "pico-oled/pico-oled.hpp"
#include "pico-oled/gfx_font.h"
#include "pico-oled/font/press_start_2p.h"
#include "pico-oled/font/too_simple.h"


extern "C" {
#include "pico/bootrom.h"
}

#define DISPLAY_I2C_ADDR _u(0x3C) //_u(0x3C)
#define DISPLAY_WIDTH _u(128)
#define DISPLAY_HEIGHT _u(64)
#define DISPLAY_CHARS_PER_LINE 16
// press_start_2p font: 16 characters per line, 8 lines. Keep menu labels + values within 16 chars.

// Pins
#define WS2812_PIN 3
#define BLUE_BUTTON_PIN 2
#define BOOT_BUTTON_PIN 12
#define RED_BUTTON_PIN 6
#define ENTER_BUTTON_PIN 17
#define BUZZER_PIN 7
#define INDICATOR_LED_PIN 14 // Green indicator LED: lit with the beeps in every game, plus the extras below
#define INDICATOR_BOOT_BLINK_MS 200   // One blink at power-on
#define INDICATOR_KEY_FLASH_MS 80     // Brief flash on each numpad key press
#define THROTTLE_ADC_GPIO 26
#define THROTTLE_ADC_CHANNEL 0
#define ADC_OVERSAMPLE_COUNT 16
#define NUM_LEDS 70 // 150 is the led rope but it's too big
#define ADC_REFERENCE_VOLTAGE 3.3f

// Numpad (4x3 matrix)
#define NUMPAD_ROW0_PIN 15
#define NUMPAD_ROW1_PIN 16
#define NUMPAD_ROW2_PIN 18
#define NUMPAD_ROW3_PIN 19
#define NUMPAD_COL0_PIN 20
#define NUMPAD_COL1_PIN 21
#define NUMPAD_COL2_PIN 22
#define NUMPAD_ROWS 4
#define NUMPAD_COLS 3
#define NUMPAD_KEYS (NUMPAD_ROWS * NUMPAD_COLS)
#define NUMPAD_SETTLE_US 5      // Time for a column to settle after driving a row
#define NUMPAD_DEBOUNCE_MS 20   // Matrix must be stable this long before a change counts

// Serial debug output
#define DEBUG_KOTH_STATUS 0     // 1: KOTH scores and buttons once a second (KOTH mode only)
#define DEBUG_KEYS 1            // 1: every numpad key press

// Buttons
#define BUTTON_LOCK_TIME_MS 10
#define BUTTON_LONG_PRESS_MS 500
#define BUTTON_RETRIGGER_MS 250

// Menu editing: pot must move this many ADC counts (of 4095) before it changes the value
#define POT_EDIT_ENGAGE_COUNTS 100
// Hysteresis: the reading must be this many ADC counts past the edge of a value's band before the
// value changes (capped at 40% of the band width so narrow bands stay reachable)
#define POT_HYSTERESIS_COUNTS 40
// Pot smoothing: each new reading moves the filtered value 1/2^POT_FILTER_SHIFT of the way (higher = smoother, slower)
#define POT_FILTER_SHIFT 2
// Pot deadzones: readings at or below POT_RAW_MIN count as 0 and at or above POT_RAW_MAX as full scale,
// so both ends of the knob are easy to reach. Adjust to the pot's real end readings.
#define POT_RAW_MIN 150
#define POT_RAW_MAX 3950
#define MENU_VALUE_BLINK_MS 300 // Blink rate of the value the pot is controlling

// Beeper
#define BUZZER_PWM_FREQ_HZ 20000 // PWM rate used to chop the active buzzer's supply for lower volume
#define BEEPER_VOLUME_MIN_PERCENT 1
#define BEEPER_VOLUME_MAX_PERCENT 100
#define BEEPER_VOLUME_STEP_PERCENT 1 // 1% steps for finding the quietest usable volume
#define DEFAULT_BEEPER_VOLUME_PERCENT 100 // 100% = pin held high, same as a plain on/off buzzer
// Tones: LOW and MEDIUM chop the active buzzer at an audible rate, mixing a lower tone with its
// built-in one. HIGH is the plain buzzer.
#define BEEPER_TONE_LOW_HZ 250
#define BEEPER_TONE_MEDIUM_HZ 500
#define TEST_BEEP_MS 200
// Sound level 1-100 picks both tone and volume, since quiet sounds only work on the MED tone:
//   levels 1-50   -> MED tone,  volume SOUND_LEVEL_MED_MIN..SOUND_LEVEL_MED_MAX
//   levels 51-100 -> HIGH tone, volume SOUND_LEVEL_HIGH_MIN..SOUND_LEVEL_HIGH_MAX
// Used by TTT bomb beeps, and by everything else when TONE is set to AUTO (VOLUME is then the level).
#define SOUND_LEVEL_SPLIT 50
#define SOUND_LEVEL_MED_MIN 1
#define SOUND_LEVEL_MED_MAX 20
#define SOUND_LEVEL_HIGH_MIN 20
#define SOUND_LEVEL_HIGH_MAX 100

// LED test (System menu)
#define LED_TEST_HUE_STEP_DEG 5
#define LED_TEST_BRIGHTNESS_STEP 5
#define DEFAULT_LED_TEST_BRIGHTNESS 64

// Game Stuff
#define ROUND_TIME_MIN_SECONDS 10
#define ROUND_TIME_MAX_SECONDS 610
#define ROUND_TIME_STEP_SECONDS 10
#define DEFAULT_ROUND_TIME 180 // Time for round to end

#define WIN_TIME_MIN_SECONDS 10
#define WIN_TIME_MAX_SECONDS 310
#define WIN_TIME_STEP_SECONDS 10
#define DEFAULT_WIN_TIME 120 // Time to hold to win round

// Bomb defuse
#define BOMB_CODE_LENGTH_MIN 4
#define BOMB_CODE_LENGTH_MAX 32 // 2 lines of 16 on the display
#define BOMB_CODE_LENGTH_STEP 1
#define DEFAULT_BOMB_CODE_LENGTH 16
#define DEFAULT_BOMB_ARM_LENGTH 6 // Arm code uses the same min/max/step as the defuse code
#define BOMB_TIME_MIN_SECONDS 10
#define BOMB_TIME_MAX_SECONDS 300
#define BOMB_TIME_STEP_SECONDS 10
#define DEFAULT_BOMB_TIME 40
#define BOMB_WRONG_CODE_MS 1000 // How long "WRONG CODE" shows before the input clears
// TTT mode: the bomb time is set with the pot while arming, and beeps get quieter for longer times
#define TTT_BOMB_TIME_MIN_SECONDS 45
#define TTT_BOMB_TIME_MAX_SECONDS 180
#define TTT_BOMB_TIME_STEP_SECONDS 5
#define TTT_ARM_LENGTH_MAX 7 // Fits after "ARM CODE:" on one line, leaving room for the TTT setting lines
#define TTT_GRACE_MAX_MS 10000 // No beeping after planting: 0 s at the shortest bomb time up to this at the longest
#define TTT_SOUND_LEVEL_MAX 60 // Sound level (see SOUND_LEVEL_*) of the armed beeps at the shortest bomb time
#define TTT_SOUND_LEVEL_MIN 1  // ...and at the longest bomb time
#define TTT_DEFUSE_LENGTH_MIN BOMB_CODE_LENGTH_MIN // Defuse code length at the shortest bomb time...
#define TTT_DEFUSE_LENGTH_MAX BOMB_CODE_LENGTH_MAX // ...and at the longest (the CODE LEN setting is not used)
#define TTT_BEEP_PERIOD_DIVISOR 30 // Beep period = seconds left / 30 (from the TTT C4)
// Safe picking
#define SAFE_DIAL_MAX 539           // Dial numbers 0-539 across the pot's 270 deg (2 per degree)
#define SAFE_TOLERANCE 6            // Within this many numbers of the target counts as on it
#define SAFE_DETECT_RANGE 135       // Feedback starts within this many numbers of the target
#define SAFE_MIN_TARGET_GAP 108     // Each new target is at least this far from the last
#define SAFE_BEEP_VOLUME_PERCENT 2  // All safe pick sounds use the LOW tone at this volume
#define SAFE_WRONG_PENALTY_MS 5000  // After a wrong try, no trying again for this long
#define SAFE_WAIT_FLASH_MS 250      // "WAIT" flash interval during the penalty
#define SAFE_ROUNDS_MIN 1
#define SAFE_ROUNDS_MAX 10
#define DEFAULT_SAFE_ROUNDS 3
#define BOMB_QUIET_AFTER_MS 10000   // BOMB (not TTT): armed beeps start at VOLUME, then drop after this long...
#define BOMB_QUIET_SOUND_LEVEL 51   // ...to at most this sound level (AUTO scale; 51 = quietest HIGH tone) for the defuser's ears
#define DEFAULT_EAR_SAFE_SOUND_LEVEL 30 // EAR VOL: cap on the sound level (AUTO scale) in games played with your head next to the box (SAFE+BOMB, TALK & DEFUSE)
// Talk & Defuse
#define TALK_MODULES_MAX 10
#define TALK_MODULE_TYPES 5          // Module types (TalkModuleType); MODULES offers each one on its own
#define TALK_TIME_MIN_SECONDS 30     // 3 STRIKES bomb time
#define TALK_TIME_MAX_SECONDS 900
#define TALK_TIME_STEP_SECONDS 10
#define DEFAULT_TALK_TIME 300
#define TALK_STRIKES 3               // 3 STRIKES: this many mistakes explodes the bomb
#define TALK_PENALTY_MS 15000        // TIME TRIAL: added to the time for each mistake
#define TALK_BEEP_PERIOD_MS 5000     // One bomb beep this often (both modes; no speeding up)
#define TALK_BAR_LEDS 16             // Indicator LED bar (fitted in place of the LED rope)
#define TALK_BAR_BRIGHTNESS 20
#define TALK_BAR_HUE_DEG 240        // LED bar colour (blue, so it can't be mixed up with the green LED)
#define TALK_BAR_HIGH 8              // Wire rules: "more than 8 LEDs lit"
#define TALK_MISTAKE_MS 1200         // Full-screen "WRONG!" after a mistake (module hidden, keys ignored)
#define TALK_MODULE_DONE_MS 1200     // Full-screen "DISARMED!" after solving a module, then the next one
#define TALK_END_MESSAGE_MS 2500     // Full-screen "BOMB DEFUSED!" / "BOOM!" when the game ends, then the end screen
#define TALK_SELECT_BLINK_MS 300     // Blink rate of the selection box
#define TALK_GENERATE_ATTEMPTS 300   // Tries to build wires that trigger the chosen rule
#define TALK_BUTTON_TAP_MS 500       // Button released before this = a tap; held longer = a hold (circles light up)
#define TALK_BUTTON_DEBOUNCE_MS 30   // Enter must read up this long before a release counts (a press counts at once)
#define TALK_CODE_LENGTH 4           // Code module: digits in the code
#define TALK_CODE_WRONG_MS 1000      // Code module: how long a wrong code shows before the input clears
#define RADIO_FREQ_MIN 13870         // Radio module: band in 0.01 MHz (138.70-141.30 MHz)...
#define RADIO_FREQ_MAX 14130
#define RADIO_FREQ_STEP 5            // ...tuned in 0.05 MHz steps (53 knob positions: ~77 pot counts each, 30 counts of hysteresis)
#define RADIO_STEPS ((RADIO_FREQ_MAX - RADIO_FREQ_MIN) / RADIO_FREQ_STEP)
#define RADIO_RANGE_STEPS 10         // The LAMP blinks within this many steps (0.50 MHz) of the station
#define RADIO_START_GAP_STEPS 20     // The knob starts at least this far (1.00 MHz) from the station
#define RADIO_BLINK_ON_MS 40         // LAMP blinks: on time...
#define RADIO_BLINK_FAR_MS 1000      // ...period at the edge of the range...
#define RADIO_BLINK_NEAR_MS 80       // ...and on the station (fastest)
#define MORSE_UNIT_MS 80             // Morse dot length (about 15 words per minute)
#define RADIO_MORSE_RANGE_STEPS 5    // Morse is heard within this many steps (0.25 MHz) of the station
#define RADIO_MORSE_FADE_SHIFT 2     // Morse sound level (EAR VOL on the station) divides by 2^this (4) for each
                                     // step off it, down to level 1: quiet until you're right on it
#define SAFE_MESSAGE_MS 1000        // How long "WRONG!" / "CLICK!" shows
#define SAFE_BEEP_ON_MS 40
#define SAFE_BEEP_PERIOD_FAR_MS 1000 // Beep period at the edge of the detect range
#define SAFE_BEEP_PERIOD_NEAR_MS 80  // Beep period on the target
#define SAFE_WRONG_BEEP_MS 400
#define SAFE_LED_BRIGHTNESS 80
#define SAFE_HUE_DEG 240            // LED rope colour (blue)
#define TTT_BEEP_ON_MS 100         // Beep length, shortened to half the period when beeps get faster than that

#define ROUND_START_TIME 10 // Time for the round start countdown
#define ROUND_START_END_BEEP_DURATION 2000 // Duration of the round start end beep in milliseconds
#define ROUND_START_GO_FLASH_MS 250 // Green flash interval on the LEDs when the countdown reaches 0 (lasts ROUND_START_END_BEEP_DURATION)
#define OVERTIME_MS 20000 // Time losing team has to cap during overtime

#define FLASH_TIME_MS 500 // Time between flashing
#define OVERTIME_FLASH_TIME_MS 150 // Faster flash interval for the overtime timer

// LED 
#define PATTERN_BRIGHT_LEDS 6
#define PATTERN_DIM_LEDS 4
#define PATTERN_VERY_DIM_LEDS 2
#define PATTERN_PERIOD (PATTERN_BRIGHT_LEDS + PATTERN_DIM_LEDS + PATTERN_VERY_DIM_LEDS)
#define PATTERN_SPEED 1.5f //
#define PATTERN_SPEED_MIN 0.2f // TESTING with POT
#define PATTERN_SPEED_MAX 1.5f // TESTING with POT
#define PATTERN_SPEED_WINNING 0.1f // Slower pattern for the team that is ahead
#define ROUND_TIME_LED_EXTRA_LENGTH 1 // amount of extra leds (half) from Round time led

// These define when the patterns are the fastest acceleration or deceleration patterns
#define THROTTLE_MAX_VOLTAGE 1.65f // Remember to convert to 3.3 V range not 5.0V
#define REGEN_VOLTAGE_START 0.561f // Remember to convert to 3.3 V range not 5.0V
#define REGEN_VOLTAGE_END 0.330f   // Remember to convert to 3.3 V range not 5.0V
#define THROTTLE_DEADBAND_V 0.12f // .18 V for 5V range

// Max hue is 6*255 = 1530
// Multiply HUE degrees by 4.25 to get HUE value
#define HUE_FACTOR 4.25
#define RED_TEAM_HUE 0
#define RED_TEAM_HUE_SATURATION 240
#define BLUE_TEAM_HUE 240
#define BLUE_TEAM_HUE_SATURATION 240
#define ROUND_TIMER_HUE 120
#define ROUND_TIMER_HUE_SATURATION 240
#define OVERTIME_TIMER_HUE 120  //
#define OVERTIME_TIMER_HUE_SATURATION 240
#define RED_TEAM_HUE_CONVERTED (RED_TEAM_HUE * HUE_FACTOR)
#define BLUE_TEAM_HUE_CONVERTED (BLUE_TEAM_HUE * HUE_FACTOR)
#define ROUND_TIMER_HUE_CONVERTED (ROUND_TIMER_HUE * HUE_FACTOR)// Green (approx 120 degrees)
#define OVERTIME_TIMER_HUE_CONVERTED (OVERTIME_TIMER_HUE * HUE_FACTOR) // Purple (approx 300 degrees)


static inline uint32_t urgb_u32(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t) r << 8) | ((uint32_t) g << 16) | b;
}

static inline void put_pixel(uint32_t pixel_grb) {
    pio_sm_put_blocking(pio0, 0, pixel_grb << 8u);
}


// Button Stuff
static inline bool button_pressed(uint gpio) {
    return !gpio_get(gpio);
}

static uint16_t read_adc_averaged() {
    uint32_t sample_sum = 0;
    for (uint8_t sample_index = 0;
         sample_index < ADC_OVERSAMPLE_COUNT;
         sample_index++) {
        sample_sum += adc_read();
    }
    return (uint16_t)(sample_sum / ADC_OVERSAMPLE_COUNT);
}

typedef enum
{
    BUTTON_BLUE,
    BUTTON_RED,
    BUTTON_ENTER,
    BUTTON_BOOT,
    NUM_BUTTONS,
} btn_map;

// ---------------------------------------------------------------------------
// Numpad (4x3 matrix)
//   123
//   456
//   789
//   *0#
// Rows are driven low one at a time; columns are inputs with pull-ups.
// Idle rows are left as inputs (high impedance) so pressing two keys in the
// same column can't short a driven-high row to the driven-low row.
// ---------------------------------------------------------------------------

static const uint8_t numpad_row_pins[NUMPAD_ROWS] = {NUMPAD_ROW0_PIN, NUMPAD_ROW1_PIN, NUMPAD_ROW2_PIN, NUMPAD_ROW3_PIN};
static const uint8_t numpad_col_pins[NUMPAD_COLS] = {NUMPAD_COL0_PIN, NUMPAD_COL1_PIN, NUMPAD_COL2_PIN};
static const char numpad_keymap[NUMPAD_KEYS + 1] = "123456789*0#"; // index = row * NUMPAD_COLS + col

uint16_t numpad_held = 0;    // Debounced keys currently held (bit n = numpad_keymap[n])
uint16_t numpad_pressed = 0; // Keys that went down this loop
static uint16_t numpad_raw_last = 0;
static absolute_time_t numpad_raw_changed_time;

static void numpad_init()
{
    for (uint8_t row = 0; row < NUMPAD_ROWS; row++) {
        gpio_init(numpad_row_pins[row]);
        gpio_set_dir(numpad_row_pins[row], GPIO_IN);
        gpio_disable_pulls(numpad_row_pins[row]);
        gpio_put(numpad_row_pins[row], 0); // Output value used when the row is driven
    }
    for (uint8_t col = 0; col < NUMPAD_COLS; col++) {
        gpio_init(numpad_col_pins[col]);
        gpio_set_dir(numpad_col_pins[col], GPIO_IN);
        gpio_pull_up(numpad_col_pins[col]);
    }
    numpad_raw_changed_time = get_absolute_time();
}

// Reads the whole matrix once. Returns a bitmask of keys that are physically down.
static uint16_t numpad_read_raw()
{
    uint16_t mask = 0;
    for (uint8_t row = 0; row < NUMPAD_ROWS; row++) {
        gpio_set_dir(numpad_row_pins[row], GPIO_OUT); // Drive this row low
        sleep_us(NUMPAD_SETTLE_US);
        for (uint8_t col = 0; col < NUMPAD_COLS; col++) {
            if (!gpio_get(numpad_col_pins[col])) {
                mask |= 1u << (row * NUMPAD_COLS + col);
            }
        }
        gpio_set_dir(numpad_row_pins[row], GPIO_IN); // Release row
    }
    return mask;
}

// Call once per loop. Updates numpad_held and numpad_pressed.
// The matrix must read the same for NUMPAD_DEBOUNCE_MS before a change is accepted.
static void numpad_scan()
{
    numpad_pressed = 0;
    absolute_time_t now = get_absolute_time();
    uint16_t raw = numpad_read_raw();

    if (raw != numpad_raw_last) {
        numpad_raw_last = raw;
        numpad_raw_changed_time = now;
        return;
    }

    if (raw != numpad_held &&
        absolute_time_diff_us(numpad_raw_changed_time, now) >= NUMPAD_DEBOUNCE_MS * 1000) {
        numpad_pressed = raw & ~numpad_held;
        numpad_held = raw;
        for (uint8_t key = 0; key < NUMPAD_KEYS; key++) {
            if (DEBUG_KEYS && (numpad_pressed & (1u << key))) {
                printf("Numpad key: %c\n", numpad_keymap[key]);
            }
        }
    }
}

// Bit in numpad_held / numpad_pressed for a key character, or 0 if it isn't on the keypad.
static uint16_t numpad_key_bit(char key)
{
    for (uint8_t i = 0; i < NUMPAD_KEYS; i++) {
        if (numpad_keymap[i] == key) {
            return 1u << i;
        }
    }
    return 0;
}

// Returns the character of a key pressed this loop, or 0 if none.
// If several keys went down in the same loop, the first in keymap order is returned.
static char numpad_get_key()
{
    for (uint8_t key = 0; key < NUMPAD_KEYS; key++) {
        if (numpad_pressed & (1u << key)) {
            return numpad_keymap[key];
        }
    }
    return 0;
}


// ---------------------------------------------------------------------------
// Menu system
// ---------------------------------------------------------------------------

// MenuItemType defines the type of menu item, which determines how it behaves when selected.
enum MenuItemType
{
    START_GAME, // Start the game for this menu's game mode
    EDIT_VALUE, // Edit the value identified by item_id with the pot
    OPEN_MENU,  // Open the submenu pointed to by target
    BACK,       // Return to the parent menu
    ACTION,     // Perform the action identified by item_id
    TOGGLE      // Flip the on/off setting identified by item_id
};

// Item IDs identify which value to edit or which action to perform.
enum MenuItemID
{
    ITEM_NONE,
    KOTH_ROUND_TIME,
    KOTH_WIN_TIME,
    BOMB_CODE_LENGTH,
    BOMB_ARM_LENGTH,
    BOMB_TIME,
    BOMB_START,
    BOMB_SHOW_TIME,
    BOMB_TTT_MODE,
    SAFE_START,
    SAFE_ROUNDS,
    COMBO_START,
    TALK_START,
    TALK_MODE,
    TALK_TIME,
    TALK_MODULES,
    ENTER_BOOTLOADER,
    NUMPAD_TEST,
    LED_TEST,
    GREEN_LED_TEST,
    BEEPER_TEST,
    BEEPER_VOLUME,
    BEEPER_EAR_LEVEL,
    BEEPER_ENABLED,
    BEEPER_TONE,
};

class MenuScreen;

class MenuItem
{
    public:
        const char* display_name; // Name displayed on Menu
        MenuItemType item_type;   // Type of menu item (start game, edit value, open menu, back, action)
        MenuItemID item_id;       // Which value/action this item refers to
        MenuScreen* target;       // Submenu to open (OPEN_MENU only)

        MenuItem(const char* name, MenuItemType type, MenuItemID id = ITEM_NONE)
            : display_name(name), item_type(type), item_id(id), target(nullptr) {}

        // Submenu item
        MenuItem(const char* name, MenuScreen* submenu)
            : display_name(name), item_type(OPEN_MENU), item_id(ITEM_NONE), target(submenu) {}
};

class MenuScreen
{
    public:
        const char* display_name; // Name displayed on top of menu
        MenuItem* items;          // Array of the menu items
        uint8_t item_count;
        MenuScreen* parent;       // Menu to return to on BACK (set when this menu is opened)

        template <size_t N> // autodetermine item count
        MenuScreen(const char* name, MenuItem(&menu_items)[N])
            : display_name(name), items(menu_items), item_count(N), parent(nullptr) {}
};

// Classic KOTH menu
MenuItem classic_koth_menu_items[] = {
    MenuItem("START GAME", START_GAME),
    MenuItem("WIN TIME", EDIT_VALUE, KOTH_WIN_TIME),
    MenuItem("ROUND TIME", EDIT_VALUE, KOTH_ROUND_TIME),
    MenuItem("BACK", BACK),
};
MenuScreen classic_koth_menu_screen("CLASSIC KOTH", classic_koth_menu_items);

// Bomb Defuse menu
MenuItem bomb_defuse_menu_items[] = {
    MenuItem("START GAME", ACTION, BOMB_START),
    MenuItem("ARM LEN", EDIT_VALUE, BOMB_ARM_LENGTH),
    MenuItem("CODE LEN", EDIT_VALUE, BOMB_CODE_LENGTH),
    MenuItem("BOMB TIME", EDIT_VALUE, BOMB_TIME),
    MenuItem("SHOW TIME", TOGGLE, BOMB_SHOW_TIME),
    MenuItem("TTT MODE", TOGGLE, BOMB_TTT_MODE),
    MenuItem("BACK", BACK),
};
MenuScreen bomb_defuse_menu_screen("BOMB DEFUSE", bomb_defuse_menu_items);

// Beeper settings (System menu)
MenuItem beeper_menu_items[] = {
    MenuItem("TEST BEEP", ACTION, BEEPER_TEST),
    MenuItem("VOLUME", EDIT_VALUE, BEEPER_VOLUME),
    MenuItem("TONE", EDIT_VALUE, BEEPER_TONE),
    MenuItem("EAR VOL", ACTION, BEEPER_EAR_LEVEL), // Pot sets it; Enter plays a beep at that level
    MenuItem("SOUND", TOGGLE, BEEPER_ENABLED),
    MenuItem("BACK", BACK),
};
MenuScreen beeper_menu_screen("BEEPER", beeper_menu_items);

// System menu
MenuItem system_menu_items[] = {
    MenuItem("NUMPAD TEST", ACTION, NUMPAD_TEST),
    MenuItem("LED TEST", ACTION, LED_TEST),
    MenuItem("GREEN LED TEST", ACTION, GREEN_LED_TEST),
    MenuItem("BEEPER", &beeper_menu_screen),
    MenuItem("ENTER BOOT", ACTION, ENTER_BOOTLOADER),
    MenuItem("BACK", BACK),
};
MenuScreen system_menu_screen("SYSTEM", system_menu_items);

// Safe picking menu
MenuItem safe_pick_menu_items[] = {
    MenuItem("START GAME", ACTION, SAFE_START),
    MenuItem("ROUNDS", EDIT_VALUE, SAFE_ROUNDS),
    MenuItem("BACK", BACK),
};
MenuScreen safe_pick_menu_screen("SAFE PICK", safe_pick_menu_items);

// Safe + bomb menu: shares its settings with the Safe Pick and Bomb Defuse menus
MenuItem combo_menu_items[] = {
    MenuItem("START GAME", ACTION, COMBO_START),
    MenuItem("ROUNDS", EDIT_VALUE, SAFE_ROUNDS),
    MenuItem("CODE LEN", EDIT_VALUE, BOMB_CODE_LENGTH),
    MenuItem("BOMB TIME", EDIT_VALUE, BOMB_TIME),
    MenuItem("SHOW TIME", TOGGLE, BOMB_SHOW_TIME),
    MenuItem("BACK", BACK),
};
MenuScreen combo_menu_screen("SAFE+BOMB", combo_menu_items);

// Talk & Defuse menu
MenuItem talk_menu_items[] = {
    MenuItem("START TALKING!", ACTION, TALK_START),
    MenuItem("MODE", EDIT_VALUE, TALK_MODE),
    MenuItem("TIME", EDIT_VALUE, TALK_TIME),
    MenuItem("MODULES", EDIT_VALUE, TALK_MODULES),
    MenuItem("BACK", BACK),
};
MenuScreen talk_menu_screen("TALK & DEFUSE", talk_menu_items);

// Main menu
MenuItem main_menu_items[] = {
    MenuItem("CLASSIC KOTH", &classic_koth_menu_screen),
    MenuItem("BOMB DEFUSE", &bomb_defuse_menu_screen),
    MenuItem("SAFE PICK", &safe_pick_menu_screen),
    MenuItem("SAFE+BOMB", &combo_menu_screen),
    MenuItem("TALK & DEFUSE", &talk_menu_screen),
    MenuItem("SYSTEM", &system_menu_screen),
};
MenuScreen main_menu_screen("GAME MODE", main_menu_items);


// Init display with SSD1309 driver IC (reset pin not wired)
pico_oled display(OLED_SSD1309, DISPLAY_I2C_ADDR, DISPLAY_WIDTH, DISPLAY_HEIGHT);

MenuScreen* current_menu_screen = &main_menu_screen;
uint8_t current_menu_index = 0;

bool menu_active = true; // Start in menu mode for now, can change later

// Numpad test screen (System menu)
bool numpad_test_active = false;
char numpad_test_last_key = '-';
uint32_t numpad_test_press_count = 0;

// Green indicator LED test screen (System menu): the LED blinks until Enter is pressed
#define GREEN_LED_TEST_BLINK_MS 500
bool green_led_test_active = false;

static bool green_led_test_on(uint32_t now_ms)
{
    return (now_ms / GREEN_LED_TEST_BLINK_MS) % 2u == 0u;
}

// Game settings (edited from the menus)
uint32_t configured_round_time_seconds = DEFAULT_ROUND_TIME;
uint32_t configured_win_time_seconds = DEFAULT_WIN_TIME;
uint32_t configured_bomb_code_length = DEFAULT_BOMB_CODE_LENGTH;
uint32_t configured_bomb_arm_length = DEFAULT_BOMB_ARM_LENGTH;
uint32_t configured_bomb_time_seconds = DEFAULT_BOMB_TIME;
uint32_t configured_bomb_show_time = 0; // TOGGLE: show seconds left on the armed screen
uint32_t configured_bomb_ttt_mode = 0;  // TOGGLE: TTT-style bomb (pot sets the time while arming)
uint32_t configured_safe_rounds = DEFAULT_SAFE_ROUNDS;
uint32_t configured_beeper_volume_percent = DEFAULT_BEEPER_VOLUME_PERCENT;
uint32_t configured_beeper_enabled = 1; // TOGGLE: 0 = off, 1 = on
uint32_t configured_ear_safe_level = DEFAULT_EAR_SAFE_SOUND_LEVEL; // EAR VOL (AUTO sound level)

// Sound level for games played with your head next to the box: VOLUME, capped at EAR VOL
static uint32_t ear_safe_level()
{
    return std::min<uint32_t>(configured_beeper_volume_percent, configured_ear_safe_level);
}
enum TalkMode
{
    TALK_MODE_TRIAL,   // Time penalty per mistake, no explosion
    TALK_MODE_STRIKES, // Bomb timer, 3 mistakes explodes
    TALK_MODE_COUNT
};
static const char* const talk_mode_names[TALK_MODE_COUNT] = {"TRIAL", "3 STRIKES"};
uint32_t configured_talk_mode = TALK_MODE_TRIAL;
uint32_t configured_talk_time_seconds = DEFAULT_TALK_TIME; // 3 STRIKES only
// MODULES setting: 0 = EACH (one of every type), 1..TALK_MODULE_TYPES = one module of that type (for
// testing), then 1..TALK_MODULES_MAX random modules
uint32_t configured_talk_modules = 0;
static const char* const talk_modules_labels[1 + TALK_MODULE_TYPES + TALK_MODULES_MAX] = {
    "EACH", "WIRES", "BUTTON", "CODE", "DIAL", "RADIO", // Type names in TalkModuleType order
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "10",
};

enum BeepTone
{
    TONE_LOW,
    TONE_MEDIUM,
    TONE_HIGH,
    TONE_AUTO, // Setting only: VOLUME is a sound level that picks MED or HIGH (see SOUND_LEVEL_*)
    TONE_COUNT
};
static const char* const beep_tone_names[TONE_COUNT] = {"LOW", "MED", "HIGH", "AUTO"};
uint32_t configured_beeper_tone = TONE_AUTO; // AUTO: quiet VOLUMEs switch to the MED tone so beeps stay audible

// LED test screen (System menu)
enum LedTestMode
{
    LED_TEST_COLOUR,
    LED_TEST_BRIGHTNESS,
    LED_TEST_COUNT,
    LED_TEST_MODE_COUNT
};
bool led_test_active = false;
uint8_t led_test_mode = LED_TEST_COLOUR;
uint32_t led_test_hue_deg = 0;
uint32_t led_test_brightness = DEFAULT_LED_TEST_BRIGHTNESS;
uint32_t led_test_count = NUM_LEDS;

// Test beep requested by the menu, handled by the main loop
enum class BeeperTest
{
    NONE,
    VOLUME, // TEST BEEP: TONE and VOLUME
    EAR     // EAR VOL: the level the ear-safe games use
};
BeeperTest beeper_test_requested = BeeperTest::NONE;

uint8_t btn_new_state[NUM_BUTTONS];
absolute_time_t btn_poll_time;
uint btn_time_diff;
uint8_t btn_state[NUM_BUTTONS];
uint8_t btn_active[NUM_BUTTONS];
uint8_t btn_gpio[NUM_BUTTONS];
uint8_t btn_pressed[NUM_BUTTONS];
uint8_t btn_held[NUM_BUTTONS];
absolute_time_t btn_init;
absolute_time_t btn_lockouts[NUM_BUTTONS];

// ---------------------------------------------------------------------------
// Classic KOTH game state
// ---------------------------------------------------------------------------

enum class GamePhase
{
    IDLE,      // No game started yet
    COUNTDOWN, // Round start countdown
    ROUND,     // Round running
    OVERTIME,  // Round time up, losing team gets time to cap
    GAME_OVER  // Winner decided, flashing result
};

enum class Winner
{
    NONE,
    BLUE,
    RED,
    TIE
};

// Everything that has to be reset when a new round starts.
struct KothGame
{
    GamePhase phase = GamePhase::IDLE;
    Winner winner = Winner::NONE;

    uint32_t win_time_ms = DEFAULT_WIN_TIME * 1000u;
    uint32_t round_time_ms = DEFAULT_ROUND_TIME * 1000u;

    uint32_t blue_time_ms = 0;
    uint32_t red_time_ms = 0;
    bool blue_leading = false;
    bool red_leading = false;

    uint32_t countdown_start_ms = 0;
    uint32_t round_start_ms = 0;

    uint32_t overtime_current_max_time_ms = 0;
    uint32_t overtime_end_time_ms = 0;
    uint8_t overtime_flips = 0; // How many times the lead changed during overtime

    bool game_start_play_sound = true;
    bool game_over_play_sound = true;
};

KothGame game;
bool round_start_requested = false; // Set by the menu, handled by the main loop

// ---------------------------------------------------------------------------
// Bomb defuse game state
// ---------------------------------------------------------------------------

enum class BombPhase
{
    IDLE,
    ARMING,   // Waiting for the arm code to be typed
    ARMED,    // Counting down, waiting for the defuse code
    DEFUSED,
    EXPLODED
};

struct BombGame
{
    BombPhase phase = BombPhase::IDLE;
    char code[BOMB_CODE_LENGTH_MAX + 1] = {};  // Code to type (arm code, then defuse code), shown on screen
    char input[BOMB_CODE_LENGTH_MAX + 1] = {}; // Digits typed so far
    uint8_t code_length = 0;
    uint8_t input_length = 0;
    uint32_t armed_ms = 0;
    uint32_t bomb_time_ms = 0;
    uint32_t defused_remaining_ms = 0;
    uint32_t wrong_code_until_ms = 0; // Non-zero while "WRONG CODE" is showing
    bool end_sound_played = false;
    bool ttt = false; // TTT mode for this game
};

BombGame bomb;
bool bomb_start_requested = false; // Set by the menu, handled by the main loop
bool safe_start_requested = false;
bool combo_start_requested = false;
bool talk_start_requested = false;

enum class GameMode
{
    KOTH,
    BOMB,
    SAFE,
    COMBO, // SAFE+BOMB: crack the safe, then type the defuse code, all on one bomb timer
    TALK   // TALK & DEFUSE: experts with the manual talk the defuser through the modules
};

GameMode active_mode = GameMode::KOTH;

static MenuItem& selected_menu_item()
{
    return current_menu_screen->items[current_menu_index];
}

static void open_menu(MenuScreen* screen)
{
    current_menu_screen = screen;
    current_menu_index = 0;
}

// An editable setting: the value plus its range and display unit.
struct MenuValue
{
    uint32_t* value;
    uint32_t min;
    uint32_t max;
    uint32_t step;
    const char* unit;
    const char* const* labels = nullptr; // If set, shown instead of the number: labels[value]
    const char* zero_label = nullptr;    // If set, shown instead of the number when the value is 0 (e.g. "OFF")
};

// Returns the setting an EDIT_VALUE item controls, or nullptr if it has none.
static const MenuValue* menu_value(MenuItemID id)
{
    static const MenuValue koth_round_time = {&configured_round_time_seconds, ROUND_TIME_MIN_SECONDS, ROUND_TIME_MAX_SECONDS, ROUND_TIME_STEP_SECONDS, "s"};
    static const MenuValue koth_win_time = {&configured_win_time_seconds, WIN_TIME_MIN_SECONDS, WIN_TIME_MAX_SECONDS, WIN_TIME_STEP_SECONDS, "s"};
    static const MenuValue bomb_arm_length = {&configured_bomb_arm_length, BOMB_CODE_LENGTH_MIN, BOMB_CODE_LENGTH_MAX, BOMB_CODE_LENGTH_STEP, ""};
    static const MenuValue bomb_code_length = {&configured_bomb_code_length, BOMB_CODE_LENGTH_MIN, BOMB_CODE_LENGTH_MAX, BOMB_CODE_LENGTH_STEP, ""};
    static const MenuValue bomb_show_time = {&configured_bomb_show_time, 0, 1, 1, ""};
    static const MenuValue bomb_ttt_mode = {&configured_bomb_ttt_mode, 0, 1, 1, ""};
    static const MenuValue safe_rounds = {&configured_safe_rounds, SAFE_ROUNDS_MIN, SAFE_ROUNDS_MAX, 1, ""};
    static const MenuValue bomb_time = {&configured_bomb_time_seconds, BOMB_TIME_MIN_SECONDS, BOMB_TIME_MAX_SECONDS, BOMB_TIME_STEP_SECONDS, "s"};
    static const MenuValue beeper_volume = {&configured_beeper_volume_percent, BEEPER_VOLUME_MIN_PERCENT, BEEPER_VOLUME_MAX_PERCENT, BEEPER_VOLUME_STEP_PERCENT, "%"};
    static const MenuValue ear_safe_level = {&configured_ear_safe_level, BEEPER_VOLUME_MIN_PERCENT, BEEPER_VOLUME_MAX_PERCENT, BEEPER_VOLUME_STEP_PERCENT, ""};
    static const MenuValue beeper_enabled = {&configured_beeper_enabled, 0, 1, 1, ""};
    static const MenuValue beeper_tone = {&configured_beeper_tone, 0, TONE_COUNT - 1, 1, "", beep_tone_names};
    static const MenuValue talk_mode = {&configured_talk_mode, 0, TALK_MODE_COUNT - 1, 1, "", talk_mode_names};
    static const MenuValue talk_time = {&configured_talk_time_seconds, TALK_TIME_MIN_SECONDS, TALK_TIME_MAX_SECONDS, TALK_TIME_STEP_SECONDS, "s"};
    static const MenuValue talk_modules = {&configured_talk_modules, 0, TALK_MODULE_TYPES + TALK_MODULES_MAX, 1, "", talk_modules_labels};

    switch (id) {
        case KOTH_ROUND_TIME:  return &koth_round_time;
        case KOTH_WIN_TIME:    return &koth_win_time;
        case BOMB_CODE_LENGTH: return &bomb_code_length;
        case BOMB_ARM_LENGTH:  return &bomb_arm_length;
        case BOMB_TIME:        return &bomb_time;
        case BOMB_SHOW_TIME:   return &bomb_show_time;
        case BOMB_TTT_MODE:    return &bomb_ttt_mode;
        case SAFE_ROUNDS:      return &safe_rounds;
        case BEEPER_VOLUME:    return &beeper_volume;
        case BEEPER_TEST:      return &beeper_volume; // Pot sets VOLUME while hovering TEST BEEP
        case BEEPER_EAR_LEVEL: return &ear_safe_level;
        case BEEPER_ENABLED:   return &beeper_enabled;
        case BEEPER_TONE:      return &beeper_tone;
        case TALK_MODE:        return &talk_mode;
        case TALK_TIME:        return &talk_time;
        case TALK_MODULES:     return &talk_modules;
        default:               return nullptr;
    }
}

static void print_setting_value(const MenuValue& setting)
{
    if (setting.labels) {
        display.print(setting.labels[*setting.value]);
    } else if (setting.zero_label && *setting.value == 0) {
        display.print(setting.zero_label);
    } else {
        display.print_num("%d", *setting.value);
        display.print(setting.unit);
    }
}

// ---------------------------------------------------------------------------
// Typing a number into a menu value with the numpad
// ---------------------------------------------------------------------------

#define MENU_TYPED_MAX_DIGITS 5
static bool menu_typing = false;                    // Digits are being typed into the hovered value
static char menu_typed[MENU_TYPED_MAX_DIGITS + 1] = {};
static uint8_t menu_typed_length = 0;

// The number setting a menu item lets you type into, or nullptr (no value, a toggle, or named values)
static const MenuValue* menu_number_setting(const MenuItem& item)
{
    if (item.item_type != EDIT_VALUE && item.item_type != ACTION) {
        return nullptr;
    }
    const MenuValue* setting = menu_value(item.item_id);
    return setting && !setting->labels ? setting : nullptr;
}

// Digits in a setting's maximum: the most that can be typed
static uint8_t menu_max_digits(const MenuValue& setting)
{
    uint8_t digits = 1;
    for (uint32_t v = setting.max; v >= 10; v /= 10) {
        digits++;
    }
    return std::min<uint8_t>(digits, MENU_TYPED_MAX_DIGITS);
}

// Saves the typed number: clamped to the setting's range and snapped to the nearest step
static void menu_apply_typed(const MenuValue& setting)
{
    uint32_t value = (uint32_t) atoi(menu_typed);
    value = std::clamp<uint32_t>(value, setting.min, setting.max);
    value = setting.min + (value - setting.min + setting.step / 2) / setting.step * setting.step;
    *setting.value = std::min<uint32_t>(value, setting.max);
    printf("Typed %s -> %lu\n", menu_typed, (unsigned long) *setting.value);
}

// ---------------------------------------------------------------------------
// Controls hint on the bottom line of the screen
// ---------------------------------------------------------------------------

static uint8_t controls_line_y()
{
    return DISPLAY_HEIGHT - display.get_font_height();
}

// Show a message, then reboot into the USB bootloader (does not return)
static void enter_bootloader()
{
    printf("Entering bootloader\n");
    display.fill(0);
    display.set_cursor(0, 0);
    display.print("Entering\n\rBootloader...");
    display.render();
    gpio_put(INDICATOR_LED_PIN, 1);
    reset_usb_boot(1u << INDICATOR_LED_PIN, 0); // Bootrom lights the LED on USB activity (while flashing)
}

static void draw_controls_text(const char* text)
{
    display.set_cursor(0, controls_line_y());
    display.print(text);
}

// Menu list scrolling: the title line leaves 7 rows for items (the controls are on the box)
#define MENU_VISIBLE_ROWS 7
static uint8_t menu_scroll_top = 0; // Index of the first visible item

// 1 px scrollbar on the right edge over the item rows: dotted track, solid thumb.
// press_start_2p leaves each glyph's right column blank, so it doesn't touch text.
static void draw_menu_scrollbar(uint8_t item_count)
{
    const uint8_t x = DISPLAY_WIDTH - 1;
    const uint8_t track_top = display.get_font_height();
    const uint8_t track_height = MENU_VISIBLE_ROWS * display.get_font_height();
    uint8_t thumb_height = track_height * MENU_VISIBLE_ROWS / item_count;
    if (thumb_height < 3) thumb_height = 3;
    const uint8_t thumb_top = track_top + (track_height - thumb_height) * menu_scroll_top / (item_count - MENU_VISIBLE_ROWS);

    display.draw_line_dotted(x, track_top, x, track_top + track_height - 1);
    display.draw_fast_vline(thumb_top, thumb_top + thumb_height - 1, x);
}

// Draws the current menu into the display buffer. The main loop clears and renders the display.
void draw_menu()
{
    MenuItem& selected = selected_menu_item();

    if (green_led_test_active) {
        const bool led_on = green_led_test_on(to_ms_since_boot(get_absolute_time()));
        display.print("GREEN LED TEST\n\r\n\r");
        display.print("BLINKING\n\r");
        display.print(led_on ? "LED: ON" : "LED: OFF");
        draw_controls_text("ENTER: EXIT");
        return;
    }

    if (numpad_test_active) {
        // Keypad grid with held keys in brackets, e.g. " 1 [2] 3 "
        display.print("NUMPAD TEST\n\r");
        for (uint8_t row = 0; row < NUMPAD_ROWS; row++) {
            for (uint8_t col = 0; col < NUMPAD_COLS; col++) {
                uint8_t key = row * NUMPAD_COLS + col;
                char cell[4] = {' ', numpad_keymap[key], ' ', '\0'};
                if (numpad_held & (1u << key)) {
                    cell[0] = '[';
                    cell[2] = ']';
                }
                display.print(cell);
            }
            display.print("\n\r");
        }
        char last[2] = {numpad_test_last_key, '\0'};
        display.print("LAST:");
        display.print(last);
        display.print_num(" CNT:%d\n\r", numpad_test_press_count);
        draw_controls_text("ENTER: EXIT");
        return;
    }

    const bool blink_on = (to_ms_since_boot(get_absolute_time()) / MENU_VALUE_BLINK_MS) % 2u == 0u;

    if (led_test_active) {
        static const char* const mode_names[LED_TEST_MODE_COUNT] = {"COLOUR", "BRIGHT", "COUNT"};
        const uint32_t mode_values[LED_TEST_MODE_COUNT] = {led_test_hue_deg, led_test_brightness, led_test_count};
        display.print("LED TEST\n\r");
        for (uint8_t mode = 0; mode < LED_TEST_MODE_COUNT; mode++) {
            const bool selected_mode = mode == led_test_mode;
            display.print(selected_mode ? ">" : " ");
            display.print(mode_names[mode]);
            if (!selected_mode || blink_on) {
                display.print_num(" %d", mode_values[mode]);
            }
            display.print("\n\r");
        }
        draw_controls_text("*#:MODE ENT:EXIT");
        return;
    }

    // Print out MenuScreen Title
    display.print(current_menu_screen->display_name);
    display.print("\n\r");

    // Scroll only when the cursor would leave the visible window
    const uint8_t item_count = current_menu_screen->item_count;
    if (current_menu_index < menu_scroll_top) {
        menu_scroll_top = current_menu_index;
    } else if (current_menu_index >= menu_scroll_top + MENU_VISIBLE_ROWS) {
        menu_scroll_top = current_menu_index - MENU_VISIBLE_ROWS + 1;
    }
    const uint8_t max_scroll_top = item_count > MENU_VISIBLE_ROWS ? item_count - MENU_VISIBLE_ROWS : 0;
    if (menu_scroll_top > max_scroll_top) {
        menu_scroll_top = max_scroll_top;
    }
    uint8_t visible_end = menu_scroll_top + MENU_VISIBLE_ROWS;
    if (visible_end > item_count) {
        visible_end = item_count;
    }

    // Loop through the visible menu items. The selected item gets a ">" in front of its text.
    for (uint8_t menu_index = menu_scroll_top; menu_index < visible_end; menu_index++)
    {
        const MenuItem& item = current_menu_screen->items[menu_index];
        display.print(menu_index == current_menu_index ? ">" : " ");
        display.print(item.display_name);

        const MenuValue* setting = menu_value(item.item_id);
        // ACTION items with a value (TEST BEEP shows VOLUME) also take the pot
        if ((item.item_type == EDIT_VALUE || item.item_type == ACTION) && setting) {
            if (menu_typing && menu_index == current_menu_index) {
                // Typed digits with a blinking cursor
                display.print(" ");
                display.print(menu_typed);
                if (blink_on) {
                    display.print("_");
                }
            } else if (menu_index != current_menu_index || blink_on) {
                // The hovered value blinks to show the pot controls it
                display.print(" ");
                print_setting_value(*setting);
            }
        } else if (item.item_type == TOGGLE && setting) {
            // Blinks when hovered, like the other values (Enter flips it)
            if (menu_index != current_menu_index || blink_on) {
                display.print(*setting->value ? " ON" : " OFF");
            }
        }
        display.print("\n\r");
    }

    if (item_count > MENU_VISIBLE_ROWS) {
        draw_menu_scrollbar(item_count);
    }
}

// Moves the cursor to the next item (down the screen), wrapping to the top.
void menu_next()
{
    current_menu_index++;
    if (current_menu_index >= current_menu_screen->item_count)
        current_menu_index = 0;
}

// Moves the cursor to the previous item (up the screen), wrapping to the bottom.
void menu_prev()
{
    if (current_menu_index == 0)
        current_menu_index = current_menu_screen->item_count - 1;
    else
        current_menu_index--;
}

// Pot position when editing started. The value only follows the pot once it has moved
// more than POT_EDIT_ENGAGE_COUNTS from here, so starting an edit (or hovering) doesn't change the value.
static uint16_t edit_pot_start_raw = 0;
static bool edit_pot_engaged = false;
static const MenuItem* hover_item = nullptr; // Value item the pot is currently attached to in the menu list

// Smoothed pot reading in 1/16 ADC counts
static uint32_t pot_filtered_x16 = 0;

// Pot reading (0-4095) with the end deadzones applied
static uint16_t read_pot_raw()
{
    const int32_t raw = read_adc_averaged();
    const int32_t scaled = (raw - POT_RAW_MIN) * 4095 / (POT_RAW_MAX - POT_RAW_MIN);
    return (uint16_t) std::clamp<int32_t>(scaled, 0, 4095);
}

static void start_pot_edit()
{
    edit_pot_start_raw = read_pot_raw();
    edit_pot_engaged = false;
    pot_filtered_x16 = (uint32_t) edit_pot_start_raw << 4;
}

// Reads the pot through a simple running-average filter
static uint16_t read_pot_filtered()
{
    int32_t raw_x16 = (int32_t) read_pot_raw() << 4;
    int32_t filtered = (int32_t) pot_filtered_x16;
    filtered += (raw_x16 - filtered) >> POT_FILTER_SHIFT;
    pot_filtered_x16 = (uint32_t) filtered;
    return (uint16_t) (pot_filtered_x16 >> 4);
}


// Which band (0..band_count-1) a pot reading falls in. The pot range is split into equal bands,
// one per value, so min and max are as easy to hit as any other value.
static uint32_t pot_band(int32_t raw, uint32_t band_count)
{
    raw = std::clamp<int32_t>(raw, 0, 4095);
    uint32_t band = ((uint32_t) raw * band_count) / 4096u;
    return band < band_count ? band : band_count - 1;
}

// Maps a pot reading onto min..max in step increments, with hysteresis around the current value:
// the reading has to be clearly inside another value's band before the value changes.
static uint32_t pot_to_value(uint16_t raw, uint32_t current_value, uint32_t min_value, uint32_t max_value, uint32_t step)
{
    const uint32_t band_count = (max_value - min_value) / step + 1;
    const int32_t margin = (int32_t) std::min<uint32_t>(POT_HYSTERESIS_COUNTS, (4096u / band_count) * 2u / 5u);

    uint32_t current_band = current_value > min_value ? (current_value - min_value) / step : 0;
    if (current_band >= band_count) {
        current_band = band_count - 1;
    }

    uint32_t band = pot_band(raw, band_count);
    if (band > current_band) {
        band = std::max(current_band, pot_band((int32_t) raw - margin, band_count));
    } else if (band < current_band) {
        band = std::min(current_band, pot_band((int32_t) raw + margin, band_count));
    }
    return min_value + band * step;
}

// Moves *setting->value with the pot once the pot has been moved away from where the edit started.
static void update_value_from_pot(const MenuValue& setting)
{
    uint16_t raw = read_pot_filtered();
    if (!edit_pot_engaged && abs((int)raw - (int)edit_pot_start_raw) > POT_EDIT_ENGAGE_COUNTS) {
        edit_pot_engaged = true;
    }
    if (edit_pot_engaged) {
        *setting.value = pot_to_value(raw, *setting.value, setting.min, setting.max, setting.step);
    }
}

// Handles inputs in the menus. During editing, updates the value via the pot and enter will save and exit.
// Otherwise handles navigation and enter on the selected item.
void handle_menu()
{
    MenuItem& selected = selected_menu_item();

    // Green LED test screen: blinks until Enter is pressed
    if (green_led_test_active) {
        if (btn_pressed[BUTTON_ENTER]) {
            green_led_test_active = false;
        }
        return;
    }

    // Numpad test screen: show keys until Enter is pressed
    if (numpad_test_active) {
        char key = numpad_get_key();
        if (key) {
            numpad_test_last_key = key;
            numpad_test_press_count++;
        }
        if (btn_pressed[BUTTON_ENTER]) {
            numpad_test_active = false;
        }
        return;
    }

    // LED test screen: * / # pick what the pot controls, Enter exits
    if (led_test_active) {
        char key = numpad_get_key();
        if (key == '*' || key == '#') {
            led_test_mode = (key == '#')
                ? (led_test_mode + 1) % LED_TEST_MODE_COUNT
                : (led_test_mode + LED_TEST_MODE_COUNT - 1) % LED_TEST_MODE_COUNT;
            start_pot_edit();
        }

        const MenuValue mode_settings[LED_TEST_MODE_COUNT] = {
            {&led_test_hue_deg, 0, 360 - LED_TEST_HUE_STEP_DEG, LED_TEST_HUE_STEP_DEG, ""},
            {&led_test_brightness, 0, 255, LED_TEST_BRIGHTNESS_STEP, ""},
            {&led_test_count, 0, NUM_LEDS, 1, ""},
        };
        update_value_from_pot(mode_settings[led_test_mode]);

        if (btn_pressed[BUTTON_ENTER]) {
            led_test_active = false;
        }
        return;
    }

    // Typing a number: digits add, * deletes (or cancels when empty), # cancels, Enter saves.
    // Takes every key while typing, so * and # don't move the cursor and Enter doesn't also act.
    const MenuValue* number_setting = menu_number_setting(selected);
    const char typed_key = numpad_get_key();
    if (menu_typing) {
        if (!number_setting) {
            menu_typing = false; // Shouldn't happen: the cursor can't move while typing
            return;
        }
        if (typed_key >= '0' && typed_key <= '9' && menu_typed_length < menu_max_digits(*number_setting)) {
            menu_typed[menu_typed_length++] = typed_key;
            menu_typed[menu_typed_length] = '\0';
        } else if (typed_key == '*') {
            if (menu_typed_length > 0) {
                menu_typed[--menu_typed_length] = '\0';
            }
            if (menu_typed_length == 0) {
                menu_typing = false;
            }
        } else if (typed_key == '#') {
            menu_typing = false;
        } else if (btn_pressed[BUTTON_ENTER]) {
            menu_apply_typed(*number_setting);
            menu_typing = false;
            start_pot_edit(); // The knob must turn again before it overwrites the typed value
        }
        return;
    }
    if (number_setting && typed_key >= '0' && typed_key <= '9') {
        menu_typing = true;
        menu_typed[0] = typed_key;
        menu_typed[1] = '\0';
        menu_typed_length = 1;
        return;
    }

    // Enter button pressed, look at current menu item and perform action based on item type and id.
    if (btn_pressed[BUTTON_ENTER]) {
        switch (selected.item_type) {
            case START_GAME:
                printf("Selected GAME START\n");
                active_mode = GameMode::KOTH;
                round_start_requested = true;
                menu_active = false;
                break;

            case OPEN_MENU:
                if (selected.target) {
                    printf("Opening menu: %s\n", selected.target->display_name);
                    selected.target->parent = current_menu_screen;
                    open_menu(selected.target);
                }
                break;

            case BACK:
                if (current_menu_screen->parent) {
                    printf("Going back to previous menu\n");
                    open_menu(current_menu_screen->parent);
                }
                break;

            case EDIT_VALUE:
                break; // The knob or typed digits change it

            case TOGGLE:
            {
                const MenuValue* setting = menu_value(selected.item_id);
                if (setting) {
                    *setting->value = *setting->value ? 0 : 1;
                }
                break;
            }

            case ACTION:
                if (selected.item_id == ENTER_BOOTLOADER) {
                    enter_bootloader();
                } else if (selected.item_id == BOMB_START) {
                    printf("Bomb game start\n");
                    active_mode = GameMode::BOMB;
                    bomb_start_requested = true;
                    menu_active = false;
                } else if (selected.item_id == SAFE_START) {
                    printf("Safe game start\n");
                    active_mode = GameMode::SAFE;
                    safe_start_requested = true;
                    menu_active = false;
                } else if (selected.item_id == COMBO_START) {
                    printf("Safe+bomb game start\n");
                    active_mode = GameMode::COMBO;
                    combo_start_requested = true;
                    menu_active = false;
                } else if (selected.item_id == TALK_START) {
                    printf("Talk & defuse game start\n");
                    active_mode = GameMode::TALK;
                    talk_start_requested = true;
                    menu_active = false;
                } else if (selected.item_id == LED_TEST) {
                    led_test_active = true;
                    start_pot_edit();
                } else if (selected.item_id == BEEPER_TEST) {
                    beeper_test_requested = BeeperTest::VOLUME;
                } else if (selected.item_id == BEEPER_EAR_LEVEL) {
                    beeper_test_requested = BeeperTest::EAR;
                } else if (selected.item_id == GREEN_LED_TEST) {
                    green_led_test_active = true;
                } else if (selected.item_id == NUMPAD_TEST) {
                    numpad_test_active = true;
                    numpad_test_last_key = '-';
                    numpad_test_press_count = 0;
                }
                break;
        }
        return;
    }

    // Navigation: numpad * moves up and # moves down; blue/red buttons still work too
    char key = numpad_get_key();
    if (btn_pressed[BUTTON_BLUE] || key == '#') {
        menu_next();
    } else if (btn_pressed[BUTTON_RED] || key == '*') {
        menu_prev();
    }

    // Hover editing: the pot changes the value under the cursor.
    // Moving onto a new item resets the pot engage check so a resting pot doesn't overwrite it.
    const MenuItem& hovered = selected_menu_item();
    const MenuValue* setting = menu_value(hovered.item_id);
    if ((hovered.item_type == EDIT_VALUE || hovered.item_type == ACTION) && setting) {
        if (&hovered != hover_item) {
            hover_item = &hovered;
            start_pot_edit();
        } else {
            update_value_from_pot(*setting);
        }
    } else {
        hover_item = nullptr;
    }
}
// Buzzer
enum class BeepPattern {
    NONE,
    ONE_HZ,
    TWO_HZ,
    THREE_HZ,
    DOUBLE_ONE_HZ,
    TRIPLE_ONE_HZ,
    START_GAME,
    GAME_OVER,
    OVERTIME,  // Beeps speed up from 1 Hz to 7 Hz as the countdown runs out
    TTT_BOMB,  // Beep period = seconds left / TTT_BEEP_PERIOD_DIVISOR
    SAFE_PROXIMITY, // Safe picking: beeps faster the closer the dial is to the target (low tone)
    SAFE_WRONG,     // Safe picking: one long low beep, once
    COMBO,          // SAFE+BOMB: bomb beeps (TTT rate) with quiet safe proximity beeps in the gaps
    DEFUSED,   // Three quick beeps, once
    MORSE,     // Radio module: "GRIN TECHNOLOGIES" in Morse, on a loop
    TEST_BEEP  // One beep, once (System > Beeper > Test beep)
};

struct BuzzerState {
    BeepPattern pattern = BeepPattern::NONE;
    uint32_t next_change_ms = 0;
    uint8_t beep_count = 0;
    bool on = false;
};

static BuzzerState buzzer;

// "GRIN TECHNOLOGIES" in Morse units, alternating beep and gap (dot 1, dash 3, gap 1 inside a letter,
// 3 between letters, 7 between words, 14 before it repeats)
static const uint8_t morse_units[] = {
    3, 1, 3, 1, 1, 3, 1, 1, 3, 1, 1, 3, 1, 1, 1, 3,
    3, 1, 1, 7, 3, 3, 1, 3, 3, 1, 1, 1, 3, 1, 1, 3,
    1, 1, 1, 1, 1, 1, 1, 3, 3, 1, 1, 3, 3, 1, 3, 1,
    3, 3, 1, 1, 3, 1, 1, 1, 1, 3, 3, 1, 3, 1, 3, 3,
    3, 1, 3, 1, 1, 3, 1, 1, 1, 3, 1, 3, 1, 1, 1, 1,
    1, 14,
};
#define MORSE_ELEMENTS (sizeof(morse_units) / sizeof(morse_units[0]))

// The buzzer pin is driven by PWM.
// HIGH tone:       PWM runs at BUZZER_PWM_FREQ_HZ (inaudible) and the duty cycle sets the volume.
//                  At 100% volume the level is above wrap, so the pin is simply held high.
// LOW/MEDIUM tone: PWM runs at the tone frequency with up to 50% duty (scaled by volume), mixing that
//                  tone with the active buzzer's built-in one.
static uint16_t buzzer_pwm_wrap = 0;
static bool indicator_follows_beeper = false; // Set each loop: the indicator LED lights with every beep (in a game, not the menus)
static bool indicator_extra_on = false;       // Set each loop: key flash / penalty / time warning blinks
static bool indicator_override = false;       // Set each loop: the indicator LED shows only indicator_override_on
static bool indicator_override_on = false;    // (TALK & DEFUSE uses the LED as a bomb indicator)
static bool safe_sound_style = false;     // Safe pick in play: every sound uses the LOW tone at SAFE_BEEP_VOLUME_PERCENT
static bool indicator_lamp_on = false;     // What the green indicator LED is showing right now (Safe Pick mirrors it on the rope)
// SAFE+BOMB: the COMBO pattern runs a bomb beep timer and a safe beep timer on the one buzzer.
// The timers are independent; when both beep at once the bomb is heard, but the green LED still
// shows the safe beep.
enum ComboSource { COMBO_SOURCE_NONE, COMBO_SOURCE_BOMB, COMBO_SOURCE_SAFE };
static ComboSource combo_source = COMBO_SOURCE_NONE;          // Which beep is sounding right now
static uint32_t combo_safe_distance = SAFE_DETECT_RANGE + 1;  // Safe feedback distance; out of range = no safe beeps
static bool combo_safe_beep_on = false;                       // Safe timer's beep is on (drives the green LED)
struct ComboBeeper
{
    uint32_t bomb_next_ms = 0;
    uint32_t bomb_on_until_ms = 0;
    uint32_t safe_next_ms = 0;
    uint32_t safe_on_until_ms = 0;
};
static ComboBeeper combo_beeper;

// Safe proximity beep period: SAFE_BEEP_PERIOD_FAR_MS at the edge of the range down to SAFE_BEEP_PERIOD_NEAR_MS
static uint32_t safe_beep_period_ms(uint32_t feedback_distance)
{
    float closeness = 1.0f - (float) feedback_distance / (float) SAFE_DETECT_RANGE;
    closeness = std::clamp(closeness, 0.0f, 1.0f);
    return SAFE_BEEP_PERIOD_FAR_MS
        - (uint32_t) ((SAFE_BEEP_PERIOD_FAR_MS - SAFE_BEEP_PERIOD_NEAR_MS) * closeness * closeness);
}

static uint32_t buzzer_level_override = 0; // Non-zero: sound level (1-100) that replaces TONE and VOLUME (TTT bomb beeps)
static uint32_t buzzer_pwm_freq_hz = 0;

static void buzzer_set_pwm_freq(uint32_t freq_hz) {
    if (freq_hz == buzzer_pwm_freq_hz) {
        return;
    }
    const uint slice = pwm_gpio_to_slice_num(BUZZER_PIN);
    const uint32_t sys_hz = clock_get_hz(clk_sys);
    // Smallest integer clock divider that keeps wrap within 16 bits
    uint32_t divider = sys_hz / (freq_hz * 65536u) + 1u;
    if (divider > 255u) {
        divider = 255u;
    }
    buzzer_pwm_wrap = (uint16_t) (sys_hz / (divider * freq_hz) - 1u);
    pwm_set_clkdiv_int_frac(slice, (uint8_t) divider, 0);
    pwm_set_wrap(slice, buzzer_pwm_wrap);
    buzzer_pwm_freq_hz = freq_hz;
}

static void buzzer_init() {
    gpio_set_function(BUZZER_PIN, GPIO_FUNC_PWM);
    const uint slice = pwm_gpio_to_slice_num(BUZZER_PIN);
    pwm_config config = pwm_get_default_config();
    pwm_init(slice, &config, false);
    buzzer_set_pwm_freq(BUZZER_PWM_FREQ_HZ);
    pwm_set_gpio_level(BUZZER_PIN, 0);
    pwm_set_enabled(slice, true);
}

// Applies on/off plus the volume, tone and sound on/off settings. Called on every pattern change and
// once per loop, so settings changes take effect immediately.
// Red capping uses the medium tone and Blue capping the high tone so teams can tell them apart.
// Everything else uses the TONE setting.
// Maps a sound level (1-100) onto a tone and volume: MED for the quiet half, HIGH for the loud half
static void sound_level_to_tone_volume(uint32_t sound_level, BeepTone* tone, uint32_t* volume_percent)
{
    sound_level = std::clamp<uint32_t>(sound_level, 1u, 100u);
    if (sound_level <= SOUND_LEVEL_SPLIT) {
        *tone = TONE_MEDIUM;
        *volume_percent = SOUND_LEVEL_MED_MIN
            + (sound_level - 1u) * (SOUND_LEVEL_MED_MAX - SOUND_LEVEL_MED_MIN) / (SOUND_LEVEL_SPLIT - 1u);
    } else {
        *tone = TONE_HIGH;
        *volume_percent = SOUND_LEVEL_HIGH_MIN
            + (sound_level - SOUND_LEVEL_SPLIT) * (SOUND_LEVEL_HIGH_MAX - SOUND_LEVEL_HIGH_MIN) / (100u - SOUND_LEVEL_SPLIT);
    }
}

// Tone and volume for the current sound
static void current_tone_volume(BeepTone* tone, uint32_t* volume_percent) {
    if (safe_sound_style) {
        *tone = TONE_LOW;
        *volume_percent = SAFE_BEEP_VOLUME_PERCENT;
        return;
    }
    if (buzzer.pattern == BeepPattern::COMBO && combo_source == COMBO_SOURCE_SAFE) {
        *tone = TONE_LOW;
        *volume_percent = SAFE_BEEP_VOLUME_PERCENT;
        return;
    }
    if (buzzer_level_override) {
        sound_level_to_tone_volume(buzzer_level_override, tone, volume_percent);
        return;
    }
    *volume_percent = configured_beeper_volume_percent;
    const bool auto_tone = configured_beeper_tone == TONE_AUTO;
    switch (buzzer.pattern) {
        case BeepPattern::TRIPLE_ONE_HZ: // Red capping: always MED; with AUTO, quiet VOLUMEs use the MED part of the scale
            *tone = TONE_MEDIUM;
            if (auto_tone && configured_beeper_volume_percent <= SOUND_LEVEL_SPLIT) {
                sound_level_to_tone_volume(configured_beeper_volume_percent, tone, volume_percent);
            }
            break;
        case BeepPattern::DOUBLE_ONE_HZ: // Blue capping: HIGH, or with AUTO the full scale (MED when quiet)
            *tone = TONE_HIGH;
            if (auto_tone) {
                sound_level_to_tone_volume(configured_beeper_volume_percent, tone, volume_percent);
            }
            break;
        case BeepPattern::SAFE_PROXIMITY:
        case BeepPattern::SAFE_WRONG:    *tone = TONE_LOW;    break; // Quieter, so it can run constantly
        default:
            if (auto_tone) {
                sound_level_to_tone_volume(configured_beeper_volume_percent, tone, volume_percent);
            } else {
                *tone = (BeepTone) configured_beeper_tone;
            }
            break;
    }
}

static void buzzer_output(bool on) {
    // Follows the beep pattern even when the sound is muted (SOUND off)
    // In the SAFE+BOMB safe stage it follows only the safe beep timer (even while a bomb beep is sounding)
    const bool led_beep = buzzer.pattern == BeepPattern::COMBO ? combo_safe_beep_on : on;
    indicator_lamp_on = indicator_override ? indicator_override_on
                                           : (indicator_follows_beeper && led_beep) || indicator_extra_on;
    gpio_put(INDICATOR_LED_PIN, indicator_lamp_on);
    BeepTone tone;
    uint32_t volume_percent;
    current_tone_volume(&tone, &volume_percent);
    const bool tone_on = tone != TONE_HIGH;
    buzzer_set_pwm_freq(tone == TONE_LOW ? BEEPER_TONE_LOW_HZ
                      : tone == TONE_MEDIUM ? BEEPER_TONE_MEDIUM_HZ
                      : BUZZER_PWM_FREQ_HZ);

    uint32_t level = 0;
    if (on && configured_beeper_enabled) {
        const uint32_t full = (uint32_t) buzzer_pwm_wrap + 1u;
        level = tone_on
            ? full * volume_percent / 200u  // up to 50% duty square wave
            : full * volume_percent / 100u;
    }
    pwm_set_gpio_level(BUZZER_PIN, (uint16_t) std::min<uint32_t>(level, 0xFFFFu));
}

// Repeating beep patterns
static void start_beep_pattern(BeepPattern pattern, uint32_t now_ms) {

    // Already running this pattern
    if (buzzer.pattern == pattern) {
        return;
    }

    buzzer.pattern = pattern;
    buzzer.beep_count = 0;
    buzzer.on = false;
    buzzer.next_change_ms = now_ms;

    buzzer_output(false);
}

// For one shot patterns
static void play_beep_pattern_once(BeepPattern pattern, uint32_t now_ms) {

    buzzer.pattern = pattern;
    buzzer.beep_count = 0;
    buzzer.on = false;
    buzzer.next_change_ms = now_ms;

    buzzer_output(false);
}

static void stop_buzzer() {
    if (buzzer.pattern == BeepPattern::NONE) {
        return;
    }
    buzzer.pattern = BeepPattern::NONE;
    buzzer.on = false;
    buzzer_output(false);
}

// countdown_remaining_ms / countdown_total_ms drive how fast the OVERTIME pattern beeps.
static void update_buzzer(uint32_t now_ms, uint32_t countdown_remaining_ms, uint32_t countdown_total_ms) {
    if (buzzer.pattern == BeepPattern::NONE) {
        return;
    }

    if (now_ms < buzzer.next_change_ms) {
        return;
    }

    switch (buzzer.pattern) {

        case BeepPattern::ONE_HZ:
            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);

            if (buzzer.on) {
                buzzer.next_change_ms = now_ms + 100;
            } else {
                buzzer.next_change_ms = now_ms + 900;
            }
            break;


        case BeepPattern::TWO_HZ:
            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);

            if (buzzer.on) {
                buzzer.next_change_ms = now_ms + 100;
            } else {
                buzzer.next_change_ms = now_ms + 400;
            }
            break;


        case BeepPattern::THREE_HZ:
            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);

            if (buzzer.on) {
                buzzer.next_change_ms = now_ms + 100;
            } else {
                buzzer.next_change_ms = now_ms + 233;
            }
            break;


        case BeepPattern::DOUBLE_ONE_HZ:

            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);

            if (buzzer.on) {
                buzzer.next_change_ms = now_ms + 100;
            } else {
                buzzer.beep_count++;

                if (buzzer.beep_count < 2) {
                    // Short gap before second beep
                    buzzer.next_change_ms = now_ms + 150;
                } else {
                    // Wait for next pair
                    buzzer.beep_count = 0;
                    buzzer.next_change_ms = now_ms + 650;
                }
            }
            break;
        case BeepPattern::TRIPLE_ONE_HZ:

            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);

            if (buzzer.on) {
                buzzer.next_change_ms = now_ms + 100;
            } else {
                buzzer.beep_count++;

                if (buzzer.beep_count < 3) {
                    // Short gap before second beep
                    buzzer.next_change_ms = now_ms + 100;
                } else {
                    // Wait for next pair
                    buzzer.beep_count = 0;
                    buzzer.next_change_ms = now_ms + 600;
                }
            }
            break;
        case BeepPattern::START_GAME:
            // Times are added to the previous change time (not now_ms) so loop delays don't accumulate
            // and the beeps stay locked to the LED countdown.
            // One short beep per second left (ROUND_START_TIME beeps), then a solid tone for
            // ROUND_START_END_BEEP_DURATION starting exactly when the countdown reaches 0.
            if (buzzer.beep_count < ROUND_START_TIME) {

                buzzer.on = !buzzer.on;
                buzzer_output(buzzer.on);

                if (buzzer.on) {
                    buzzer.next_change_ms += 100;
                } else {
                    buzzer.beep_count++;
                    buzzer.next_change_ms += 900; // Rest of the second
                }

            } else if (!buzzer.on) {
                // Countdown reached 0: start the solid tone
                buzzer.on = true;
                buzzer_output(true);
                buzzer.next_change_ms += ROUND_START_END_BEEP_DURATION;
            } else {
                // Finished ROUND_START_END_BEEP_DURATION second solid tone
                buzzer.on = false;
                buzzer_output(false);
                buzzer.pattern = BeepPattern::NONE;
            }
            break;
        case BeepPattern::GAME_OVER:
            // 3 seconds ON, then OFF
            if (!buzzer.on) {
                buzzer.on = true;
                buzzer_output(true);
                buzzer.next_change_ms = now_ms + 3000;
            }
            else {
                buzzer.on = false;
                buzzer_output(false);
                buzzer.pattern = BeepPattern::NONE;
            }

            break;
        case BeepPattern::OVERTIME:
        {
            float remaining_ratio = (float)countdown_remaining_ms / countdown_total_ms;

            remaining_ratio = std::clamp(
                remaining_ratio, 0.0f, 1.0f
            );

            float progress = 1.0f - remaining_ratio;

            // Nonlinear acceleration: 1 Hz -> 7 Hz
            float frequency = 1.0f + 6.0f * (progress * progress);

            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);

            if (buzzer.on) {
                buzzer.next_change_ms = now_ms + 100;
            }
            else {
                uint32_t off_ms;
                uint32_t period_ms =
                    (uint32_t)(1000.0f / frequency);
                
                    if (period_ms > 100){
                        off_ms = period_ms - 100;
                    } else {
                        off_ms = 1;
                    }

                buzzer.next_change_ms = now_ms + off_ms;
            }
            break;
        }
        case BeepPattern::TTT_BOMB:
        {
            const uint32_t period_ms = countdown_remaining_ms / TTT_BEEP_PERIOD_DIVISOR;
            const uint32_t on_ms = std::max<uint32_t>(std::min<uint32_t>(TTT_BEEP_ON_MS, period_ms / 2u), 10u);

            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);
            // Off time is worked out when the beep ends, from the time left at that moment
            buzzer.next_change_ms = now_ms + (buzzer.on ? on_ms : std::max<uint32_t>(period_ms - on_ms, 10u));
            break;
        }
        case BeepPattern::MORSE:
            // beep_count steps through morse_units: even entries are beeps, odd ones the gaps after them
            if (buzzer.beep_count >= MORSE_ELEMENTS) {
                buzzer.beep_count = 0;
            }
            buzzer.on = buzzer.beep_count % 2u == 0u;
            buzzer_output(buzzer.on);
            buzzer.next_change_ms = now_ms + morse_units[buzzer.beep_count] * MORSE_UNIT_MS;
            buzzer.beep_count++;
            break;
        case BeepPattern::DEFUSED:
            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);

            if (buzzer.on) {
                buzzer.next_change_ms = now_ms + 80;
            } else {
                buzzer.beep_count++;
                if (buzzer.beep_count < 3) {
                    buzzer.next_change_ms = now_ms + 80;
                } else {
                    buzzer.pattern = BeepPattern::NONE;
                }
            }
            break;
        case BeepPattern::SAFE_PROXIMITY:
        {
            // countdown_remaining_ms = feedback distance to the target
            const uint32_t period_ms = safe_beep_period_ms(countdown_remaining_ms);

            buzzer.on = !buzzer.on;
            buzzer_output(buzzer.on);
            if (buzzer.on) {
            }
            buzzer.next_change_ms = now_ms + (buzzer.on ? SAFE_BEEP_ON_MS : period_ms - SAFE_BEEP_ON_MS);
            break;
        }
        case BeepPattern::COMBO:
        {
            // countdown_remaining_ms = bomb time left; safe distance comes from combo_safe_distance
            ComboBeeper& combo = combo_beeper;
            if ((int32_t) (now_ms - combo.bomb_next_ms) >= 0) {
                const uint32_t period_ms = std::max<uint32_t>(countdown_remaining_ms / TTT_BEEP_PERIOD_DIVISOR, 20u);
                const uint32_t on_ms = std::max<uint32_t>(std::min<uint32_t>(TTT_BEEP_ON_MS, period_ms / 2u), 10u);
                combo.bomb_on_until_ms = now_ms + on_ms;
                combo.bomb_next_ms = now_ms + period_ms;
            }
            if (combo_safe_distance <= SAFE_DETECT_RANGE && (int32_t) (now_ms - combo.safe_next_ms) >= 0) {
                combo.safe_on_until_ms = now_ms + SAFE_BEEP_ON_MS;
                combo.safe_next_ms = now_ms + safe_beep_period_ms(combo_safe_distance);
            }
            const bool bomb_on = (int32_t) (now_ms - combo.bomb_on_until_ms) < 0;
            combo_safe_beep_on = (int32_t) (now_ms - combo.safe_on_until_ms) < 0;
            const bool safe_on = !bomb_on && combo_safe_beep_on; // Bomb is heard if both are on
            combo_source = bomb_on ? COMBO_SOURCE_BOMB : safe_on ? COMBO_SOURCE_SAFE : COMBO_SOURCE_NONE;
            buzzer.on = bomb_on || safe_on;
            buzzer_output(buzzer.on);
            buzzer.next_change_ms = now_ms; // Checked every loop
            break;
        }
        case BeepPattern::SAFE_WRONG:
            if (!buzzer.on) {
                buzzer.on = true;
                buzzer_output(true);
                buzzer.next_change_ms = now_ms + SAFE_WRONG_BEEP_MS;
            } else {
                buzzer.on = false;
                buzzer_output(false);
                buzzer.pattern = BeepPattern::NONE;
            }
            break;
        case BeepPattern::TEST_BEEP:
            if (!buzzer.on) {
                buzzer.on = true;
                buzzer_output(true);
                buzzer.next_change_ms += TEST_BEEP_MS;
            } else {
                buzzer.on = false;
                buzzer_output(false);
                buzzer.pattern = BeepPattern::NONE;
            }
            break;
        case BeepPattern::NONE:
            break;
    }
}

static uint32_t hsv_to_grb(uint16_t hue, uint8_t saturation, uint8_t value) {
    uint8_t red = 0;
    uint8_t green = 0;
    uint8_t blue = 0;

    const uint16_t maxHue = 6 * 255;
    hue %= maxHue;
    const uint8_t section = hue / 255;
    const uint8_t offset = hue % 255;
    const uint32_t chroma = (uint32_t) value * saturation / 255;
    const uint8_t x = (uint8_t) ((uint32_t) chroma * offset / 255);
    const uint8_t m = value - chroma;

    switch (section) {
        case 0:
            red = value;
            green = x + m;
            blue = m;
            break;
        case 1:
            red = x + m;
            green = value;
            blue = m;
            break;
        case 2:
            red = m;
            green = value;
            blue = x + m;
            break;
        case 3:
            red = m;
            green = x + m;
            blue = value;
            break;
        case 4:
            red = x + m;
            green = m;
            blue = value;
            break;
        case 5:
            red = value;
            green = m;
            blue = x + m;
            break;
    }

    return urgb_u32(red, green, blue);
}

static uint32_t hsv_to_grb_scaled(uint16_t hue, float brightness_scale) {
    // Convert HSV to GRB with scaled brightness (value component).
    // This creates a simpler dim effect compared to gamma-corrected intensity scaling.
    uint8_t scaled_value = (uint8_t)(255.0f * brightness_scale + 0.5f);
    return hsv_to_grb(hue, 255, scaled_value);
}

static uint32_t scale_color_intensity(uint32_t pixel_grb, float scale) {
    const float gamma = 2.2f;
    const float inv_gamma = 1.0f / gamma;

    uint8_t old_r = (pixel_grb & 0xFF00) >> 8;
    uint8_t old_g = (pixel_grb & 0xFF0000) >> 16;
    uint8_t old_b = pixel_grb & 0xFF;

    float new_r = powf(old_r / 255.0f, gamma);
    float new_g = powf(old_g / 255.0f, gamma);
    float new_b = powf(old_b / 255.0f, gamma);

    new_r *= scale;
    new_g *= scale;
    new_b *= scale;

    new_r = powf(new_r, inv_gamma) * 255.0f + 0.5f;
    new_g = powf(new_g, inv_gamma) * 255.0f + 0.5f;
    new_b = powf(new_b, inv_gamma) * 255.0f + 0.5f;

    return urgb_u32((uint8_t) new_r, (uint8_t) new_g, (uint8_t) new_b);
}

static uint32_t blend_colors(uint32_t color_a, uint32_t color_b, float rate) {
    const float gamma = 2.2f;
    const float inv_gamma = 1.0f / gamma;

    uint8_t a_r = (color_a & 0xFF00) >> 8;
    uint8_t a_g = (color_a & 0xFF0000) >> 16;
    uint8_t a_b = color_a & 0xFF;

    uint8_t b_r = (color_b & 0xFF00) >> 8;
    uint8_t b_g = (color_b & 0xFF0000) >> 16;
    uint8_t b_b = color_b & 0xFF;

    float new_r = (1.0f - rate) * powf(a_r / 255.0f, gamma) + rate * powf(b_r / 255.0f, gamma);
    float new_g = (1.0f - rate) * powf(a_g / 255.0f, gamma) + rate * powf(b_g / 255.0f, gamma);
    float new_b = (1.0f - rate) * powf(a_b / 255.0f, gamma) + rate * powf(b_b / 255.0f, gamma);

    new_r = powf(new_r, inv_gamma) * 255.0f + 0.5f;
    new_g = powf(new_g, inv_gamma) * 255.0f + 0.5f;
    new_b = powf(new_b, inv_gamma) * 255.0f + 0.5f;

    return urgb_u32((uint8_t) new_r, (uint8_t) new_g, (uint8_t) new_b);
}


// Fills bar with the moving led pattern of bright, dim and very dim 
static void fill_bar(uint32_t bright_color, uint32_t dim_color,
    uint32_t very_dim_color, int phase) {
    for (int pixel_index = 0; pixel_index < NUM_LEDS; ++pixel_index) {
        // Shift the repeating pattern across the strip using the phase offset.
        const int pattern_position = (pixel_index + phase) % PATTERN_PERIOD;

        // Bright section: the leading portion of the moving pattern.
        if (pattern_position < PATTERN_BRIGHT_LEDS) {
            put_pixel(bright_color);
        }
        // Dim section: the middle portion of the moving pattern.
        else if (pattern_position < PATTERN_BRIGHT_LEDS + PATTERN_DIM_LEDS) {
            put_pixel(dim_color);
        }
        // Very dim section: the trailing portion of the moving pattern.
        else if (pattern_position < PATTERN_BRIGHT_LEDS +
            PATTERN_DIM_LEDS + PATTERN_VERY_DIM_LEDS) {
            put_pixel(very_dim_color);
        }
    }
}

// Renders the KOTH rope as a split bar with the two teams on opposite ends.
// Blue is on the LED 0 side and Red is on the far end of the strip.
// The score fill grows outward from the middle of the rope toward each team's end.
static void render_rope(uint32_t blue_color, uint32_t red_color,
    uint32_t neutral_color, uint32_t round_timer_color, uint32_t overtime_timer_color,
    uint32_t blue_time_ms, uint32_t red_time_ms, uint32_t win_time_ms,
    bool blue_capping, bool red_capping, bool blue_won, bool red_won,
    bool round_start_active, bool round_active, bool tie_game, bool overtime_active,
    uint32_t now_ms,
    uint32_t round_start_ms, uint32_t round_time_ms, uint32_t overtime_end_time_ms,
    uint32_t overtime_current_max_time_ms, uint32_t round_start_countdown_ms,
    uint32_t round_start_duration_ms,
    int phase_index) {
    const int center = NUM_LEDS / 2;

    float round_progress = 0.0f;
    if (round_active && round_time_ms > 0u) {
        const uint32_t round_elapsed_ms = now_ms - round_start_ms;
        if (round_elapsed_ms < round_time_ms) {
            round_progress = (float) round_elapsed_ms / (float) round_time_ms;
        } else {
            round_progress = 1.0f;
        }
    }

    const int timer_distance = (int) (round_progress * center);

    // Countdown drains in whole-second chunks: full bar at 10s left, 1/10 bar at 1s left.
    int round_start_lit_distance = 0;
    if (round_start_active && round_start_duration_ms > 0u) {
        uint32_t round_start_elapsed_ms = now_ms - round_start_countdown_ms;
        if (round_start_elapsed_ms < round_start_duration_ms) {
            uint32_t total_seconds = round_start_duration_ms / 1000u;
            uint32_t seconds_left = total_seconds - round_start_elapsed_ms / 1000u;
            round_start_lit_distance = (int) ((seconds_left * center) / total_seconds);
        }
    }

    // When the countdown hits 0, the whole bar flashes green while the start tone plays.
    const bool round_go_flash = round_active &&
        (now_ms - round_start_ms) < ROUND_START_END_BEEP_DURATION;

    // Calculate a separate phase for the slower winning pattern
    float winning_phase = 0.0f;
    if (round_active || overtime_active) {
        winning_phase = (float)((now_ms - round_start_ms)) * PATTERN_SPEED_WINNING / 10.0f;  // Scaled to match cycle timing
        while (winning_phase >= PATTERN_PERIOD) {
            winning_phase -= PATTERN_PERIOD;
        }
    }
    const int winning_phase_index = (int) winning_phase;

    uint32_t pixel_color_bright;
    uint32_t pixel_color_dim;
    uint32_t pixel_color_very_dim;

    // Each team fills from the center of the rope out to their end.
    // Even a tiny score should light at least one LED, since the rope should always show activity.
    // Using floating-point fill allows for smooth fading at the LED boundary.
    float blue_fill = 0.0f;
    float red_fill = 0.0f;

    blue_fill = (blue_time_ms * center) / (float)win_time_ms;

    red_fill = (red_time_ms * center) / (float)win_time_ms;

    // End-of-round flash: the winning team color pulses while the strip is otherwise idle.
    const bool flash_winner = !round_active && !tie_game && (blue_won || red_won);
    bool flash_on = false;
    
    flash_on = ((now_ms / FLASH_TIME_MS) % 2u) == 0u;

    // Loop through each pixel
    for (uint8_t pixel_index = 0; pixel_index < NUM_LEDS; pixel_index++) {
        uint32_t pixel_color = neutral_color; // Start pixel off

        // Pre Round start countdown state
        if (round_start_active) {
            int distance_from_center = 0;
            if (pixel_index < center) {
                distance_from_center = center - pixel_index;
            } else {
                distance_from_center = pixel_index - center + 1;
            }
            if (distance_from_center <= round_start_lit_distance) {
                pixel_color = red_color;
            }
        }

        // Keep the center neutral unless a team has actual fill
        if (!round_start_active && pixel_index < center) {
            const float distance_from_center = center - pixel_index;

            // Blue side fills from the middle toward LED 0.
            if (blue_fill > 0.0f && distance_from_center - 1.0f < blue_fill) {
                // Calculate fade intensity based on how much fill reaches this LED
                float intensity = blue_fill - (distance_from_center - 1.0f);
                if (intensity > 1.0f) intensity = 1.0f;  // Cap at full brightness

                // Active blue cap uses the moving pattern to make the cap feel alive.
                if (blue_capping) {
                    // Move the bright band outward from the center by subtracting the phase from
                    // the distance. As the phase increases, the band advances toward LED 0.
                    const int pattern_position = ((int)distance_from_center - phase_index + PATTERN_PERIOD) % PATTERN_PERIOD;

                    if (pattern_position < PATTERN_BRIGHT_LEDS) {
                        pixel_color = hsv_to_grb_scaled(BLUE_TEAM_HUE_CONVERTED, intensity);
                    } else if (pattern_position < PATTERN_BRIGHT_LEDS + PATTERN_DIM_LEDS) {
                        pixel_color = hsv_to_grb_scaled(BLUE_TEAM_HUE_CONVERTED, 0.2f * intensity);
                    } else {
                        pixel_color = hsv_to_grb_scaled(BLUE_TEAM_HUE_CONVERTED, 0.05f * intensity);
                    }  
                } else if ((round_active || overtime_active) && blue_time_ms > red_time_ms) {
                    // Show slower winning pattern when blue is ahead but not actively capping
                    const int pattern_position = ((int)distance_from_center - winning_phase_index + PATTERN_PERIOD) % PATTERN_PERIOD;

                    if (pattern_position < PATTERN_BRIGHT_LEDS) {
                        pixel_color = hsv_to_grb_scaled(BLUE_TEAM_HUE_CONVERTED, intensity);
                    } else if (pattern_position < PATTERN_BRIGHT_LEDS + PATTERN_DIM_LEDS) {
                        pixel_color = hsv_to_grb_scaled(BLUE_TEAM_HUE_CONVERTED, 0.2f * intensity);
                    } else {
                        pixel_color = hsv_to_grb_scaled(BLUE_TEAM_HUE_CONVERTED, 0.05f * intensity);
                    }
                } else {
                    // No capping and not ahead: show base color with fade
                    pixel_color = hsv_to_grb_scaled(BLUE_TEAM_HUE_CONVERTED, intensity);
                }
            }
        } else if (!round_start_active && pixel_index >= center) {
            const float distance_from_center = pixel_index - center + 1; // Need to offset by 1 for red side since center is really 35

            // Red side fills from the middle toward the far end of the strip.
            if (red_fill > 0.0f && distance_from_center - 1.0f < red_fill) {
                // Calculate fade intensity based on how much fill reaches this LED
                float intensity = red_fill - (distance_from_center - 1.0f);
                if (intensity > 1.0f) intensity = 1.0f;  // Cap at full brightness

                // Active red cap uses the moving pattern to make the cap feel alive.
                if (red_capping) {
                    // Move the bright band outward from the center by subtracting the phase from
                    // the distance. As the phase increases, the band advances toward the far end.
                    const int pattern_position = ((int)distance_from_center - phase_index + PATTERN_PERIOD) % PATTERN_PERIOD;

                    if (pattern_position < PATTERN_BRIGHT_LEDS) {
                        pixel_color = hsv_to_grb_scaled(RED_TEAM_HUE_CONVERTED, intensity);
                    } else if (pattern_position < PATTERN_BRIGHT_LEDS + PATTERN_DIM_LEDS) {
                        pixel_color = hsv_to_grb_scaled(RED_TEAM_HUE_CONVERTED, 0.2f * intensity);
                    } else {
                        pixel_color = hsv_to_grb_scaled(RED_TEAM_HUE_CONVERTED, 0.05f * intensity);
                    }  
                } else if ((round_active || overtime_active) && red_time_ms > blue_time_ms) {
                    // Show slower winning pattern when red is ahead but not actively capping
                    const int pattern_position = ((int)distance_from_center - winning_phase_index + PATTERN_PERIOD) % PATTERN_PERIOD;

                    if (pattern_position < PATTERN_BRIGHT_LEDS) {
                        pixel_color = hsv_to_grb_scaled(RED_TEAM_HUE_CONVERTED, intensity);
                    } else if (pattern_position < PATTERN_BRIGHT_LEDS + PATTERN_DIM_LEDS) {
                        pixel_color = hsv_to_grb_scaled(RED_TEAM_HUE_CONVERTED, 0.2f * intensity);
                    } else {
                        pixel_color = hsv_to_grb_scaled(RED_TEAM_HUE_CONVERTED, 0.05f * intensity);
                    }
                } else {
                    // No capping and not ahead: show base color with fade
                    pixel_color = hsv_to_grb_scaled(RED_TEAM_HUE_CONVERTED, intensity);
                }
            }
        }

        // A moving flashing LED marks the remaining round time by sweeping out from the center.
        // One marker moves toward each team's end so the timer is visible on both sides.
        if (round_active) {
            const int blue_timer_led = center - timer_distance;
            const int red_timer_led = center + timer_distance;
            
            //          [35] [36]
            //         t  b | r  t 
            if ((pixel_index >= blue_timer_led - ROUND_TIME_LED_EXTRA_LENGTH &&
                pixel_index <= blue_timer_led)||(
                pixel_index >= red_timer_led - ROUND_TIME_LED_EXTRA_LENGTH &&
                pixel_index <= red_timer_led)) {
                // Flash the timer LED to make it stand out
                if (flash_on) {
                    pixel_color = round_timer_color;
                } else {
                    //pixel_color = 0u; // Turn off led completely for better visibility
                }
            }
        }
        
        // A separate overtime indicator: purple flashing LEDs during overtime
        if (overtime_active) {
            bool overtime_flash_on = false;
            if ((now_ms / OVERTIME_FLASH_TIME_MS) % 2u == 0u) {
                overtime_flash_on = true;
            }

            // Calculate progress through overtime (similar to round timer)
            uint32_t overtime_elapsed_ms = 0u;
            if (now_ms < overtime_end_time_ms) {
                overtime_elapsed_ms = overtime_end_time_ms - now_ms;
            }
            uint32_t overtime_duration_ms = OVERTIME_MS;
            if (overtime_current_max_time_ms > 0u) {
                overtime_duration_ms = overtime_current_max_time_ms;
            }
            float overtime_progress = 1.0f -
                ((float)overtime_elapsed_ms / (float)overtime_duration_ms);
            if (overtime_progress < 0.0f) overtime_progress = 0.0f;
            if (overtime_progress > 1.0f) overtime_progress = 1.0f;
            
            const int overtime_timer_distance = (int)(overtime_progress * center);
            const int blue_overtime_led = center - overtime_timer_distance;
            const int red_overtime_led = center + overtime_timer_distance;
            
            if ((pixel_index >= blue_overtime_led - ROUND_TIME_LED_EXTRA_LENGTH &&
                pixel_index <= blue_overtime_led) || 
                (pixel_index >= red_overtime_led - ROUND_TIME_LED_EXTRA_LENGTH &&
                pixel_index <= red_overtime_led)) {
                // Flash the overtime timer LED
                if (overtime_flash_on) {
                    pixel_color = overtime_timer_color;
                }
            }
        }

        // Flash the winning team color after the round ends.
        if (flash_winner && !flash_on) {
            // Probably will never happen that blue and red won at same time
            if (tie_game){ // flash both teams colors
                pixel_color = 0u;
            } else if (blue_won && pixel_index < center) { // when blue won and pixel is on blue side turn off
                pixel_color = 0u;
            } else if (red_won && pixel_index >= center) {
                pixel_color = 0u;
            }
        }

        // Countdown just finished: flash the whole bar green, overriding everything else
        if (round_go_flash) {
            pixel_color = ((now_ms / ROUND_START_GO_FLASH_MS) % 2u == 0u) ? round_timer_color : 0u;
        }

        put_pixel(pixel_color);
    }
}





// ---------------------------------------------------------------------------
// Classic KOTH game logic
//   2 teams, Red and Blue.
//   Each team accumulates time while their team's button is held (and the other isn't).
//   A team wins when their time reaches win time.
//   When round time runs out, overtime starts: the losing team has OVERTIME_MS to cap.
//   The overtime timer resets while they are capping. Each lead change halves the overtime window.
// ---------------------------------------------------------------------------

// Fresh game state for a new round, using the currently configured times.
static void start_new_koth_round(uint32_t now_ms)
{
    game = KothGame{};
    game.win_time_ms = configured_win_time_seconds * 1000u;
    game.round_time_ms = configured_round_time_seconds * 1000u;
    game.countdown_start_ms = now_ms;
    game.phase = GamePhase::COUNTDOWN;
    stop_buzzer();
}

static void update_leaders(KothGame& g)
{
    g.blue_leading = g.blue_time_ms > g.red_time_ms;
    g.red_leading = g.red_time_ms > g.blue_time_ms;
}

static void update_koth_game(uint32_t now_ms, uint32_t dt_ms, bool blue_held, bool red_held)
{
    // Only one team can cap at a time
    const bool blue_capping = blue_held && !red_held;
    const bool red_capping = red_held && !blue_held;

    switch (game.phase) {
        case GamePhase::IDLE:
        case GamePhase::GAME_OVER:
            break;

        case GamePhase::COUNTDOWN:
            if (now_ms - game.countdown_start_ms >= ROUND_START_TIME * 1000u) {
                game.phase = GamePhase::ROUND;
                game.round_start_ms = now_ms;
            }
            break;

        case GamePhase::ROUND:
        {
            if (blue_capping) {
                game.blue_time_ms += dt_ms;
            } else if (red_capping) {
                game.red_time_ms += dt_ms;
            }
            update_leaders(game);

            if (game.blue_time_ms >= game.win_time_ms || game.red_time_ms >= game.win_time_ms) {
                // A team reached win time
                game.phase = GamePhase::GAME_OVER;
                if (game.blue_time_ms > game.red_time_ms) {
                    game.winner = Winner::BLUE;
                } else if (game.red_time_ms > game.blue_time_ms) {
                    game.winner = Winner::RED;
                }
            } else if (now_ms - game.round_start_ms >= game.round_time_ms) {
                // Round time up, start overtime
                game.phase = GamePhase::OVERTIME;
                game.overtime_flips = 0;
                game.overtime_current_max_time_ms = OVERTIME_MS;
                game.overtime_end_time_ms = now_ms + OVERTIME_MS;
            }
            break;
        }

        case GamePhase::OVERTIME:
        {
            // Overtime pauses while the losing team is capping.
            // If they take the lead, the other team gets overtime at reduced duration.
            const bool old_blue_leading = game.blue_leading;
            const bool old_red_leading = game.red_leading;

            // Keep overtime alive while the current losing team is capping
            if ((!old_blue_leading && blue_capping) || (!old_red_leading && red_capping)) {
                game.overtime_end_time_ms = now_ms + game.overtime_current_max_time_ms;
            }

            if (red_capping) {
                game.red_time_ms += dt_ms;
            } else if (blue_capping) {
                game.blue_time_ms += dt_ms;
            }

            // Determine who is leading after adding the new time.
            // If equal, keep the previous leader so the leader doesn't disappear during a tie.
            bool new_blue_leading = old_blue_leading;
            bool new_red_leading = old_red_leading;
            if (game.blue_time_ms > game.red_time_ms) {
                new_blue_leading = true;
                new_red_leading = false;
            } else if (game.red_time_ms > game.blue_time_ms) {
                new_blue_leading = false;
                new_red_leading = true;
            }

            // Lead flipped: halve the overtime window for the new losing team
            const bool lead_flipped =
                (old_blue_leading && new_red_leading) ||
                (old_red_leading && new_blue_leading);
            if (lead_flipped) {
                game.overtime_flips++;
                game.overtime_current_max_time_ms =
                    (uint32_t)(OVERTIME_MS * powf(0.5f, (float)game.overtime_flips));
                game.overtime_end_time_ms = now_ms + game.overtime_current_max_time_ms;
            }

            game.blue_leading = new_blue_leading;
            game.red_leading = new_red_leading;

            // Overtime expired - game is over
            if (now_ms >= game.overtime_end_time_ms) {
                game.phase = GamePhase::GAME_OVER;
                if (game.blue_time_ms > game.red_time_ms) {
                    game.winner = Winner::BLUE;
                } else if (game.red_time_ms > game.blue_time_ms) {
                    game.winner = Winner::RED;
                } else {
                    game.winner = Winner::TIE; // This basically should never happen
                }
            }
            break;
        }
    }
}


// ---------------------------------------------------------------------------
// Bomb defuse game logic
//   START GAME shows an arm code of configured_bomb_arm_length digits. Typing it arms the bomb:
//   the timer starts and a defuse code of configured_bomb_code_length digits is shown.
//   Type the defuse code before the bomb timer runs out to defuse it.
//   * clears the typed input. A full wrong code shows "WRONG CODE" briefly, then clears.
//   TTT mode: while arming, the pot sets the bomb time (45-300 s). Once planted there is a
//   silent grace period, then the beeps speed up; longer times beep more quietly.
// ---------------------------------------------------------------------------

static void clear_bomb_input()
{
    bomb.input_length = 0;
    bomb.input[0] = '\0';
    bomb.wrong_code_until_ms = 0;
}

// Fills bomb.code with a new random code and clears the input
static void new_bomb_code(uint32_t length)
{
    bomb.code_length = (uint8_t) std::min<uint32_t>(length, BOMB_CODE_LENGTH_MAX);
    for (uint8_t i = 0; i < bomb.code_length; i++) {
        bomb.code[i] = (char) ('0' + rand() % 10);
    }
    bomb.code[bomb.code_length] = '\0';
    clear_bomb_input();
}

// Linear scale from at_min (45 s bomb time or less) to at_max (300 s bomb time)
static uint32_t ttt_time_scale(uint32_t at_min, uint32_t at_max)
{
    const int32_t seconds = (int32_t) std::clamp<uint32_t>(bomb.bomb_time_ms / 1000u, TTT_BOMB_TIME_MIN_SECONDS, TTT_BOMB_TIME_MAX_SECONDS);
    return (uint32_t) ((int32_t) at_min + (seconds - TTT_BOMB_TIME_MIN_SECONDS) * ((int32_t) at_max - (int32_t) at_min)
                                          / (TTT_BOMB_TIME_MAX_SECONDS - TTT_BOMB_TIME_MIN_SECONDS));
}

// TTT armed beep sound level: loudest at the shortest bomb time, quietest at the longest
static uint32_t ttt_sound_level()
{
    return ttt_time_scale(TTT_SOUND_LEVEL_MAX, TTT_SOUND_LEVEL_MIN);
}

// TTT silent time after planting: longer bomb time = longer grace period
static uint32_t ttt_grace_ms()
{
    return ttt_time_scale(0, TTT_GRACE_MAX_MS);
}

// TTT defuse code length: longer bomb time = longer code, up to TTT_DEFUSE_LENGTH_MAX
static uint32_t ttt_defuse_length()
{
    return ttt_time_scale(TTT_DEFUSE_LENGTH_MIN, TTT_DEFUSE_LENGTH_MAX);
}

static void start_bomb_game()
{
    bomb = BombGame{};
    bomb.bomb_time_ms = configured_bomb_time_seconds * 1000u;

    // Seeded from the microsecond timer when START GAME was pressed, so each code is different
    srand(time_us_32());
    bomb.ttt = configured_bomb_ttt_mode != 0;
    if (bomb.ttt) {
        new_bomb_code(std::min<uint32_t>(configured_bomb_arm_length, TTT_ARM_LENGTH_MAX));
        start_pot_edit(); // Seeds the pot filter
        bomb.bomb_time_ms = TTT_BOMB_TIME_MIN_SECONDS * 1000u;
    } else {
        new_bomb_code(configured_bomb_arm_length);
    }

    bomb.phase = BombPhase::ARMING;
    stop_buzzer();
    printf("Bomb arm code %s\n", bomb.code);
}

static void arm_bomb(uint32_t now_ms)
{
    bomb.armed_ms = now_ms;
    new_bomb_code(bomb.ttt ? ttt_defuse_length() : configured_bomb_code_length);
    bomb.phase = BombPhase::ARMED;
    printf("Bomb armed, defuse code %s\n", bomb.code);
}

static uint32_t bomb_remaining_ms(uint32_t now_ms)
{
    uint32_t elapsed_ms = now_ms - bomb.armed_ms;
    return elapsed_ms < bomb.bomb_time_ms ? bomb.bomb_time_ms - elapsed_ms : 0;
}

// key is the numpad key pressed this loop, or 0
static void update_bomb(uint32_t now_ms, char key)
{
    if (bomb.phase != BombPhase::ARMING && bomb.phase != BombPhase::ARMED) {
        return;
    }

    // TTT: the pot picks the bomb time until the arm code is entered
    if (bomb.phase == BombPhase::ARMING && bomb.ttt) {
        bomb.bomb_time_ms = 1000u * pot_to_value(read_pot_filtered(), bomb.bomb_time_ms / 1000u,
                                                 TTT_BOMB_TIME_MIN_SECONDS, TTT_BOMB_TIME_MAX_SECONDS,
                                                 TTT_BOMB_TIME_STEP_SECONDS);
    }

    if (bomb.phase == BombPhase::ARMED && bomb_remaining_ms(now_ms) == 0) {
        bomb.phase = BombPhase::EXPLODED;
        return;
    }

    // Wrong code showing: ignore keys until it clears
    if (bomb.wrong_code_until_ms != 0) {
        if (now_ms < bomb.wrong_code_until_ms) {
            return;
        }
        clear_bomb_input();
    }

    if (key == '*') {
        clear_bomb_input();
    } else if (key >= '0' && key <= '9' && bomb.input_length < bomb.code_length) {
        bomb.input[bomb.input_length++] = key;
        bomb.input[bomb.input_length] = '\0';

        if (bomb.input_length == bomb.code_length) {
            if (strcmp(bomb.input, bomb.code) != 0) {
                bomb.wrong_code_until_ms = now_ms + BOMB_WRONG_CODE_MS;
            } else if (bomb.phase == BombPhase::ARMING) {
                arm_bomb(now_ms);
            } else {
                bomb.phase = BombPhase::DEFUSED;
                bomb.defused_remaining_ms = bomb_remaining_ms(now_ms);
            }
        }
    }
}

// Prints text in 16 character lines (the display width)
static void print_wrapped(const char* text)
{
    char line[DISPLAY_CHARS_PER_LINE + 1];
    size_t length = strlen(text);
    for (size_t start = 0; start < length; start += DISPLAY_CHARS_PER_LINE) {
        size_t count = std::min((size_t) DISPLAY_CHARS_PER_LINE, length - start);
        memcpy(line, text + start, count);
        line[count] = '\0';
        display.print(line);
        display.print("\n\r");
    }
}

static void draw_bomb(uint32_t now_ms)
{
    switch (bomb.phase) {
        case BombPhase::IDLE:
            break;

        case BombPhase::ARMING:
        case BombPhase::ARMED:
        {
            const bool arming = bomb.phase == BombPhase::ARMING;
            uint32_t seconds_left = (bomb_remaining_ms(now_ms) + 999u) / 1000u;
            if (arming && bomb.ttt) {
                // Label and code share the top line to make room for the TTT setting lines
                display.print("ARM CODE:");
                display.print(bomb.code);
                display.print("\n\r");
            } else if (arming) {
                display.print("ARM CODE:\n\r");
            } else {
                if (configured_bomb_show_time) {
                    display.print_num("BOMB ARMED %ds\n\r", seconds_left);
                } else {
                    display.print("BOMB ARMED\n\r");
                }
                display.print("DEFUSE CODE:\n\r");
            }
            if (!(arming && bomb.ttt)) {
                print_wrapped(bomb.code);
            }
            if (bomb.wrong_code_until_ms != 0) {
                display.print("WRONG CODE!\n\r");
            } else {
                display.print("INPUT:\n\r");
            }
            print_wrapped(bomb.input);
            if (arming && bomb.ttt) {
                // Fixed line below the 1-line input, so it doesn't jump while the input is empty
                // The knob sets all three values: they and the hint blink together, like a menu value being edited
                const bool blink_on = (now_ms / MENU_VALUE_BLINK_MS) % 2u == 0u;
                display.set_cursor(0, 3 * display.get_font_height());
                display.print("BOMB TIME ");
                if (blink_on) display.print_num("%ds", bomb.bomb_time_ms / 1000u);
                display.print("\n\rDEFUSE LEN ");
                if (blink_on) display.print_num("%d", ttt_defuse_length());
                display.print("\n\rVOLUME "); // Sound level 1-100 of the armed beeps
                if (blink_on) display.print_num("%d", ttt_sound_level());
                display.print("\n\r");
                if (blink_on) display.print("KNOB SETS TIME");
                display.print("\n\r");
            }
            // Before arming, Enter can still back out to the menu
            draw_controls_text(arming ? "*:CLR ENT:CANCEL" : "*: CLEARS INPUT");
            break;
        }

        case BombPhase::DEFUSED:
        {
            const uint32_t taken_ms = bomb.bomb_time_ms - bomb.defused_remaining_ms;
            char line[DISPLAY_CHARS_PER_LINE + 1];
            display.print("BOMB DEFUSED!\n\r\n\r");
            snprintf(line, sizeof(line), "%lu.%03lus LEFT",
                     (unsigned long) (bomb.defused_remaining_ms / 1000u),
                     (unsigned long) (bomb.defused_remaining_ms % 1000u));
            display.print(line);
            display.print("\n\r\n\rTIME TAKEN:\n\r");
            snprintf(line, sizeof(line), "%lu.%03lus",
                     (unsigned long) (taken_ms / 1000u),
                     (unsigned long) (taken_ms % 1000u));
            display.print(line);
            draw_controls_text("ENTER: MENU");
            break;
        }

        case BombPhase::EXPLODED:
            display.print("BOOM!\n\r\n\r");
            display.print("BOMB EXPLODED");
            draw_controls_text("ENTER: MENU");
            break;
    }
}

static void update_bomb_sound(uint32_t now_ms)
{
    // TTT armed beeps use their own volume; plain BOMB beeps get quieter once the defuser is next to the box
    buzzer_level_override = 0;
    if (bomb.phase == BombPhase::ARMED) {
        if (bomb.ttt) {
            buzzer_level_override = ttt_sound_level();
        } else if (now_ms - bomb.armed_ms >= BOMB_QUIET_AFTER_MS &&
                   configured_beeper_volume_percent > BOMB_QUIET_SOUND_LEVEL) {
            buzzer_level_override = BOMB_QUIET_SOUND_LEVEL;
        }
    }

    switch (bomb.phase) {
        case BombPhase::IDLE:
        case BombPhase::ARMING:
            stop_buzzer();
            break;
        case BombPhase::ARMED:
            if (bomb.ttt && now_ms - bomb.armed_ms < ttt_grace_ms()) {
                stop_buzzer(); // Silent grace period after planting
            } else {
                start_beep_pattern(BeepPattern::TTT_BOMB, now_ms);
            }
            break;
        case BombPhase::DEFUSED:
            if (!bomb.end_sound_played) {
                play_beep_pattern_once(BeepPattern::DEFUSED, now_ms);
                bomb.end_sound_played = true;
            }
            break;
        case BombPhase::EXPLODED:
            if (!bomb.end_sound_played) {
                play_beep_pattern_once(BeepPattern::GAME_OVER, now_ms);
                bomb.end_sound_played = true;
            }
            break;
    }
}


// Prints one line built from a printf-style format (truncated to the display width)
static void print_line(const char* format, ...)
{
    char line[DISPLAY_CHARS_PER_LINE + 1];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    display.print(line);
    display.print("\n\r");
}

// Debug view of the KOTH game state, shown on the screen during gameplay
static void draw_koth_debug(uint32_t now_ms)
{
    static const char* const phase_names[] = {"IDLE", "COUNTDOWN", "ROUND", "OVERTIME", "GAME OVER"};
    static const char* const winner_names[] = {"-", "BLUE", "RED", "TIE"};

    // Time left in the current phase
    uint32_t left_ms = 0;
    switch (game.phase) {
        case GamePhase::COUNTDOWN:
        {
            uint32_t elapsed_ms = now_ms - game.countdown_start_ms;
            uint32_t total_ms = ROUND_START_TIME * 1000u;
            left_ms = elapsed_ms < total_ms ? total_ms - elapsed_ms : 0;
            break;
        }
        case GamePhase::ROUND:
        {
            uint32_t elapsed_ms = now_ms - game.round_start_ms;
            left_ms = elapsed_ms < game.round_time_ms ? game.round_time_ms - elapsed_ms : 0;
            break;
        }
        case GamePhase::OVERTIME:
            left_ms = now_ms < game.overtime_end_time_ms ? game.overtime_end_time_ms - now_ms : 0;
            break;
        default:
            break;
    }

    print_line("%s", phase_names[(int) game.phase]);
    print_line("BLUE: %lu.%lus", (unsigned long) (game.blue_time_ms / 1000u), (unsigned long) (game.blue_time_ms % 1000u / 100u));
    print_line("RED:  %lu.%lus", (unsigned long) (game.red_time_ms / 1000u), (unsigned long) (game.red_time_ms % 1000u / 100u));
    print_line("WIN AT: %lus", (unsigned long) (game.win_time_ms / 1000u));
    print_line("LEFT: %lu.%lus", (unsigned long) (left_ms / 1000u), (unsigned long) (left_ms % 1000u / 100u));
    print_line("OT FLIPS:%u BZ:%d", game.overtime_flips, buzzer.on ? 1 : 0);
    print_line("WINNER: %s", winner_names[(int) game.winner]);
    draw_controls_text("ENTER: MENU");
}

// LED test: the first led_test_count LEDs (from LED 0, the bottom) in the chosen colour and brightness
static void render_led_test()
{
    const uint32_t color = hsv_to_grb((uint16_t) (led_test_hue_deg * HUE_FACTOR), 255, (uint8_t) led_test_brightness);
    for (uint32_t pixel_index = 0; pixel_index < NUM_LEDS; pixel_index++) {
        put_pixel(pixel_index < led_test_count ? color : 0u);
    }
}

// ---------------------------------------------------------------------------
// Safe picking game logic
//   The pot turns a combination dial (0-199 over its 270 deg). Each round has a hidden target number.
//   The LED rope flashes and low beeps speed up the closer the dial is to it.
//   Numpad 0 tries the current number: right = next round, wrong = a low buzz and a 5 s penalty.
//   Crack every round to open the safe. Timed with a stopwatch.
// ---------------------------------------------------------------------------

#define SAFE_POT_REVERSED 0 // Set to 1 if the needle turns the opposite way to the knob

enum class SafePhase
{
    IDLE,
    PICKING,
    CRACKED
};

struct SafeGame
{
    SafePhase phase = SafePhase::IDLE;
    uint8_t round = 0;           // Rounds cracked so far
    uint8_t round_count = 0;
    uint32_t target = 0;
    uint32_t dial = 0;           // Number the needle points at
    uint32_t start_ms = 0;
    uint32_t end_ms = 0;
    const char* message = nullptr;   // "WRONG!" / "CLICK!"
    uint32_t message_until_ms = 0;
    uint32_t penalty_until_ms = 0;   // Non-zero while a wrong try is locking out the next one
    BeepPattern pending_sound = BeepPattern::NONE; // One-shot sound to play next loop
    bool end_sound_played = false;
};

SafeGame safe;
analog_gauge safe_dial(&display);

static uint16_t safe_pot_raw()
{
    uint16_t raw = read_pot_filtered();
    return SAFE_POT_REVERSED ? (uint16_t) (4095u - raw) : raw;
}

static uint32_t safe_distance()
{
    if (safe.phase != SafePhase::PICKING) {
        return SAFE_DETECT_RANGE;
    }
    return safe.dial > safe.target ? safe.dial - safe.target : safe.target - safe.dial;
}

// Distance used for feedback: 0 anywhere within the tolerance, so the fastest beeps and a full
// LED meter start as soon as a try would succeed
static uint32_t safe_feedback_distance()
{
    const uint32_t distance = safe_distance();
    return distance <= SAFE_TOLERANCE ? 0 : distance - SAFE_TOLERANCE;
}

// 0.0 outside the detect range, 1.0 within the tolerance
static float safe_closeness()
{
    float closeness = 1.0f - (float) safe_feedback_distance() / SAFE_DETECT_RANGE;
    return std::clamp(closeness, 0.0f, 1.0f);
}

// Picks a target at least SAFE_MIN_TARGET_GAP away from where the dial is now
static void new_safe_target()
{
    uint32_t target;
    do {
        target = (uint32_t) (rand() % (SAFE_DIAL_MAX + 1));
    } while ((target > safe.dial ? target - safe.dial : safe.dial - target) < SAFE_MIN_TARGET_GAP);
    safe.target = target;
    printf("Safe round %d target %lu\n", safe.round + 1, (unsigned long) target);
}

static void start_safe_game(uint32_t now_ms)
{
    safe = SafeGame{};
    srand(time_us_32());
    safe.round_count = (uint8_t) configured_safe_rounds;
    start_pot_edit(); // Seeds the pot filter
    safe.dial = pot_band(safe_pot_raw(), SAFE_DIAL_MAX + 1);
    new_safe_target();
    safe.start_ms = now_ms;
    safe.phase = SafePhase::PICKING;
    stop_buzzer();
}

static void show_safe_message(const char* message, uint32_t now_ms)
{
    safe.message = message;
    safe.message_until_ms = now_ms + SAFE_MESSAGE_MS;
}

// key is the numpad key pressed this loop, or 0
static void update_safe(uint32_t now_ms, char key)
{
    if (safe.phase != SafePhase::PICKING) {
        return;
    }

    safe.dial = pot_to_value(safe_pot_raw(), safe.dial, 0, SAFE_DIAL_MAX, 1);

    if (safe.penalty_until_ms != 0 && now_ms >= safe.penalty_until_ms) {
        safe.penalty_until_ms = 0;
    }
    if (key != '0' || safe.penalty_until_ms != 0) {
        return;
    }

    if (safe_distance() <= SAFE_TOLERANCE) {
        safe.round++;
        if (safe.round >= safe.round_count) {
            safe.phase = SafePhase::CRACKED;
            safe.end_ms = now_ms;
        } else {
            new_safe_target();
            show_safe_message("CLICK!", now_ms);
            safe.pending_sound = BeepPattern::DEFUSED;
        }
    } else {
        safe.penalty_until_ms = now_ms + SAFE_WRONG_PENALTY_MS;
        safe.pending_sound = BeepPattern::SAFE_WRONG;
    }
}

// Visual proximity flash (LED rope): exactly what the green indicator LED shows, so it flashes with the
// safe beeps (fastest on the target) and never goes solid to give the number away while sweeping
static bool safe_light_on()
{
    return indicator_lamp_on;
}

// "M:SS"
static void format_minutes_seconds(char* buffer, size_t size, uint32_t ms)
{
    const uint32_t seconds = ms / 1000u;
    snprintf(buffer, size, "%lu:%02lu", (unsigned long) (seconds / 60u), (unsigned long) (seconds % 60u));
}

static void draw_safe(uint32_t now_ms)
{
    char line[DISPLAY_CHARS_PER_LINE + 1];

    switch (safe.phase) {
        case SafePhase::IDLE:
            break;

        case SafePhase::PICKING:
        {
            // Dial: circle with ticks every 60 numbers; the 270 deg sweep matches the knob, gap at the bottom
            const int16_t center_x = 30;
            const int16_t center_y = 31;
            display.draw_circle(center_x, center_y, 30);
            display.draw_circle(center_x, center_y, 2);
            safe_dial.set_position(center_x, center_y);
            safe_dial.set_scale(0, SAFE_DIAL_MAX, 135, 405);
            safe_dial.set_markers(9, 27, 4, 0);
            safe_dial.set_value((float) safe.dial);
            safe_dial.draw();

            // Penalty bar between the dial (x 0-60) and the text (x 72+)
            const bool penalty = safe.penalty_until_ms != 0 && now_ms < safe.penalty_until_ms;
            if (penalty) {
                // Penalty countdown: shrinks from full height to nothing
                const uint32_t left_ms = safe.penalty_until_ms - now_ms;
                const uint8_t height = (uint8_t) (left_ms * DISPLAY_HEIGHT / SAFE_WRONG_PENALTY_MS);
                if (height > 0) {
                    for (uint8_t x = 63; x <= 68; x++) {
                        display.draw_fast_vline(DISPLAY_HEIGHT - height, DISPLAY_HEIGHT - 1, x);
                    }
                }
            }

            // Right column (x 72+) in the small font: status, how to play, controls
            const uint8_t text_x = 72;
            const bool combo = active_mode == GameMode::COMBO;
            display.set_font(too_simple);
            const uint8_t small_line = display.get_font_height();

            // Status: round, clock, and a message line (WAIT countdown or CLICK!)
            snprintf(line, sizeof(line), "ROUND %d/%d", safe.round + 1, safe.round_count);
            display.set_cursor(text_x, 0);
            display.print(line);

            // SAFE+BOMB shows the bomb (time left if SHOW TIME is on) instead of the stopwatch
            if (combo) {
                if (configured_bomb_show_time) {
                    format_minutes_seconds(line + 5, sizeof(line) - 5, bomb_remaining_ms(now_ms) + 999u);
                    memcpy(line, "BOMB ", 5);
                } else {
                    snprintf(line, sizeof(line), "BOMB ARMED");
                }
            } else {
                format_minutes_seconds(line + 5, sizeof(line) - 5, now_ms - safe.start_ms);
                memcpy(line, "TIME ", 5);
            }
            display.set_cursor(text_x, small_line);
            display.print(line);

            const bool flash_on = (now_ms / SAFE_WAIT_FLASH_MS) % 2u == 0u;
            if (penalty && flash_on) {
                // Penalty seconds left, in tenths
                const uint32_t tenths_left = (safe.penalty_until_ms - now_ms + 99u) / 100u;
                snprintf(line, sizeof(line), "WAIT %lu.%lus",
                         (unsigned long) (tenths_left / 10u), (unsigned long) (tenths_left % 10u));
                display.set_cursor(text_x, 2 * small_line);
                display.print(line);
            } else if (!penalty && safe.message && now_ms < safe.message_until_ms && flash_on) {
                display.set_cursor(text_x, 2 * small_line);
                display.print(safe.message);
            }

            // How to play
            display.set_cursor(text_x, 4 * small_line);
            display.print("FIND NUMBER");
            display.set_cursor(text_x, 5 * small_line);
            display.print("FAST BEEPS");
            display.set_cursor(text_x, 6 * small_line);
            display.print("= CLOSER");

            // Controls (Enter is locked while the SAFE+BOMB bomb is armed; the code comes next)
            display.set_cursor(text_x, 7 * small_line);
            display.print("KNOB: TURN");
            display.set_cursor(text_x, 8 * small_line);
            display.print("0: TRY");
            display.set_cursor(text_x, 9 * small_line);
            display.print(combo ? "NEXT: CODE" : "E: QUIT");
            display.set_font(press_start_2p);
            break;
        }

        case SafePhase::CRACKED:
        {
            const uint32_t taken_ms = safe.end_ms - safe.start_ms;
            display.print("SAFE CRACKED!\n\r\n\r");
            display.print_num("ROUNDS: %d\n\r\n\r", (int32_t) safe.round_count);
            display.print("TIME TAKEN:\n\r");
            snprintf(line, sizeof(line), "%lu.%03lus",
                     (unsigned long) (taken_ms / 1000u),
                     (unsigned long) (taken_ms % 1000u));
            display.print(line);
            draw_controls_text("ENTER: MENU");
            break;
        }
    }
}

// LED rope as a second proximity meter: flashes blue with the indicator LED (the safe beeps).
// Flashes green when cracked.
static void render_safe_leds(uint32_t now_ms)
{
    uint32_t color = 0;
    uint32_t lit_count = 0;

    switch (safe.phase) {
        case SafePhase::PICKING:
            // Whole rope flashes blue with the indicator LED
            if (safe_light_on()) {
                color = hsv_to_grb((uint16_t) (SAFE_HUE_DEG * HUE_FACTOR), 255, SAFE_LED_BRIGHTNESS);
                lit_count = NUM_LEDS;
            }
            break;
        case SafePhase::CRACKED:
            if ((now_ms / ROUND_START_GO_FLASH_MS) % 2u == 0u) {
                color = hsv_to_grb((uint16_t) (120.0f * HUE_FACTOR), 255, SAFE_LED_BRIGHTNESS);
                lit_count = NUM_LEDS;
            }
            break;
        case SafePhase::IDLE:
            break;
    }

    for (uint32_t pixel_index = 0; pixel_index < NUM_LEDS; pixel_index++) {
        put_pixel(pixel_index < lit_count ? color : 0u);
    }
}

static void update_safe_sound(uint32_t now_ms, bool in_menu)
{
    safe_sound_style = !in_menu;

    if (in_menu) {
        safe.pending_sound = BeepPattern::NONE;
        stop_buzzer();
        return;
    }

    if (safe.pending_sound != BeepPattern::NONE) {
        play_beep_pattern_once(safe.pending_sound, now_ms);
        safe.pending_sound = BeepPattern::NONE;
        return;
    }

    // Let one-shot sounds finish
    if (buzzer.pattern == BeepPattern::DEFUSED || buzzer.pattern == BeepPattern::SAFE_WRONG ||
        buzzer.pattern == BeepPattern::GAME_OVER) {
        return;
    }

    switch (safe.phase) {
        case SafePhase::PICKING:
            if (safe_distance() <= SAFE_DETECT_RANGE) {
                start_beep_pattern(BeepPattern::SAFE_PROXIMITY, now_ms);
            } else {
                stop_buzzer();
            }
            break;
        case SafePhase::CRACKED:
            if (!safe.end_sound_played) {
                play_beep_pattern_once(BeepPattern::DEFUSED, now_ms);
                safe.end_sound_played = true;
            } else {
                stop_buzzer();
            }
            break;
        case SafePhase::IDLE:
            stop_buzzer();
            break;
    }
}


// ---------------------------------------------------------------------------
// SAFE+BOMB game logic
//   START GAME arms the bomb straight away (no arm code): its timer and beeps start.
//   SAFE stage: the Safe Pick game, with the bomb's time left on screen.
//   CODE stage: once every round is cracked, the bomb defuse screen with a CODE LEN code.
//   The bomb explodes if its timer runs out in either stage.
// ---------------------------------------------------------------------------

enum class ComboStage
{
    SAFE,
    CODE // Also used for the bomb's end screens
};

ComboStage combo_stage = ComboStage::SAFE;
bool combo_click_pending = false; // Play the safe's "cracked" click as the CODE stage starts

static void start_combo_game(uint32_t now_ms)
{
    start_safe_game(now_ms); // Also seeds rand()

    bomb = BombGame{};
    bomb.bomb_time_ms = configured_bomb_time_seconds * 1000u;
    new_bomb_code(configured_bomb_code_length);
    bomb.armed_ms = now_ms;
    bomb.phase = BombPhase::ARMED;
    printf("Safe+bomb defuse code %s\n", bomb.code);

    combo_stage = ComboStage::SAFE;
    combo_click_pending = false;
    combo_beeper = ComboBeeper{};
    combo_beeper.bomb_next_ms = now_ms;
    combo_beeper.safe_next_ms = now_ms;
}

// key is the numpad key pressed this loop, or 0
static void update_combo(uint32_t now_ms, char key)
{
    if (combo_stage == ComboStage::SAFE) {
        update_safe(now_ms, key);
        update_bomb(now_ms, 0); // Only checks for the timer running out
        if (bomb.phase == BombPhase::EXPLODED) {
            safe.phase = SafePhase::IDLE;
            combo_stage = ComboStage::CODE;
        } else if (safe.phase == SafePhase::CRACKED) {
            combo_stage = ComboStage::CODE;
            combo_click_pending = true;
        }
    } else {
        update_bomb(now_ms, key);
    }
}

static void update_combo_sound(uint32_t now_ms, bool in_menu)
{
    // Armed bomb beeps (both stages): VOLUME as an AUTO sound level, capped so they don't blast your ears
    const uint32_t bomb_level = bomb.phase == BombPhase::ARMED && !in_menu
        ? ear_safe_level() : 0;
    buzzer_level_override = bomb_level;

    if (in_menu) {
        safe_sound_style = false;
        safe.pending_sound = BeepPattern::NONE;
        combo_click_pending = false;
        stop_buzzer();
        return;
    }

    // Safe one-shots (CLICK, WRONG, cracked) play quietly, as in Safe Pick
    BeepPattern pending = safe.pending_sound;
    safe.pending_sound = BeepPattern::NONE;
    if (combo_click_pending) {
        pending = BeepPattern::DEFUSED;
        combo_click_pending = false;
    }
    if (bomb.phase == BombPhase::ARMED) {
        if (pending != BeepPattern::NONE) {
            safe_sound_style = true;
            play_beep_pattern_once(pending, now_ms);
            return;
        }
        if (buzzer.pattern == BeepPattern::DEFUSED || buzzer.pattern == BeepPattern::SAFE_WRONG) {
            return; // Let it finish
        }
    }

    safe_sound_style = false;
    if (combo_stage == ComboStage::SAFE && bomb.phase == BombPhase::ARMED) {
        start_beep_pattern(BeepPattern::COMBO, now_ms);
    } else {
        update_bomb_sound(now_ms); // CODE stage beeps and the end sounds, same as the bomb game
        buzzer_level_override = bomb_level; // update_bomb_sound clears it (not a TTT bomb)
    }
}


// ---------------------------------------------------------------------------
// TALK & DEFUSE game logic
//   One player (the defuser) sees the bomb; the experts have the manual (MANUAL.md). They talk the
//   defuser through the modules, solved one at a time.
//   Bomb indicators, random for each game and fixed for the whole game:
//     - the green indicator LED is lit or unlit (it shows nothing else in this mode)
//     - the LED bar (fitted in place of the rope) lights 1-16 LEDs in blue
//   TIME TRIAL: stopwatch, each mistake adds TALK_PENALTY_MS. Both modes beep once every TALK_BEEP_PERIOD_MS.
//   3 STRIKES: bomb timer from TIME, TALK_STRIKES mistakes or the timer running out explodes it.
//   Enter is locked while the bomb is live; modules get it as key 'E' (for future modules).
//
//   To add a module type: add it to TalkModuleType, give TalkModule its state, then add a case to
//   talk_generate_module, talk_module_key (key presses) or talk_module_update (held Enter),
//   talk_draw_module, talk_module_action, talk_log_module and talk_log_key.
// ---------------------------------------------------------------------------

enum class TalkPhase
{
    IDLE,
    PLAYING,
    DEFUSED,
    EXPLODED
};

enum class TalkModuleType
{
    WIRES,
    BUTTON,
    CODE,
    DIAL,
    RADIO,
    COUNT
};

enum class TalkKeyResult
{
    NONE,
    SOLVED,
    MISTAKE
};

// Wires module: 3-6 horizontal wires, cut the one the manual's rules point to
#define WIRES_MIN 3
#define WIRES_MAX 6
enum WireType
{
    WIRE_SOLID,
    WIRE_DASHED,
    WIRE_DOTTED,
    WIRE_WAVY,     // Sine wave
    WIRE_TRIANGLE,
    WIRE_TYPE_COUNT
};

struct WiresModule
{
    uint8_t count = 0;
    uint8_t types[WIRES_MAX] = {};
    uint8_t selected = 0;
    uint8_t cut_mask = 0;   // Bit n set = wire n is cut
    uint8_t solution = 0;   // Index of the wire to cut
    uint8_t rule = 0;       // Which rule picked it (1-based, for the serial log)
    bool bar_checked = false; // The LED bar had to be read to find the answer
};

// Button module: one big button with a word on it. Tap it, or hold it and release on the right digit.
#define BUTTON_CIRCLES 4
enum ButtonText
{
    BUTTON_HOLD,
    BUTTON_ABORT,
    BUTTON_EXPLODE,
    BUTTON_DETONATE,
    BUTTON_TAP,
    BUTTON_TEXT_COUNT
};
static const char* const button_texts[BUTTON_TEXT_COUNT] = {"HOLD", "ABORT", "EXPLODE", "DETONATE", "TAP"};
// Digit the timer must show on release, by lit circle count (1-4). Keep in step with MANUAL.md.
static const char button_release_digits[BUTTON_CIRCLES + 1] = {0, '4', '1', '5', '2'};

struct ButtonModule
{
    uint8_t text = BUTTON_HOLD;
    bool hold_needed = false;  // false = press and immediately release
    uint8_t rule = 0;          // Which rule applied (1-based, for the serial log)
    bool wait_for_up = true;   // Ignore a press that was already down when the module appeared
    bool raw_down = false;     // Last raw reading
    bool stable_down = false;  // Debounced button state: down at the first down reading, up once it has read up for TALK_BUTTON_DEBOUNCE_MS
    bool up_pending = false;   // Read up while stable_down: release not confirmed yet
    uint32_t up_ms = 0;        // First up reading (the release time)
    char up_timer[16] = {};    // Timer the defuser saw at up_ms
    bool down = false;
    uint32_t down_ms = 0;
    uint8_t lit = 0;           // Circles lit during a hold (0 until it becomes a hold)
};

// Code module: a code is shown; the code to type is it changed by every rule that applies, in order
#define CODE_RULES 5
struct CodeModule
{
    char shown[TALK_CODE_LENGTH + 1] = {};
    char answer[TALK_CODE_LENGTH + 1] = {};
    char input[TALK_CODE_LENGTH + 1] = {};
    uint8_t input_length = 0;
    bool wrong = false;             // A wrong code is showing; keys are ignored until it clears
    uint32_t wrong_until_ms = 0;    // Set by code_update when a wrong code is first seen
};

// Dial module: a pattern of 8 dots (2 rows of 4) gives a dial position 1-8 from one of two tables
// (picked by the LED bar), then +1 if the LAMP is lit. The defuser turns the knob to it and submits
// with Enter.
#define DIAL_POSITIONS 8
// Dot patterns, in the manual's table order. High nibble = top row, low nibble = bottom row,
// leftmost dot = highest bit. Every top row and every bottom row is used by two patterns, so both
// rows are needed to tell them apart. Keep in step with MANUAL.md.
static const uint8_t dial_patterns[DIAL_POSITIONS] = {
    0xA5, // top 1010, bottom 0101
    0xC3, // top 1100, bottom 0011
    0x6A, // top 0110, bottom 1010
    0x9C, // top 1001, bottom 1100
    0xA3, // top 1010, bottom 0011
    0xCA, // top 1100, bottom 1010
    0x6C, // top 0110, bottom 1100
    0x95, // top 1001, bottom 0101
};
// Position for each pattern: 8 or fewer LEDs lit / more than 8. Each column uses every position once,
// and the two columns differ on every row. Keep in step with MANUAL.md.
static const uint8_t dial_position_low[DIAL_POSITIONS]  = {3, 5, 8, 1, 7, 4, 6, 2};
static const uint8_t dial_position_high[DIAL_POSITIONS] = {2, 7, 4, 6, 3, 8, 1, 5};

struct DialModule
{
    uint8_t pattern = 0;        // Index into dial_patterns (its base position is pattern + 1)
    uint8_t answer = 1;         // Position to submit, 1-8
    uint8_t position = 0;       // Knob position 1-8 (0 until first read)
};

// Radio module: the defuser tunes the knob until they hear the station (Morse, louder when closer)
// and the LAMP blinks fastest, reads the frequency to the experts, then locks in the frequency the
// manual gives for that station (+0.05 MHz if the LED bar count is even).
// Frequencies are knob steps: 0 = RADIO_FREQ_MIN, each step RADIO_FREQ_STEP.
#define RADIO_STATIONS 8
struct RadioStation
{
    uint16_t station;   // 0.01 MHz
    uint16_t lock;      // 0.01 MHz, before the LED bar rule
};
// The manual's station table. Keep in step with MANUAL.md. Every lock-in is at least 0.50 MHz from
// its station, below the top of the band, and neither it nor it + 0.05 is any station.
static const RadioStation radio_stations[RADIO_STATIONS] = {
    {13875, 14070},
    {13910, 14100},
    {13945, 13885},
    {13985, 14115},
    {14020, 13925},
    {14055, 13970},
    {14090, 13895},
    {14125, 14035},
};

struct RadioModule
{
    uint8_t station = 0;            // Index into radio_stations
    uint8_t answer = 0;             // Step to lock in
    uint8_t step = 0;               // Knob step (frequency tuned)
    uint32_t blink_next_ms = 0;     // LAMP blink timer
    uint32_t blink_on_until_ms = 0;
};

struct TalkModule
{
    TalkModuleType type = TalkModuleType::WIRES;
    WiresModule wires;
    ButtonModule button;
    CodeModule code;
    DialModule dial;
    RadioModule radio;
};

struct TalkGame
{
    TalkPhase phase = TalkPhase::IDLE;
    uint8_t mode = TALK_MODE_TRIAL;
    TalkModule modules[TALK_MODULES_MAX];
    uint8_t module_count = 0;
    uint8_t current = 0;            // Module being solved
    uint8_t mistakes = 0;
    bool indicator_lit = false;     // Green LED indicator
    uint8_t bar_count = 1;          // LED bar indicator: LEDs lit
    uint32_t start_ms = 0;
    uint32_t end_ms = 0;
    uint32_t bomb_time_ms = 0;      // 3 STRIKES
    uint32_t next_module_ms = 0;    // Non-zero: module solved ("DISARMED!" showing), next one appears at this time
    uint32_t mistake_until_ms = 0;  // Non-zero: "WRONG!" showing until this time
    BeepPattern pending_sound = BeepPattern::NONE;
    bool end_sound_played = false;
    char shown_timer[16] = {};      // Timer text on the last drawn frame (what the defuser saw)
};

TalkGame talk;

// Counts wires of one type
static uint8_t wires_count_type(const WiresModule& m, uint8_t type)
{
    uint8_t n = 0;
    for (uint8_t i = 0; i < m.count; i++) {
        n += m.types[i] == type;
    }
    return n;
}

// Index of the last wire of a type (only called when there is one)
static uint8_t wires_last_of_type(const WiresModule& m, uint8_t type)
{
    for (int8_t i = (int8_t) m.count - 1; i >= 0; i--) {
        if (m.types[i] == type) {
            return (uint8_t) i;
        }
    }
    return m.count - 1;
}

// The manual's wire rules. Returns the wire to cut; *rule gets the rule number (1-based) that applied
// and *bar_checked whether a rule needed the LED bar (its other condition was true).
// Keep in step with wire_rule_text and MANUAL.md.
static uint8_t wires_solve(const WiresModule& m, uint8_t bar_count, uint8_t* rule, bool* bar_checked)
{
    const bool bar_odd = bar_count % 2u == 1u;
    const bool bar_high = bar_count > TALK_BAR_HIGH;
    const uint8_t last = m.count - 1;
    const uint8_t last_type = m.types[last];
    const uint8_t solid = wires_count_type(m, WIRE_SOLID);
    const uint8_t dashed = wires_count_type(m, WIRE_DASHED);
    const uint8_t dotted = wires_count_type(m, WIRE_DOTTED);
    const uint8_t wavy = wires_count_type(m, WIRE_WAVY);
    const uint8_t triangle = wires_count_type(m, WIRE_TRIANGLE);
    *bar_checked = false;

    switch (m.count) {
        case 3:
            if (dashed == 0) {
                *bar_checked = true;
                if (!bar_odd)            { *rule = 1; return 1; }
            }
            if (last_type == WIRE_WAVY)  { *rule = 2; return last; }
            if (dotted > 1) {
                *bar_checked = true;
                if (bar_high)            { *rule = 3; return wires_last_of_type(m, WIRE_DOTTED); }
            }
            *rule = 4; return last;
        case 4:
            if (dashed > 1) {
                *bar_checked = true;
                if (bar_odd)             { *rule = 1; return wires_last_of_type(m, WIRE_DASHED); }
            }
            if (last_type == WIRE_SOLID && dashed == 0) { *rule = 2; return 0; }
            if (triangle == 1)           { *rule = 3; return 0; }
            if (solid > 1) {
                *bar_checked = true;
                if (bar_high)            { *rule = 4; return last; }
            }
            *rule = 5; return 1;
        case 5:
            if (last_type == WIRE_TRIANGLE) {
                *bar_checked = true;
                if (bar_odd)             { *rule = 1; return 3; }
            }
            if (dashed == 1 && solid > 1) { *rule = 2; return 0; }
            if (wavy == 0) {
                *bar_checked = true;
                if (bar_high)            { *rule = 3; return 1; }
            }
            *rule = 4; return 0;
        default: // 6
            if (solid == 0) {
                *bar_checked = true;
                if (bar_odd)             { *rule = 1; return 2; }
            }
            if (solid == 1 && dotted > 1) { *rule = 2; return 3; }
            if (dashed == 0) {
                *bar_checked = true;
                if (!bar_odd)            { *rule = 3; return last; }
            }
            *rule = 4; return 3;
    }
}

// Rule wording for the serial log: [wire count - 3][rule - 1]. Keep in step with wires_solve and MANUAL.md.
static const char* const wire_rule_text[4][5] = {
    { // 3 wires
        "no dashed wires and LED bar even -> cut the second wire",
        "last wire is wavy -> cut the last wire",
        "more than one dotted wire and more than 8 LEDs lit -> cut the last dotted wire",
        "otherwise -> cut the last wire",
        nullptr },
    { // 4 wires
        "more than one dashed wire and LED bar odd -> cut the last dashed wire",
        "last wire is solid and no dashed wires -> cut the first wire",
        "exactly one triangle wire -> cut the first wire",
        "more than one solid wire and more than 8 LEDs lit -> cut the last wire",
        "otherwise -> cut the second wire" },
    { // 5 wires
        "last wire is triangle and LED bar odd -> cut the fourth wire",
        "exactly one dashed wire and more than one solid wire -> cut the first wire",
        "no wavy wires and more than 8 LEDs lit -> cut the second wire",
        "otherwise -> cut the first wire",
        nullptr },
    { // 6 wires
        "no solid wires and LED bar odd -> cut the third wire",
        "exactly one solid wire and more than one dotted wire -> cut the fourth wire",
        "no dashed wires and LED bar even -> cut the last wire",
        "otherwise -> cut the fourth wire",
        nullptr },
};

static uint8_t wires_rule_count(uint8_t wire_count)
{
    return wire_count == 4 ? 5 : 4;
}

// Random wires, weighted for better games:
//   - half the modules need the LED bar read to find the answer, half don't
//   - within that, a random target rule, so every rule comes up regularly
// Wires are rebuilt until both match. If the target rule can't happen that way, the first try that
// matched the LED bar half is used.
static void generate_wires(WiresModule& m, uint8_t bar_count)
{
    m = WiresModule{};
    m.count = (uint8_t) (WIRES_MIN + rand() % (WIRES_MAX - WIRES_MIN + 1));
    const bool want_bar = (rand() % 2) != 0;
    const uint8_t target_rule = (uint8_t) (1 + rand() % wires_rule_count(m.count));
    WiresModule fallback;
    bool have_fallback = false;
    for (uint16_t attempt = 0; attempt < TALK_GENERATE_ATTEMPTS; attempt++) {
        for (uint8_t i = 0; i < m.count; i++) {
            m.types[i] = (uint8_t) (rand() % WIRE_TYPE_COUNT);
        }
        m.solution = wires_solve(m, bar_count, &m.rule, &m.bar_checked);
        if (m.bar_checked != want_bar) {
            continue;
        }
        if (m.rule == target_rule) {
            return;
        }
        if (!have_fallback) {
            fallback = m;
            have_fallback = true;
        }
    }
    if (have_fallback) {
        m = fallback;
    }
}

// The manual's button rules: returns true if the button must be held; *rule gets the rule number.
// Keep in step with button_rule_text and MANUAL.md.
static bool button_solve(uint8_t text, bool green_lit, uint8_t bar_count, uint8_t* rule)
{
    const bool bar_odd = bar_count % 2u == 1u;
    if (text == BUTTON_HOLD)                          { *rule = 1; return false; }
    if (text == BUTTON_ABORT && !bar_odd)             { *rule = 2; return false; }
    if (text == BUTTON_ABORT)                         { *rule = 3; return true; }
    if (text == BUTTON_EXPLODE && green_lit)          { *rule = 4; return false; }
    if (text == BUTTON_TAP && green_lit)              { *rule = 5; return false; }
    if (!green_lit && bar_count > TALK_BAR_HIGH)      { *rule = 6; return false; }
    if (text == BUTTON_DETONATE && bar_odd)           { *rule = 7; return false; }
    *rule = 8; return true;
}

static const char* const button_rule_text[8] = {
    "says HOLD -> press and immediately release",
    "says ABORT and LED bar even -> press and immediately release",
    "says ABORT -> hold",
    "says EXPLODE and green LED lit -> press and immediately release",
    "says TAP and green LED lit -> press and immediately release",
    "green LED unlit and more than 8 LEDs lit -> press and immediately release",
    "says DETONATE and LED bar odd -> press and immediately release",
    "otherwise -> hold",
};

// The indicators are fixed for the game, so the text alone decides the answer. Half the buttons need
// a hold and half a tap: pick one, then a random text that gives it (any text if none does).
static void generate_button(ButtonModule& m, bool green_lit, uint8_t bar_count)
{
    m = ButtonModule{};
    const bool want_hold = (rand() % 2) != 0;
    uint8_t candidates[BUTTON_TEXT_COUNT];
    uint8_t candidate_count = 0;
    for (uint8_t text = 0; text < BUTTON_TEXT_COUNT; text++) {
        uint8_t rule;
        if (button_solve(text, green_lit, bar_count, &rule) == want_hold) {
            candidates[candidate_count++] = text;
        }
    }
    m.text = candidate_count > 0 ? candidates[rand() % candidate_count] : (uint8_t) (rand() % BUTTON_TEXT_COUNT);
    m.hold_needed = button_solve(m.text, green_lit, bar_count, &m.rule);
}

// The manual's code rules: every rule that applies changes the current code, in order.
// after[r] gets the code after rule r+1; applies[r] whether it applied; changed[r] whether it changed
// anything. Keep in step with code_rule_text and MANUAL.md.
static void code_solve(const char* shown, bool green_lit, uint8_t bar_count, char* answer,
                       char after[CODE_RULES][TALK_CODE_LENGTH + 1] = nullptr,
                       bool* applies = nullptr, bool* changed = nullptr)
{
    const bool bar_odd = bar_count % 2u == 1u;
    const bool rule_applies[CODE_RULES] = {
        green_lit,                    // 1: add 1 to the first digit (9 -> 0)
        bar_count > TALK_BAR_HIGH,    // 2: every 0 becomes 8
        !bar_odd,                     // 3: every 2 becomes 1
        !green_lit,                   // 4: swap the first and last digits
        bar_odd,                      // 5: the last digit becomes 2
    };
    char code[TALK_CODE_LENGTH + 1];
    memcpy(code, shown, sizeof(code));
    const uint8_t last = TALK_CODE_LENGTH - 1;

    for (uint8_t r = 0; r < CODE_RULES; r++) {
        char before[TALK_CODE_LENGTH + 1];
        memcpy(before, code, sizeof(code));
        if (rule_applies[r]) {
            switch (r) {
                case 0: code[0] = code[0] == '9' ? '0' : (char) (code[0] + 1); break;
                case 1: for (uint8_t i = 0; i < TALK_CODE_LENGTH; i++) { if (code[i] == '0') code[i] = '8'; } break;
                case 2: for (uint8_t i = 0; i < TALK_CODE_LENGTH; i++) { if (code[i] == '2') code[i] = '1'; } break;
                case 3: std::swap(code[0], code[last]); break;
                case 4: code[last] = '2'; break;
            }
        }
        if (after)   { memcpy(after[r], code, sizeof(code)); }
        if (applies) { applies[r] = rule_applies[r]; }
        if (changed) { changed[r] = memcmp(before, code, TALK_CODE_LENGTH) != 0; }
    }
    memcpy(answer, code, TALK_CODE_LENGTH + 1);
}

static const char* const code_rule_text[CODE_RULES] = {
    "green LED lit: add 1 to the first digit",
    "more than 8 LEDs lit: every 0 becomes 8",
    "LED bar even: every 2 becomes 1",
    "green LED unlit: swap the first and last digits",
    "LED bar odd: the last digit becomes 2",
};

// Random code where every rule that applies changes something and the answer differs from the shown
// code, so the experts can't skip a step. With the green LED lit, some codes start with 9 so rule 1
// feeds rule 2 (9 -> 0 -> 8) when that applies.
static void generate_code(CodeModule& m, bool green_lit, uint8_t bar_count)
{
    m = CodeModule{};
    const bool want_nine = green_lit && rand() % 3 == 0;
    for (uint16_t attempt = 0; attempt < TALK_GENERATE_ATTEMPTS; attempt++) {
        for (uint8_t i = 0; i < TALK_CODE_LENGTH; i++) {
            m.shown[i] = (char) ('0' + rand() % 10);
        }
        if (want_nine && attempt < TALK_GENERATE_ATTEMPTS / 2) {
            m.shown[0] = '9';
        }
        m.shown[TALK_CODE_LENGTH] = '\0';
        bool applies[CODE_RULES];
        bool changed[CODE_RULES];
        code_solve(m.shown, green_lit, bar_count, m.answer, nullptr, applies, changed);
        bool all_bite = true;
        for (uint8_t r = 0; r < CODE_RULES; r++) {
            all_bite = all_bite && (!applies[r] || changed[r]);
        }
        if (all_bite && strcmp(m.shown, m.answer) != 0) {
            return;
        }
    }
}

// The manual's dial rules: pattern -> position, then adjust in order. Keep in step with MANUAL.md.
static uint8_t dial_solve(uint8_t pattern, bool lamp_lit, uint8_t bar_count)
{
    uint8_t position = bar_count > TALK_BAR_HIGH ? dial_position_high[pattern] : dial_position_low[pattern];
    if (lamp_lit) {
        position = position % DIAL_POSITIONS + 1; // One position clockwise (8 -> 1)
    }
    return position;
}

static void generate_dial(DialModule& m, bool lamp_lit, uint8_t bar_count)
{
    m = DialModule{};
    m.pattern = (uint8_t) (rand() % DIAL_POSITIONS);
    m.answer = dial_solve(m.pattern, lamp_lit, bar_count);
}

static uint8_t radio_step(uint16_t frequency)
{
    return (uint8_t) ((frequency - RADIO_FREQ_MIN) / RADIO_FREQ_STEP);
}

static uint16_t radio_frequency(uint8_t step)
{
    return (uint16_t) (RADIO_FREQ_MIN + step * RADIO_FREQ_STEP);
}

// The manual's radio rules: the station's lock-in frequency, +0.05 MHz if the LED bar count is even
// (never past the top of the band)
static uint8_t radio_solve(uint8_t station, uint8_t bar_count)
{
    uint8_t step = radio_step(radio_stations[station].lock);
    if (bar_count % 2u == 0u) {
        step = (uint8_t) std::min<uint32_t>(step + 1u, RADIO_STEPS);
    }
    return step;
}

// Knob steps from the station
static uint8_t radio_distance(const RadioModule& m)
{
    const uint8_t station = radio_step(radio_stations[m.station].station);
    return m.step > station ? m.step - station : station - m.step;
}

static void generate_radio(RadioModule& m, uint8_t bar_count)
{
    m = RadioModule{};
    m.station = (uint8_t) (rand() % RADIO_STATIONS);
    m.answer = radio_solve(m.station, bar_count);
}

static void talk_generate_module(TalkModule& module, TalkModuleType type)
{
    module = TalkModule{};
    module.type = type;
    switch (type) {
        case TalkModuleType::WIRES:
            generate_wires(module.wires, talk.bar_count);
            break;
        case TalkModuleType::BUTTON:
            generate_button(module.button, talk.indicator_lit, talk.bar_count);
            break;
        case TalkModuleType::CODE:
            generate_code(module.code, talk.indicator_lit, talk.bar_count);
            break;
        case TalkModuleType::DIAL:
            generate_dial(module.dial, talk.indicator_lit, talk.bar_count);
            break;
        case TalkModuleType::RADIO:
            generate_radio(module.radio, talk.bar_count);
            break;
        case TalkModuleType::COUNT:
            break;
    }
}

// ----- Serial log: every line starts with [TALK] and the game time -----
static const char* const wire_names[WIRE_TYPE_COUNT] = {"SOLID", "DASHED", "DOTTED", "WAVY", "TRIANGLE"};

// "M:SS.t"
static void format_minutes_tenths(char* buffer, size_t size, uint32_t ms)
{
    const uint32_t seconds = ms / 1000u;
    snprintf(buffer, size, "%lu:%02lu.%lu", (unsigned long) (seconds / 60u), (unsigned long) (seconds % 60u),
             (unsigned long) (ms % 1000u / 100u));
}

// Prints "[TALK] M:SS.t " then the message and a newline
static void talk_log(uint32_t now_ms, const char* format, ...)
{
    char time_text[16];
    format_minutes_tenths(time_text, sizeof(time_text), now_ms - talk.start_ms);
    printf("[TALK] %s ", time_text);
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
}

// Logged when a module becomes the active one, so its answer is the latest thing in the log
static void talk_log_module(uint32_t now_ms)
{
    const TalkModule& module = talk.modules[talk.current];
    switch (module.type) {
        case TalkModuleType::WIRES:
        {
            const WiresModule& m = module.wires;
            talk_log(now_ms, "Module %d/%d WIRES (%d wires)", talk.current + 1, talk.module_count, m.count);
            printf("[TALK]  ");
            for (uint8_t i = 0; i < m.count; i++) {
                printf(" %d %s ", i + 1, wire_names[m.types[i]]);
            }
            printf("\n");
            printf("[TALK]   counts: solid %d, dashed %d, dotted %d, wavy %d, triangle %d; bar %d (%s, %s 8)\n",
                   wires_count_type(m, WIRE_SOLID), wires_count_type(m, WIRE_DASHED),
                   wires_count_type(m, WIRE_DOTTED), wires_count_type(m, WIRE_WAVY),
                   wires_count_type(m, WIRE_TRIANGLE), talk.bar_count, talk.bar_count % 2u ? "odd" : "even",
                   talk.bar_count > TALK_BAR_HIGH ? ">" : "<=");
            printf("[TALK]   rule %d: %s -> CUT WIRE %d (LED bar %s)\n", m.rule,
                   wire_rule_text[m.count - WIRES_MIN][m.rule - 1], m.solution + 1,
                   m.bar_checked ? "needed" : "not needed");
            break;
        }
        case TalkModuleType::BUTTON:
        {
            const ButtonModule& m = module.button;
            talk_log(now_ms, "Module %d/%d BUTTON \"%s\"", talk.current + 1, talk.module_count, button_texts[m.text]);
            printf("[TALK]   green LED %s, bar %d (%s, %s 8)\n", talk.indicator_lit ? "lit" : "unlit", talk.bar_count,
                   talk.bar_count % 2u ? "odd" : "even", talk.bar_count > TALK_BAR_HIGH ? ">" : "<=");
            printf("[TALK]   rule %d: %s -> %s\n", m.rule, button_rule_text[m.rule - 1],
                   m.hold_needed ? "HOLD" : "TAP");
            break;
        }
        case TalkModuleType::CODE:
        {
            const CodeModule& m = module.code;
            talk_log(now_ms, "Module %d/%d CODE %s", talk.current + 1, talk.module_count, m.shown);
            printf("[TALK]   green LED %s, bar %d (%s, %s 8)\n", talk.indicator_lit ? "lit" : "unlit", talk.bar_count,
                   talk.bar_count % 2u ? "odd" : "even", talk.bar_count > TALK_BAR_HIGH ? ">" : "<=");
            char answer[TALK_CODE_LENGTH + 1];
            char after[CODE_RULES][TALK_CODE_LENGTH + 1];
            bool applies[CODE_RULES];
            code_solve(m.shown, talk.indicator_lit, talk.bar_count, answer, after, applies, nullptr);
            for (uint8_t r = 0; r < CODE_RULES; r++) {
                if (applies[r]) {
                    printf("[TALK]   rule %d: %s -> %s\n", r + 1, code_rule_text[r], after[r]);
                } else {
                    printf("[TALK]   rule %d: (skip) %s\n", r + 1, code_rule_text[r]);
                }
            }
            printf("[TALK]   -> TYPE %s\n", m.answer);
            break;
        }
        case TalkModuleType::DIAL:
        {
            const DialModule& m = module.dial;
            const uint8_t bits = dial_patterns[m.pattern];
            char rows[2][5];
            for (uint8_t i = 0; i < 4; i++) {
                rows[0][i] = (bits & (0x80 >> i)) ? 'O' : '.';
                rows[1][i] = (bits & (0x08 >> i)) ? 'O' : '.';
            }
            rows[0][4] = rows[1][4] = '\0';
            const bool high = talk.bar_count > TALK_BAR_HIGH;
            talk_log(now_ms, "Module %d/%d DIAL pattern top %s bottom %s (row %d) -> position %d (bar %d, %s 8)",
                     talk.current + 1, talk.module_count, rows[0], rows[1], m.pattern + 1,
                     high ? dial_position_high[m.pattern] : dial_position_low[m.pattern], talk.bar_count, high ? ">" : "<=");
            printf("[TALK]   LAMP %s%s\n", talk.indicator_lit ? "lit" : "unlit", talk.indicator_lit ? " (+1)" : "");
            printf("[TALK]   -> TURN TO %d (knob starts at %d)\n", m.answer, m.position);
            break;
        }
        case TalkModuleType::RADIO:
        {
            const RadioModule& m = module.radio;
            const RadioStation& station = radio_stations[m.station];
            const uint16_t answer = radio_frequency(m.answer);
            const uint16_t start = radio_frequency(m.step);
            talk_log(now_ms, "Module %d/%d RADIO station %d.%02d -> lock-in %d.%02d",
                     talk.current + 1, talk.module_count, station.station / 100, station.station % 100,
                     station.lock / 100, station.lock % 100);
            printf("[TALK]   bar %d (%s)%s\n", talk.bar_count, talk.bar_count % 2u ? "odd" : "even",
                   talk.bar_count % 2u ? "" : " (+0.05)");
            printf("[TALK]   -> LOCK IN %d.%02d (knob starts at %d.%02d)\n", answer / 100, answer % 100,
                   start / 100, start % 100);
            break;
        }
        case TalkModuleType::COUNT:
            break;
    }
}

// Called as a module becomes the active one, before it is logged
static void talk_begin_module(TalkModule& module)
{
    if (module.type == TalkModuleType::DIAL) {
        // Read where the knob is now, and make sure the answer is somewhere else, so the knob always
        // has to be turned (an untouched knob can't solve it by accident)
        DialModule& m = module.dial;
        start_pot_edit(); // Seed the filter so a stale reading doesn't look like a turn
        m.position = (uint8_t) (pot_band(safe_pot_raw(), DIAL_POSITIONS) + 1);
        for (uint8_t tries = 0; m.answer == m.position && tries < 50; tries++) {
            m.pattern = (uint8_t) (rand() % DIAL_POSITIONS);
            m.answer = dial_solve(m.pattern, talk.indicator_lit, talk.bar_count);
        }
    }
    if (module.type == TalkModuleType::RADIO) {
        // Start where the knob is, at least RADIO_START_GAP_STEPS from the station, so it has to be found.
        // Never the same station twice in a row.
        static uint8_t last_station = RADIO_STATIONS; // None yet
        RadioModule& m = module.radio;
        start_pot_edit();
        m.step = (uint8_t) pot_band(safe_pot_raw(), RADIO_STEPS + 1);
        for (uint8_t tries = 0; (radio_distance(m) < RADIO_START_GAP_STEPS || m.station == last_station) && tries < 50; tries++) {
            m.station = (uint8_t) (rand() % RADIO_STATIONS);
            m.answer = radio_solve(m.station, talk.bar_count);
        }
        last_station = m.station;
    }
}

static void start_talk_game(uint32_t now_ms)
{
    talk = TalkGame{};
    srand(time_us_32() ^ ((uint32_t) rand() << 1)); // Mix in the last game's random state too
    talk.mode = (uint8_t) configured_talk_mode;
    talk.bomb_time_ms = configured_talk_time_seconds * 1000u;
    talk.indicator_lit = (rand() % 2) != 0;
    talk.bar_count = (uint8_t) (1 + rand() % TALK_BAR_LEDS);

    // EACH: one of every module type, in random order. A type name: one module of that type.
    // Otherwise that many random modules.
    static_assert((int) TalkModuleType::COUNT == TALK_MODULE_TYPES, "Update TALK_MODULE_TYPES and talk_modules_labels");
    const uint8_t type_count = (uint8_t) TalkModuleType::COUNT;
    TalkModuleType order[TALK_MODULES_MAX];
    if (configured_talk_modules >= 1 && configured_talk_modules <= type_count) {
        talk.module_count = 1;
        order[0] = (TalkModuleType) (configured_talk_modules - 1);
    } else if (configured_talk_modules == 0) {
        talk.module_count = type_count;
        for (uint8_t i = 0; i < type_count; i++) {
            order[i] = (TalkModuleType) i;
        }
        for (uint8_t i = type_count - 1; i > 0; i--) { // Shuffle
            const uint8_t j = (uint8_t) (rand() % (i + 1));
            std::swap(order[i], order[j]);
        }
    } else {
        talk.module_count = (uint8_t) (configured_talk_modules - type_count);
        for (uint8_t i = 0; i < talk.module_count; i++) {
            order[i] = (TalkModuleType) (rand() % type_count);
        }
    }

    for (uint8_t i = 0; i < talk.module_count; i++) {
        talk_generate_module(talk.modules[i], order[i]);
    }

    talk.start_ms = now_ms;
    talk.phase = TalkPhase::PLAYING;
    stop_buzzer();

    if (talk.mode == TALK_MODE_STRIKES) {
        printf("[TALK] ===== START: 3 STRIKES, %lus, MODULES %s =====\n",
               (unsigned long) configured_talk_time_seconds, talk_modules_labels[configured_talk_modules]);
    } else {
        printf("[TALK] ===== START: TRIAL, MODULES %s =====\n", talk_modules_labels[configured_talk_modules]);
    }
    printf("[TALK] Green LED: %s   LED bar: %d (%s)\n", talk.indicator_lit ? "ON" : "OFF",
           talk.bar_count, talk.bar_count % 2u ? "ODD" : "EVEN");
    talk_begin_module(talk.modules[talk.current]);
    talk_log_module(now_ms);
}

// Time shown in TIME TRIAL: time taken plus the mistake penalties
static uint32_t talk_trial_time_ms(uint32_t now_ms)
{
    const uint32_t end_ms = talk.phase == TalkPhase::PLAYING ? now_ms : talk.end_ms;
    return end_ms - talk.start_ms + talk.mistakes * TALK_PENALTY_MS;
}

// 3 STRIKES bomb time left
static uint32_t talk_remaining_ms(uint32_t now_ms)
{
    const uint32_t end_ms = talk.phase == TalkPhase::PLAYING ? now_ms : talk.end_ms;
    const uint32_t elapsed_ms = end_ms - talk.start_ms;
    return elapsed_ms < talk.bomb_time_ms ? talk.bomb_time_ms - elapsed_ms : 0;
}

// The timer exactly as the bomb's screen shows it ("M:SS"): TIME in TIME TRIAL, LEFT in 3 STRIKES
static void talk_timer_text(char* buffer, size_t size, uint32_t now_ms)
{
    if (talk.mode == TALK_MODE_STRIKES) {
        format_minutes_seconds(buffer, size, talk_remaining_ms(now_ms) + 999u);
    } else {
        format_minutes_seconds(buffer, size, talk_trial_time_ms(now_ms));
    }
}

// A full-screen message is showing (module solved or a mistake): the module is hidden
static bool talk_showing_message()
{
    return talk.next_module_ms != 0 || talk.mistake_until_ms != 0;
}

// Back to the module after the mistake message: start it clean
static void talk_resume_after_mistake(TalkModule& module)
{
    if (module.type == TalkModuleType::BUTTON) {
        ButtonModule& m = module.button;
        m.down = false;
        m.lit = 0;
        m.wait_for_up = true; // A press still held from before doesn't count
    } else if (module.type == TalkModuleType::CODE) {
        CodeModule& m = module.code;
        m.wrong = false;
        m.wrong_until_ms = 0;
        m.input_length = 0;
        m.input[0] = '\0';
    }
}

static void talk_end(TalkPhase phase, uint32_t now_ms)
{
    talk.phase = phase;
    talk.end_ms = now_ms;

    char time_text[16];
    const bool defused = phase == TalkPhase::DEFUSED;
    const uint8_t solved = talk.current + (defused ? 1 : 0);
    if (talk.mode == TALK_MODE_STRIKES) {
        format_minutes_tenths(time_text, sizeof(time_text), talk_remaining_ms(now_ms));
        printf("[TALK] ===== %s: modules %d/%d, strikes %d/%d, time left %s =====\n",
               defused ? "DEFUSED" : talk.mistakes >= TALK_STRIKES ? "EXPLODED (3 STRIKES)" : "EXPLODED (OUT OF TIME)",
               solved, talk.module_count, talk.mistakes, TALK_STRIKES, time_text);
    } else {
        char taken_text[16];
        format_minutes_tenths(time_text, sizeof(time_text), talk_trial_time_ms(now_ms));
        format_minutes_tenths(taken_text, sizeof(taken_text), now_ms - talk.start_ms);
        printf("[TALK] ===== DEFUSED: time %s (%s + %dx%lus), mistakes %d =====\n",
               time_text, taken_text, talk.mistakes, (unsigned long) (TALK_PENALTY_MS / 1000u), talk.mistakes);
    }
}

// One line per key in the game: selection moves, cuts and their result
static void talk_log_key(uint32_t now_ms, const TalkModule& module, char key, TalkKeyResult result)
{
    switch (module.type) {
        case TalkModuleType::WIRES:
        {
            const WiresModule& m = module.wires;
            const uint8_t wire = m.selected;
            if (key == '*' || key == '#') {
                talk_log(now_ms, "select wire %d (%s)", wire + 1, wire_names[m.types[wire]]);
            } else if (key == 'E' && result == TalkKeyResult::NONE) {
                talk_log(now_ms, "wire %d already cut", wire + 1);
            } else if (result == TalkKeyResult::SOLVED) {
                talk_log(now_ms, "CUT wire %d (%s): CORRECT, module %d/%d done", wire + 1,
                         wire_names[m.types[wire]], talk.current + 1, talk.module_count);
            } else if (result == TalkKeyResult::MISTAKE) {
                if (talk.mode == TALK_MODE_STRIKES) {
                    talk_log(now_ms, "CUT wire %d (%s): WRONG, strikes %d/%d", wire + 1,
                             wire_names[m.types[wire]], talk.mistakes + 1, TALK_STRIKES);
                } else {
                    talk_log(now_ms, "CUT wire %d (%s): WRONG, mistakes %d, penalty +%lus", wire + 1,
                             wire_names[m.types[wire]], talk.mistakes + 1,
                             (unsigned long) ((talk.mistakes + 1) * TALK_PENALTY_MS / 1000u));
                }
            }
            break;
        }
        case TalkModuleType::CODE:
        {
            const CodeModule& m = module.code;
            if (result == TalkKeyResult::SOLVED) {
                talk_log(now_ms, "entered %s: CORRECT", m.input);
            } else if (result == TalkKeyResult::MISTAKE) {
                talk_log(now_ms, "entered %s, needed %s: WRONG", m.input, m.answer);
            } else if (key == '*') {
                talk_log(now_ms, "input cleared");
            } else if (key >= '0' && key <= '9') {
                talk_log(now_ms, "typed %c (input %s)", key, m.input);
            }
            break;
        }
        case TalkModuleType::DIAL:
        {
            const DialModule& m = module.dial;
            if (result == TalkKeyResult::SOLVED) {
                talk_log(now_ms, "submitted %d: CORRECT", m.position);
            } else if (result == TalkKeyResult::MISTAKE) {
                talk_log(now_ms, "submitted %d, needed %d: WRONG", m.position, m.answer);
            }
            break;
        }
        case TalkModuleType::RADIO:
        {
            const RadioModule& m = module.radio;
            const uint16_t tuned = radio_frequency(m.step);
            const uint16_t answer = radio_frequency(m.answer);
            if (result == TalkKeyResult::SOLVED) {
                talk_log(now_ms, "locked in %d.%02d: CORRECT", tuned / 100, tuned % 100);
            } else if (result == TalkKeyResult::MISTAKE) {
                talk_log(now_ms, "locked in %d.%02d, needed %d.%02d: WRONG", tuned / 100, tuned % 100,
                         answer / 100, answer % 100);
            }
            break;
        }
        case TalkModuleType::BUTTON: // Logged by button_update
        case TalkModuleType::COUNT:
            break;
    }
}

static TalkKeyResult wires_key(WiresModule& m, char key)
{
    switch (key) {
        case '*':
            m.selected = m.selected == 0 ? m.count - 1 : m.selected - 1;
            break;
        case '#':
            m.selected = m.selected + 1 >= m.count ? 0 : m.selected + 1;
            break;
        case 'E': // Enter cuts
            if (m.cut_mask & (1u << m.selected)) {
                break; // Already cut
            }
            m.cut_mask |= (uint8_t) (1u << m.selected);
            return m.selected == m.solution ? TalkKeyResult::SOLVED : TalkKeyResult::MISTAKE;
        default:
            break;
    }
    return TalkKeyResult::NONE;
}

// key: numpad key, or 'E' for Enter
static TalkKeyResult code_key(CodeModule& m, char key)
{
    if (m.wrong) {
        return TalkKeyResult::NONE; // Wrong code showing; code_update clears it
    }
    if (key == '*') {
        m.input_length = 0;
        m.input[0] = '\0';
    } else if (key >= '0' && key <= '9' && m.input_length < TALK_CODE_LENGTH) {
        m.input[m.input_length++] = key;
        m.input[m.input_length] = '\0';
        if (m.input_length == TALK_CODE_LENGTH) {
            if (strcmp(m.input, m.answer) == 0) {
                return TalkKeyResult::SOLVED;
            }
            m.wrong = true;
            return TalkKeyResult::MISTAKE;
        }
    }
    return TalkKeyResult::NONE;
}

// Clears a wrong code after TALK_CODE_WRONG_MS
static void code_update(CodeModule& m, uint32_t now_ms)
{
    if (!m.wrong) {
        return;
    }
    if (m.wrong_until_ms == 0) {
        m.wrong_until_ms = now_ms + TALK_CODE_WRONG_MS;
    } else if ((int32_t) (now_ms - m.wrong_until_ms) >= 0) {
        m.wrong = false;
        m.wrong_until_ms = 0;
        m.input_length = 0;
        m.input[0] = '\0';
    }
}

static TalkKeyResult dial_key(DialModule& m, char key)
{
    if (key != 'E' || m.position == 0) {
        return TalkKeyResult::NONE;
    }
    return m.position == m.answer ? TalkKeyResult::SOLVED : TalkKeyResult::MISTAKE;
}

// Reads the knob into 8 positions (with hysteresis) and logs changes
static void dial_update(DialModule& m, uint32_t now_ms)
{
    const uint8_t position = (uint8_t) pot_to_value(safe_pot_raw(), m.position, 1, DIAL_POSITIONS, 1);
    if (position != m.position) {
        m.position = position;
        talk_log(now_ms, "knob -> %d", position);
    }
}

static TalkKeyResult radio_key(RadioModule& m, char key)
{
    if (key != 'E') {
        return TalkKeyResult::NONE;
    }
    return m.step == m.answer ? TalkKeyResult::SOLVED : TalkKeyResult::MISTAKE;
}

// Reads the knob into frequency steps (with hysteresis); logs changes while the station is in range
static void radio_update(RadioModule& m, uint32_t now_ms)
{
    const uint8_t step = (uint8_t) pot_to_value(safe_pot_raw(), m.step, 0, RADIO_STEPS, 1);
    if (step != m.step) {
        m.step = step;
        const uint8_t distance = radio_distance(m);
        if (distance <= RADIO_RANGE_STEPS) {
            const uint16_t tuned = radio_frequency(step);
            talk_log(now_ms, "tuned %d.%02d (%d step%s from the station)", tuned / 100, tuned % 100, distance,
                     distance == 1 ? "" : "s");
        }
    }
}

static TalkKeyResult talk_module_key(TalkModule& module, char key)
{
    switch (module.type) {
        case TalkModuleType::WIRES: return wires_key(module.wires, key);
        case TalkModuleType::CODE: return code_key(module.code, key);
        case TalkModuleType::DIAL: return dial_key(module.dial, key);
        case TalkModuleType::RADIO: return radio_key(module.radio, key);
        case TalkModuleType::BUTTON: break; // Uses the held state (button_update) instead
        case TalkModuleType::COUNT: break;
    }
    return TalkKeyResult::NONE;
}

// button_down: Enter is held. Judged on release: a tap must be shorter than TALK_BUTTON_TAP_MS;
// a hold must be released when the timer shows the digit for the number of lit circles.
static TalkKeyResult button_update(ButtonModule& m, uint32_t now_ms, bool raw_down)
{
    // A press counts at its first down reading: the loop is slow (it redraws the screen), so waiting
    // for a second reading lost quick taps. A release must read up for TALK_BUTTON_DEBOUNCE_MS, since
    // contact bounce on a release looked like a second, very short press (an extra mistake on hold
    // buttons). The release is timed, and the timer read, at the first up reading.
    m.raw_down = raw_down;
    if (raw_down) {
        m.stable_down = true;
        m.up_pending = false;
    } else if (m.stable_down) {
        if (!m.up_pending) {
            m.up_pending = true;
            m.up_ms = now_ms;
            if (talk.shown_timer[0] != '\0') {
                snprintf(m.up_timer, sizeof(m.up_timer), "%s", talk.shown_timer);
            } else {
                talk_timer_text(m.up_timer, sizeof(m.up_timer), now_ms);
            }
        }
        if (now_ms - m.up_ms >= TALK_BUTTON_DEBOUNCE_MS) {
            m.stable_down = false;
            m.up_pending = false;
        }
    }
    const bool button_down = m.stable_down;

    // Wait until the button is really up: the raw reading must be up and the debounced state must
    // have caught up. (Checking only the debounced state let a press still held from the menu, or its
    // bounce, through before debouncing noticed it, and the quick release then counted as a tap.)
    if (m.wait_for_up) {
        m.wait_for_up = m.raw_down || m.stable_down;
        return TalkKeyResult::NONE;
    }

    if (button_down) {
        if (!m.down) {
            m.down = true;
            m.down_ms = now_ms;
            m.lit = 0;
            talk_log(now_ms, "button pressed");
        } else if (m.lit == 0 && !m.up_pending && now_ms - m.down_ms >= TALK_BUTTON_TAP_MS) {
            if (!m.hold_needed) {
                // Needed a tap: holding past the tap time is a mistake straight away
                m.down = false;
                m.wait_for_up = true; // Wait for the release before the next try
                talk_log(now_ms, "held past %d ms, needed TAP: WRONG", TALK_BUTTON_TAP_MS);
                return TalkKeyResult::MISTAKE;
            }
            m.lit = (uint8_t) (1 + rand() % BUTTON_CIRCLES);
            talk_log(now_ms, "holding: %d circle%s lit -> release when the timer shows a %c", m.lit,
                     m.lit == 1 ? "" : "s", button_release_digits[m.lit]);
        }
        return TalkKeyResult::NONE;
    }

    if (!m.down) {
        return TalkKeyResult::NONE;
    }

    // Released
    m.down = false;
    const uint32_t held_ms = m.up_ms - m.down_ms;
    const bool was_hold = m.lit != 0;
    const uint8_t lit = m.lit;
    m.lit = 0;
    // Judge the timer the defuser was looking at when they let go, not one ticked over since
    const char* timer = m.up_timer;

    bool correct;
    if (!m.hold_needed) {
        correct = !was_hold;
        talk_log(now_ms, "released after %lu ms (%s), needed TAP: %s", (unsigned long) held_ms,
                 was_hold ? "HOLD" : "TAP", correct ? "CORRECT" : "WRONG");
    } else if (!was_hold) {
        correct = false;
        talk_log(now_ms, "released after %lu ms (TAP), needed HOLD: WRONG", (unsigned long) held_ms);
    } else {
        correct = strchr(timer, button_release_digits[lit]) != nullptr;
        talk_log(now_ms, "released at timer %s, needed a %c: %s", timer, button_release_digits[lit],
                 correct ? "CORRECT" : "WRONG");
    }
    return correct ? TalkKeyResult::SOLVED : TalkKeyResult::MISTAKE;
}

// Called every loop for modules that use the held state of Enter / 0
static TalkKeyResult talk_module_update(TalkModule& module, uint32_t now_ms, bool button_down)
{
    switch (module.type) {
        case TalkModuleType::BUTTON: return button_update(module.button, now_ms, button_down);
        case TalkModuleType::CODE: code_update(module.code, now_ms); break;
        case TalkModuleType::DIAL: dial_update(module.dial, now_ms); break;
        case TalkModuleType::RADIO: radio_update(module.radio, now_ms); break;
        case TalkModuleType::WIRES: break;
        case TalkModuleType::COUNT: break;
    }
    return TalkKeyResult::NONE;
}

// key: numpad key pressed this loop, 'E' for Enter, or 0. button_down: Enter is held.
static void update_talk(uint32_t now_ms, char key, bool button_down)
{
    if (talk.phase != TalkPhase::PLAYING) {
        return;
    }

    if (talk.mode == TALK_MODE_STRIKES && talk_remaining_ms(now_ms) == 0) {
        talk_end(TalkPhase::EXPLODED, now_ms);
        return;
    }

    // Short pause after a module is solved, then the next one
    if (talk.next_module_ms != 0) {
        if ((int32_t) (now_ms - talk.next_module_ms) < 0) {
            return;
        }
        talk.next_module_ms = 0;
        talk.current++;
        talk_begin_module(talk.modules[talk.current]);
        talk_log_module(now_ms);
    }

    // Mistake message: keys are ignored until it's gone
    if (talk.mistake_until_ms != 0) {
        if ((int32_t) (now_ms - talk.mistake_until_ms) < 0) {
            return;
        }
        talk.mistake_until_ms = 0;
        talk_resume_after_mistake(talk.modules[talk.current]);
    }

    TalkModule& module = talk.modules[talk.current];
    TalkKeyResult result = TalkKeyResult::NONE;
    if (key != 0) {
        result = talk_module_key(module, key);
        talk_log_key(now_ms, module, key, result); // Before mistakes/current change
    }
    if (result == TalkKeyResult::NONE) {
        result = talk_module_update(module, now_ms, button_down);
    }
    switch (result) {
        case TalkKeyResult::SOLVED:
            if (talk.current + 1 >= talk.module_count) {
                talk_end(TalkPhase::DEFUSED, now_ms);
            } else {
                talk.next_module_ms = now_ms + TALK_MODULE_DONE_MS;
                talk.pending_sound = BeepPattern::DEFUSED;
            }
            break;
        case TalkKeyResult::MISTAKE:
            talk.mistakes++;
            if (talk.mode == TALK_MODE_STRIKES && talk.mistakes >= TALK_STRIKES) {
                talk_end(TalkPhase::EXPLODED, now_ms);
            } else {
                talk.mistake_until_ms = now_ms + TALK_MISTAKE_MS;
                talk.pending_sound = BeepPattern::SAFE_WRONG;
            }
            break;
        case TalkKeyResult::NONE:
            break;
    }
}

// Vertical offset of a wire's line at step x along it (dashed/dotted gaps are handled by the caller)
static int8_t wire_offset(uint8_t type, uint8_t x)
{
    static const int8_t sine[12] = {0, 1, 2, 2, 2, 1, 0, -1, -2, -2, -2, -1}; // Period 12 px, +/-2 px, round tops
    static const int8_t triangle[6] = {3, 1, -1, -3, -1, 1};                  // Period 6 px, +/-3 px, sharp points
    switch (type) {
        case WIRE_WAVY:     return sine[x % 12];
        case WIRE_TRIANGLE: return triangle[x % 6];
        default:            return 0;
    }
}

// Whether a wire's line has a pixel at step x (gaps for dashed and dotted)
static bool wire_drawn(uint8_t type, uint8_t x)
{
    switch (type) {
        case WIRE_DASHED: return x % 8 < 5; // 5 on, 3 off
        case WIRE_DOTTED: return x % 3 == 0; // 1 on, 2 off
        default:          return true;
    }
}

// Wires in the area left of x = 82, centred vertically, 10 px apart
static void draw_wires(const WiresModule& m, uint32_t now_ms, bool show_selection)
{
    const uint8_t spacing = 10;
    const uint8_t first_y = (uint8_t) ((DISPLAY_HEIGHT - m.count * spacing) / 2 + spacing / 2);
    const uint8_t line_start_x = 4;
    const uint8_t line_end_x = 77;
    const uint8_t cut_start_x = 38; // Gap shown in a cut wire
    const uint8_t cut_end_x = 45;

    for (uint8_t i = 0; i < m.count; i++) {
        const uint8_t y = first_y + i * spacing;
        const uint8_t type = m.types[i];
        const bool cut = m.cut_mask & (1u << i);
        int16_t previous_y = -1;
        for (uint8_t x = line_start_x; x <= line_end_x; x++) {
            const uint8_t step = x - line_start_x;
            if ((cut && x >= cut_start_x && x <= cut_end_x) || !wire_drawn(type, step)) {
                previous_y = -1;
                continue;
            }
            // Cut ends droop by a pixel
            const uint8_t droop = (cut && (x == cut_start_x - 1 || x == cut_end_x + 1)) ? 1 : 0;
            const int16_t pixel_y = y + wire_offset(type, step) + droop;
            // Join steep steps (the triangle's slopes) with a vertical line
            if (previous_y >= 0 && (pixel_y - previous_y > 1 || previous_y - pixel_y > 1)) {
                display.draw_fast_vline((uint8_t) std::min(previous_y, pixel_y), (uint8_t) std::max(previous_y, pixel_y), x);
            } else {
                display.draw_pixel(x, (uint8_t) pixel_y);
            }
            previous_y = pixel_y;
        }
        if (show_selection && i == m.selected && (now_ms / TALK_SELECT_BLINK_MS) % 2u == 0u) {
            display.draw_box(0, y - 4, 81, y + 4);
        }
    }
}

// Big round button with its word (left), and the 4 hold circles stacked on its right.
// Pressed: the button fills in, with the word in a cleared box.
static void draw_button(const ButtonModule& m)
{
    const int16_t center_x = 34;
    const int16_t center_y = 31;
    const int16_t radius = 27;
    const char* text = button_texts[m.text];
    uint8_t text_width, text_height;
    display.get_str_dimensions(text, &text_width, &text_height);
    const uint8_t text_x = (uint8_t) (center_x - text_width / 2);
    const uint8_t text_y = (uint8_t) (center_y - text_height / 2);

    if (m.down) {
        display.fill_circle(center_x, center_y, radius);
        display.fill_rect(1, text_x - 2, text_y - 2, text_x + text_width + 1, text_y + text_height + 1);
    } else {
        display.draw_circle(center_x, center_y, radius);
        display.draw_circle(center_x, center_y, radius - 1);
    }
    display.set_cursor(text_x, text_y);
    display.print(text);

    // Hold circles: hollow, the first m.lit from the top filled while held
    const int16_t circle_x = 75;
    const int16_t circle_radius = 4;
    for (uint8_t i = 0; i < BUTTON_CIRCLES; i++) {
        const int16_t y = (int16_t) (10 + i * 14);
        if (i < m.lit) {
            display.fill_circle(circle_x, y, circle_radius);
        } else {
            display.draw_circle(circle_x, y, circle_radius);
        }
    }
}

// Spaced digits in the large font, with _ for digits not typed yet
static void print_code_digits(const char* digits, uint8_t x, uint8_t y)
{
    char spaced[2 * TALK_CODE_LENGTH];
    const size_t length = strlen(digits);
    for (uint8_t i = 0; i < TALK_CODE_LENGTH; i++) {
        spaced[2 * i] = i < length ? digits[i] : '_';
        spaced[2 * i + 1] = ' ';
    }
    spaced[2 * TALK_CODE_LENGTH - 1] = '\0';
    display.set_font(press_start_2p);
    display.set_cursor(x, y);
    display.print(spaced);
    display.set_font(too_simple);
}

// Shown code at the top, the typed input below (like the Bomb Defuse screen)
static void draw_code(const CodeModule& m, uint32_t now_ms)
{
    display.set_cursor(4, 2);
    display.print("CODE");
    print_code_digits(m.shown, 12, 11);
    display.draw_box(4, 8, 77, 21);

    display.set_cursor(4, 30);
    if (m.wrong) {
        if ((now_ms / SAFE_WAIT_FLASH_MS) % 2u == 0u) {
            display.print("WRONG CODE");
        }
    } else {
        display.print("INPUT");
    }
    print_code_digits(m.input, 12, 39);
}

// Dot pattern (top left) and a dial numbered 1-8 with a needle that snaps to the knob position.
// The 270 deg sweep matches the knob, with the gap at the bottom.
static void draw_dial(const DialModule& m)
{
    const uint8_t bits = dial_patterns[m.pattern];
    for (uint8_t row = 0; row < 2; row++) {
        for (uint8_t col = 0; col < 4; col++) {
            const int16_t x = 5 + col * 8;
            const int16_t y = 5 + row * 9;
            if (bits & (0x80 >> (row * 4 + col))) {
                display.fill_circle(x, y, 3);
            } else {
                display.draw_circle(x, y, 3);
            }
        }
    }

    const int16_t center_x = 56;
    const int16_t center_y = 38;
    const int16_t radius = 18;
    display.draw_circle(center_x, center_y, radius);
    display.fill_circle(center_x, center_y, 2);
    for (uint8_t i = 0; i < DIAL_POSITIONS; i++) {
        const float angle = (135.0f + i * 270.0f / (DIAL_POSITIONS - 1)) * (float) M_PI / 180.0f;
        const float c = cosf(angle);
        const float sn = sinf(angle);
        // Tick inside the rim, number outside it
        display.draw_line((uint8_t) (center_x + c * (radius - 3)), (uint8_t) (center_y + sn * (radius - 3)),
                          (uint8_t) (center_x + c * radius), (uint8_t) (center_y + sn * radius));
        char label[2] = {(char) ('1' + i), '\0'};
        display.set_cursor((uint8_t) (center_x + c * (radius + 6) - 2), (uint8_t) (center_y + sn * (radius + 6) - 3));
        display.print(label);
    }
    if (m.position != 0) {
        const float angle = (135.0f + (m.position - 1) * 270.0f / (DIAL_POSITIONS - 1)) * (float) M_PI / 180.0f;
        display.draw_line((uint8_t) center_x, (uint8_t) center_y,
                          (uint8_t) (center_x + cosf(angle) * (radius - 5)), (uint8_t) (center_y + sinf(angle) * (radius - 5)));
    }
}

// Tuning scale (1.5 px per 0.05 MHz step, a tick every 0.50 MHz, taller and labelled at whole MHz)
// with a needle, and the frequency in the large font below.
static uint8_t radio_scale_x(uint8_t step)
{
    return (uint8_t) (3 + step * 3 / 2);
}

static void draw_radio(const RadioModule& m)
{
    const uint8_t base_y = 22;  // Scale line
    display.draw_fast_hline(radio_scale_x(0), radio_scale_x(RADIO_STEPS), base_y);
    for (uint16_t f = (RADIO_FREQ_MIN + 49) / 50 * 50; f <= RADIO_FREQ_MAX; f += 50) { // Every 0.50 MHz
        const uint8_t x = radio_scale_x(radio_step(f));
        const bool major = f % 100 == 0;
        display.draw_fast_vline(base_y - (major ? 6 : 3), base_y, x);
        if (major) {
            char label[4];
            snprintf(label, sizeof(label), "%d", f / 100);
            display.set_cursor(x - 5, base_y + 3);
            display.print(label);
        }
    }

    // Needle with a small arrow head on top
    const uint8_t x = radio_scale_x(m.step);
    display.draw_fast_vline(4, base_y + 1, x);
    display.draw_fast_hline(x - 2, x + 2, 4);
    display.draw_fast_hline(x - 1, x + 1, 5);

    const uint16_t frequency = radio_frequency(m.step);
    const uint8_t center_x = radio_scale_x(RADIO_STEPS / 2);
    char text[12];
    snprintf(text, sizeof(text), "%d.%02d", frequency / 100, frequency % 100);
    display.set_font(press_start_2p);
    display.set_cursor(center_x - 8 * 6 / 2, 38);
    display.print(text);
    display.set_font(too_simple);
    display.set_cursor(center_x - 6, 50);
    display.print("MHZ");
}

static void talk_draw_module(const TalkModule& module, uint32_t now_ms, bool show_selection)
{
    switch (module.type) {
        case TalkModuleType::WIRES: draw_wires(module.wires, now_ms, show_selection); break;
        case TalkModuleType::BUTTON: draw_button(module.button); break;
        case TalkModuleType::CODE: draw_code(module.code, now_ms); break;
        case TalkModuleType::DIAL: draw_dial(module.dial); break;
        case TalkModuleType::RADIO: draw_radio(module.radio); break;
        case TalkModuleType::COUNT: break;
    }
}

// Controls hint for the current module (right column, bottom lines)
static const char* talk_module_action(const TalkModule& module)
{
    switch (module.type) {
        case TalkModuleType::WIRES: return "E: CUT";
        case TalkModuleType::BUTTON: return "E: PRESS";
        case TalkModuleType::CODE: return "0-9: TYPE";
        case TalkModuleType::DIAL: return "E: SUBMIT";
        case TalkModuleType::RADIO: return "E: LOCK";
        case TalkModuleType::COUNT: break;
    }
    return "E: ENTER";
}

// The full-screen "BOMB DEFUSED!" / "BOOM!" is showing (Enter can't leave the end screen yet)
static bool talk_showing_end_message(uint32_t now_ms)
{
    return (talk.phase == TalkPhase::DEFUSED || talk.phase == TalkPhase::EXPLODED) &&
           now_ms - talk.end_ms < TALK_END_MESSAGE_MS;
}

// Prints text centred across the screen at y in the current font
static void print_centered(const char* text, uint8_t y)
{
    uint8_t width, height;
    display.get_str_dimensions(text, &width, &height);
    display.set_cursor((uint8_t) (width < DISPLAY_WIDTH ? (DISPLAY_WIDTH - width) / 2 : 0), y);
    display.print(text);
}

// Full-screen message in the big font: "DISARMED!" after a solved module, "WRONG!" after a mistake.
// The mistake's border flashes.
static void draw_talk_message(uint32_t now_ms)
{
    char line[24];
    const bool mistake = talk.mistake_until_ms != 0;
    display.set_font(press_start_2p);
    if (!mistake || (now_ms / SAFE_WAIT_FLASH_MS) % 2u == 0u) {
        display.draw_box(0, 0, DISPLAY_WIDTH - 1, DISPLAY_HEIGHT - 1);
        display.draw_box(2, 2, DISPLAY_WIDTH - 3, DISPLAY_HEIGHT - 3);
    }
    if (mistake) {
        print_centered("WRONG!", 18);
        if (talk.mode == TALK_MODE_STRIKES) {
            // Strikes as on the right column: X used, - left ("X X -")
            for (uint8_t i = 0; i < TALK_STRIKES; i++) {
                line[2 * i] = i < talk.mistakes ? 'X' : '-';
                line[2 * i + 1] = ' ';
            }
            line[2 * TALK_STRIKES - 1] = '\0';
        } else {
            snprintf(line, sizeof(line), "+%lu SECONDS", (unsigned long) (TALK_PENALTY_MS / 1000u));
        }
    } else {
        snprintf(line, sizeof(line), "MODULE %d/%d", talk.current + 1, talk.module_count);
        print_centered(line, 18);
        snprintf(line, sizeof(line), "DISARMED!");
    }
    print_centered(line, 36);
    display.set_font(too_simple);
}

static void draw_talk(uint32_t now_ms)
{
    char line[24];
    display.set_font(too_simple);
    const uint8_t line_height = display.get_font_height();
    const bool strikes = talk.mode == TALK_MODE_STRIKES;

    switch (talk.phase) {
        case TalkPhase::IDLE:
            break;

        case TalkPhase::PLAYING:
        {
            if (talk_showing_message()) {
                draw_talk_message(now_ms);
                break;
            }
            const TalkModule& module = talk.modules[talk.current];
            talk_draw_module(module, now_ms, true);

            // Right column
            const uint8_t x = 85;
            display.set_cursor(x, 0);
            display.print("MODULE");
            snprintf(line, sizeof(line), "%d/%d", talk.current + 1, talk.module_count);
            display.set_cursor(x, line_height);
            display.print(line);

            display.set_cursor(x, 2 * line_height);
            display.print(strikes ? "LEFT" : "TIME");
            talk_timer_text(line, sizeof(line), now_ms);
            snprintf(talk.shown_timer, sizeof(talk.shown_timer), "%s", line); // The button module checks this text
            display.set_cursor(x, 3 * line_height);
            display.print(line);

            display.set_cursor(x, 4 * line_height);
            if (strikes) {
                display.print("STRIKES");
                for (uint8_t i = 0; i < TALK_STRIKES; i++) {
                    line[2 * i] = i < talk.mistakes ? 'X' : '-';
                    line[2 * i + 1] = ' ';
                }
                line[2 * TALK_STRIKES - 1] = '\0';
            } else {
                display.print("MISTAKES");
                snprintf(line, sizeof(line), "%d", talk.mistakes);
            }
            display.set_cursor(x, 5 * line_height);
            display.print(line);

            if (module.type == TalkModuleType::WIRES) {
                display.set_cursor(x, 7 * line_height);
                display.print("STAR: UP"); // The font's * is only 1 px wide
                display.set_cursor(x, 8 * line_height);
                display.print("#:DOWN");
            } else if (module.type == TalkModuleType::CODE) {
                display.set_cursor(x, 8 * line_height);
                display.print("STAR: CLR");
            } else if (module.type == TalkModuleType::DIAL) {
                display.set_cursor(x, 8 * line_height);
                display.print("KNOB: TURN");
            } else if (module.type == TalkModuleType::RADIO) {
                display.set_cursor(x, 8 * line_height);
                display.print("KNOB: TUNE");
            }
            display.set_cursor(x, 9 * line_height);
            display.print(talk_module_action(module));
            break;
        }

        case TalkPhase::DEFUSED:
        case TalkPhase::EXPLODED:
        {
            const bool defused = talk.phase == TalkPhase::DEFUSED;
            if (talk_showing_end_message(now_ms)) {
                display.set_font(press_start_2p);
                display.draw_box(0, 0, DISPLAY_WIDTH - 1, DISPLAY_HEIGHT - 1);
                display.draw_box(2, 2, DISPLAY_WIDTH - 3, DISPLAY_HEIGHT - 3);
                print_centered(defused ? "BOMB" : "BOOM!", 18);
                print_centered(defused ? "DEFUSED!" : "BOMB EXPLODED", 36);
                display.set_font(too_simple);
                break;
            }
            display.set_cursor(0, 0);
            display.print(defused ? "BOMB DEFUSED!" : "BOOM! BOMB EXPLODED");
            uint8_t row = 2;
            if (!defused && strikes) {
                display.set_cursor(0, row++ * line_height);
                display.print(talk.mistakes >= TALK_STRIKES ? "3 STRIKES" : "OUT OF TIME");
            }
            snprintf(line, sizeof(line), "MODULES: %d/%d", talk.current + (defused ? 1 : 0), talk.module_count);
            display.set_cursor(0, row++ * line_height);
            display.print(line);
            snprintf(line, sizeof(line), strikes ? "STRIKES: %d/%d" : "MISTAKES: %d", talk.mistakes, TALK_STRIKES);
            display.set_cursor(0, row++ * line_height);
            display.print(line);
            if (strikes) {
                format_minutes_tenths(line, sizeof(line), talk_remaining_ms(now_ms));
                display.set_cursor(0, row++ * line_height);
                display.print("TIME LEFT: ");
                display.print(line);
            } else {
                snprintf(line, sizeof(line), "PENALTY: +%lus", (unsigned long) (talk.mistakes * TALK_PENALTY_MS / 1000u));
                display.set_cursor(0, row++ * line_height);
                display.print(line);
                format_minutes_tenths(line, sizeof(line), talk_trial_time_ms(now_ms));
                display.set_cursor(0, row++ * line_height);
                display.print("TOTAL TIME: ");
                display.print(line);
            }
            display.set_cursor(0, 9 * line_height);
            display.print("ENTER: MENU");
            break;
        }
    }

    display.set_font(press_start_2p);
}

// LED bar indicator: bar_count LEDs from LED 0 in blue; the rest are off
static void render_talk_leds()
{
    const uint32_t color = hsv_to_grb((uint16_t) (TALK_BAR_HUE_DEG * HUE_FACTOR), 255, TALK_BAR_BRIGHTNESS);
    for (uint32_t pixel_index = 0; pixel_index < NUM_LEDS; pixel_index++) {
        put_pixel(pixel_index < talk.bar_count ? color : 0u);
    }
}

// Bomb beep: countdown_remaining_ms to pass to update_buzzer for the TTT_BOMB pattern
static uint32_t talk_beep_countdown_ms(uint32_t now_ms)
{
    // A fixed period in both modes (the TTT pattern's period is time left / TTT_BEEP_PERIOD_DIVISOR)
    (void) now_ms;
    return TALK_BEEP_PERIOD_MS * TTT_BEEP_PERIOD_DIVISOR;
}

// LAMP: the bomb indicator, except during the radio module, where it blinks faster closer to the
// station (fastest on it) and is off out of range
static bool talk_lamp_on(uint32_t now_ms)
{
    if (talk.phase != TalkPhase::PLAYING || talk_showing_message() ||
        talk.modules[talk.current].type != TalkModuleType::RADIO) {
        return talk.indicator_lit;
    }
    RadioModule& m = talk.modules[talk.current].radio;
    const uint8_t distance = radio_distance(m);
    if (distance > RADIO_RANGE_STEPS) {
        return false;
    }
    if ((int32_t) (now_ms - m.blink_next_ms) >= 0) {
        const float closeness = 1.0f - (float) distance / (float) RADIO_RANGE_STEPS;
        const uint32_t period_ms = RADIO_BLINK_FAR_MS
            - (uint32_t) ((RADIO_BLINK_FAR_MS - RADIO_BLINK_NEAR_MS) * closeness * closeness);
        m.blink_on_until_ms = now_ms + RADIO_BLINK_ON_MS;
        m.blink_next_ms = now_ms + period_ms;
    }
    return (int32_t) (now_ms - m.blink_on_until_ms) < 0;
}

static void update_talk_sound(uint32_t now_ms, bool in_menu)
{
    safe_sound_style = false;
    // Every sound (beeps, WRONG, DONE, explosion) is VOLUME as an AUTO sound level, capped for the defuser's ears
    buzzer_level_override = in_menu ? 0 : ear_safe_level();

    if (in_menu) {
        talk.pending_sound = BeepPattern::NONE;
        stop_buzzer();
        return;
    }

    if (talk.pending_sound != BeepPattern::NONE) {
        play_beep_pattern_once(talk.pending_sound, now_ms);
        talk.pending_sound = BeepPattern::NONE;
        return;
    }

    switch (talk.phase) {
        case TalkPhase::PLAYING:
            if (buzzer.pattern == BeepPattern::DEFUSED || buzzer.pattern == BeepPattern::SAFE_WRONG) {
                return; // Let it finish
            }
            if (talk.modules[talk.current].type == TalkModuleType::RADIO && talk_showing_message()) {
                stop_buzzer(); // No Morse behind a message
                break;
            }
            if (talk.modules[talk.current].type == TalkModuleType::RADIO) {
                // Radio: the bomb beeps are muted. The station's Morse is heard within
                // RADIO_MORSE_RANGE_STEPS and fades exponentially: the ear-safe level only on the station.
                const uint8_t distance = radio_distance(talk.modules[talk.current].radio);
                if (distance <= RADIO_MORSE_RANGE_STEPS) {
                    const uint32_t level = std::max<uint32_t>(ear_safe_level() >> (RADIO_MORSE_FADE_SHIFT * distance), 1u);
                    buzzer_level_override = level;
                    start_beep_pattern(BeepPattern::MORSE, now_ms);
                    static uint32_t logged_level = 0;
                    if (level != logged_level) {
                        logged_level = level;
                        BeepTone tone;
                        uint32_t volume;
                        sound_level_to_tone_volume(level, &tone, &volume);
                        talk_log(now_ms, "morse level %lu (%s tone, volume %lu%%)", (unsigned long) level,
                                 tone == TONE_HIGH ? "HIGH" : "MED", (unsigned long) volume);
                    }
                } else {
                    stop_buzzer();
                }
                break;
            }
            start_beep_pattern(BeepPattern::TTT_BOMB, now_ms);
            break;
        case TalkPhase::DEFUSED:
        case TalkPhase::EXPLODED:
            if (!talk.end_sound_played) {
                play_beep_pattern_once(talk.phase == TalkPhase::DEFUSED ? BeepPattern::DEFUSED : BeepPattern::GAME_OVER, now_ms);
                talk.end_sound_played = true;
            }
            break;
        case TalkPhase::IDLE:
            stop_buzzer();
            break;
    }
}


// Indicator LED extras on top of the beeps: numpad key flash and the green LED test
static uint32_t indicator_key_flash_until_ms = 0;

static void update_indicator_extra(uint32_t now_ms, bool in_menu)
{
    bool on = now_ms < indicator_key_flash_until_ms;

    if (in_menu && green_led_test_active) {
        on = green_led_test_on(now_ms);
    }

    indicator_extra_on = on;
}

int main() {
    stdio_init_all();

    gpio_init(BLUE_BUTTON_PIN);
    gpio_init(BOOT_BUTTON_PIN);
    gpio_init(RED_BUTTON_PIN);
    gpio_init(ENTER_BUTTON_PIN);

    

    gpio_set_dir(BLUE_BUTTON_PIN, GPIO_IN);
    gpio_set_dir(BOOT_BUTTON_PIN, GPIO_IN);
    gpio_set_dir(RED_BUTTON_PIN, GPIO_IN);
    gpio_set_dir(ENTER_BUTTON_PIN, GPIO_IN);

    gpio_pull_up(BLUE_BUTTON_PIN);
    gpio_pull_up(BOOT_BUTTON_PIN);
    gpio_pull_up(RED_BUTTON_PIN);
    gpio_pull_up(ENTER_BUTTON_PIN);
    
    buzzer_init();

    gpio_init(INDICATOR_LED_PIN);
    gpio_set_dir(INDICATOR_LED_PIN, GPIO_OUT);
    gpio_put(INDICATOR_LED_PIN, 1); // Power-on blink: firmware is running
    sleep_ms(INDICATOR_BOOT_BLINK_MS);
    gpio_put(INDICATOR_LED_PIN, 0);

    numpad_init();

    // Hidden: hold 0 at power-on to start with the volume at its minimum (for testing).
    // Two extra indicator blinks confirm it.
    {
        const uint16_t zero_bit = numpad_key_bit('0');
        const uint16_t first = numpad_read_raw();
        sleep_ms(NUMPAD_DEBOUNCE_MS);
        const uint16_t second = numpad_read_raw();
        if ((first & second & zero_bit) != 0) {
            configured_beeper_volume_percent = BEEPER_VOLUME_MIN_PERCENT;
            numpad_held = second;     // So the held 0 doesn't count as a press once the loop starts
            numpad_raw_last = second;
            printf("0 held at power-on: volume set to %d%%\n", BEEPER_VOLUME_MIN_PERCENT);
            for (int blink = 0; blink < 2; blink++) {
                sleep_ms(INDICATOR_BOOT_BLINK_MS);
                gpio_put(INDICATOR_LED_PIN, 1);
                sleep_ms(INDICATOR_BOOT_BLINK_MS);
                gpio_put(INDICATOR_LED_PIN, 0);
            }
        }
    }

    adc_init();
    adc_gpio_init(THROTTLE_ADC_GPIO);
    adc_select_input(THROTTLE_ADC_CHANNEL);

    // Init i2c and configure it's GPIO pins
    // i2c_init(i2c_default, 400 * 1000);   // Standard i2c clock (400kHz)
    i2c_init(i2c_default, 1000 * 1000);     // Fast clock (1000 kHz), some SSD1306 devices may work up to 1100-1200 kHz
    gpio_set_function(PICO_DEFAULT_I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(PICO_DEFAULT_I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(PICO_DEFAULT_I2C_SDA_PIN);
    gpio_pull_up(PICO_DEFAULT_I2C_SCL_PIN);


    // Init display with SSD1306 driver IC
    // pico_oled display(OLED_SSD1306, DISPLAY_I2C_ADDR, DISPLAY_WIDTH, DISPLAY_HEIGHT);       

    display.oled_init();
    display.set_font(press_start_2p);
    display.fill(0);    // Clear display    
    display.set_cursor(0,0);

    const uint offset = pio_add_program(pio0, &ws2812_program);
    ws2812_program_init(pio0, 0, offset, WS2812_PIN, 800000, false);

    const uint32_t blue_team_color = hsv_to_grb(BLUE_TEAM_HUE_CONVERTED, BLUE_TEAM_HUE_SATURATION, 255);   // Blue team color.
    const uint32_t red_team_color = hsv_to_grb(RED_TEAM_HUE_CONVERTED, RED_TEAM_HUE_SATURATION, 255);      // Red team color.
    const uint32_t round_timer_color = hsv_to_grb(ROUND_TIMER_HUE_CONVERTED, ROUND_TIMER_HUE_SATURATION, 200); // Round timer LED.
    const uint32_t overtime_timer_color = hsv_to_grb(OVERTIME_TIMER_HUE_CONVERTED, OVERTIME_TIMER_HUE_SATURATION, 200); // Overtime timer LED.
    const uint32_t neutral_rope_color = 0u;                        // Dark rope when idle.

    const uint32_t initial_now_ms = to_ms_since_boot(get_absolute_time());
    const uint32_t round_start_duration_ms = ROUND_START_TIME * 1000u;

    // Buttons
    btn_gpio[BUTTON_BLUE] = BLUE_BUTTON_PIN;
    btn_gpio[BUTTON_RED] = RED_BUTTON_PIN;
    btn_gpio[BUTTON_ENTER] = ENTER_BUTTON_PIN;
    btn_gpio[BUTTON_BOOT] = BOOT_BUTTON_PIN;
    btn_init = get_absolute_time();
    bool btn_retrigger_enabled = false;
    for (uint8_t i = 0; i < NUM_BUTTONS; i++)
    {
        btn_lockouts[i] = btn_init;  // Initialize lockout timestamps with current time
        btn_state[i] = gpio_get(btn_gpio[i]);
        btn_held[i] = 0;
        btn_pressed[i] = 0;
        btn_active[i] = 0;
    }


    uint32_t last_update_ms = initial_now_ms;
    float phase = 0.0f;

    while (true) {
        /*
        Classic Koth Game Logic
        2 teams, Red and Blue.
        Each team accumulates time when their team's button is pressed
        Team wins when their time reaches win time.
        Round is over when round time has elapsed. Team with more time wins.
        Overtime mechanic: 5 second for losing team to start capping. Resets everytime they let go of button.

        LED rope logic.
        The rope is split into 2 halves. 
        The RED team is the far end of the strip (aka the top)
        The BLUE team is the LED 0 end of the strip (aka the bottom)
        When 1 team is accumulating points, their time gained is map from the center of the led bar to their team's end. They moving led pattern also is playing towards their end goal when they are capping.
        At end of round, the winning team colours will flash.
        */
        indicator_follows_beeper = !menu_active;
        // TALK & DEFUSE: the green LED is a bomb indicator and shows nothing else during the game
        indicator_override = !menu_active && active_mode == GameMode::TALK && talk.phase != TalkPhase::IDLE;
        const uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        indicator_override_on = talk_lamp_on(now_ms);
        update_indicator_extra(now_ms, menu_active);
        if (active_mode == GameMode::TALK) {
            update_buzzer(now_ms, talk_beep_countdown_ms(now_ms), 0);
        } else if (active_mode == GameMode::BOMB) {
            update_buzzer(now_ms, bomb_remaining_ms(now_ms), bomb.bomb_time_ms);
        } else if (active_mode == GameMode::SAFE) {
            update_buzzer(now_ms, safe_feedback_distance(), SAFE_DETECT_RANGE);
        } else if (active_mode == GameMode::COMBO) {
            combo_safe_distance = (combo_stage == ComboStage::SAFE && safe.phase == SafePhase::PICKING)
                ? safe_feedback_distance() : SAFE_DETECT_RANGE + 1;
            update_buzzer(now_ms, bomb_remaining_ms(now_ms), bomb.bomb_time_ms);
        } else {
            update_buzzer(now_ms, game.overtime_end_time_ms - now_ms, OVERTIME_MS);
        }
        buzzer_output(buzzer.on); // Apply volume / sound on-off changes straight away
        const uint32_t dt_ms = now_ms - last_update_ms;
        last_update_ms = now_ms;


        // Button Handling
        // Process button inputs
        btn_poll_time = get_absolute_time();    
        for (uint8_t i = 0; i < NUM_BUTTONS; i++)
        {
            btn_time_diff = absolute_time_diff_us(btn_lockouts[i], btn_poll_time);
            btn_new_state[i] = gpio_get(btn_gpio[i]);
            btn_active[i] = !btn_new_state[i]; // Active low buttons
            btn_pressed[i] = 0; // Clear button presses before detecting them 
            
            // If state changed and button isn't locked out
            if ((btn_new_state[i] != btn_state[i]) && btn_time_diff > BUTTON_LOCK_TIME_MS*1000)
            {
                // Indicate button was pressed
                if (!btn_new_state[i] && btn_state[i])
                    btn_pressed[i] = 1;
                
                btn_lockouts[i] = btn_poll_time;
                btn_time_diff = 0;  // Reset time difference since button was just pressed
            }
            btn_state[i] = btn_new_state[i];       
            
            // Check if button was held
            if (btn_state[i] == 0 && btn_time_diff > BUTTON_LONG_PRESS_MS*1000)
                btn_held[i] = 1;
            else
                btn_held[i] = 0;


            // Do retrigger instead of hold if enabled
            if (btn_retrigger_enabled && btn_state[i] == 0 && btn_time_diff > BUTTON_RETRIGGER_MS*1000)
            {
                btn_held[i] = 0;
                btn_pressed[i] = 1;
                btn_lockouts[i] = btn_poll_time;    // reset hold time
            }
        }

        numpad_scan();
        // Key flash: Enter, plus the numpad keys that do something here. In the menus that's * and #,
        // and the digits only on a number value (they type it); on the numpad test every key counts.
        uint16_t flash_keys = 0xFFFFu;
        if (menu_active && !numpad_test_active && !menu_number_setting(selected_menu_item())) {
            flash_keys = numpad_key_bit('*') | numpad_key_bit('#');
        }
        if (btn_pressed[BUTTON_ENTER] || (numpad_pressed & flash_keys)) {
            indicator_key_flash_until_ms = now_ms + INDICATOR_KEY_FLASH_MS;
        }

        const bool bomb_armed = (active_mode == GameMode::BOMB || active_mode == GameMode::COMBO) &&
                                bomb.phase == BombPhase::ARMED;

        // Only the Enter button confirms: numpad 0 is always just a digit
        const bool talk_playing = active_mode == GameMode::TALK && talk.phase == TalkPhase::PLAYING;

        // Button Handling
        
        // Hidden: holding Enter, * and # together also enters the bootloader
        const uint16_t bootloader_keys = numpad_key_bit('*') | numpad_key_bit('#');
        if (btn_pressed[BUTTON_BOOT] ||
            (btn_active[BUTTON_ENTER] && (numpad_held & bootloader_keys) == bootloader_keys)) {
            enter_bootloader();
        }

        // TALK & DEFUSE: Enter goes to the module (as 'E') while the bomb is live
        const bool talk_enter = !menu_active && talk_playing && btn_pressed[BUTTON_ENTER];

        // Enter is ignored while the bomb is armed: leaving to the menu would lose the bomb screen
        const bool talk_end_message = active_mode == GameMode::TALK && talk_showing_end_message(now_ms); // Can't skip it
        if (btn_pressed[BUTTON_ENTER] && !bomb_armed && !talk_playing && !talk_end_message) {
            if (!menu_active) {
                // Return to the menu the game was started from, with START GAME selected
                menu_active = true;
                current_menu_index = 0;
                btn_pressed[BUTTON_ENTER] = 0; // Clear the button press to avoid immediately selecting the menu item
            }
        }

        display.fill(0);    // Clear display    
        display.set_cursor(0,0);

        if (menu_active) {
            // Handle input first so the screen shows this loop's changes
            handle_menu();
            if (menu_active) {
                draw_menu();
            }
        }

        if (round_start_requested) {
            round_start_requested = false;
            bomb = BombGame{};
            safe = SafeGame{};
            start_new_koth_round(now_ms);
        }
        if (bomb_start_requested) {
            bomb_start_requested = false;
            game = KothGame{}; // Stop any KOTH game; its LEDs go dark while the bomb runs
            safe = SafeGame{};
            start_bomb_game();
        }
        if (safe_start_requested) {
            safe_start_requested = false;
            game = KothGame{};
            bomb = BombGame{};
            start_safe_game(now_ms);
        }
        if (combo_start_requested) {
            combo_start_requested = false;
            game = KothGame{};
            start_combo_game(now_ms);
        }
        if (talk_start_requested) {
            talk_start_requested = false;
            game = KothGame{};
            bomb = BombGame{};
            safe = SafeGame{};
            start_talk_game(now_ms);
        }

        update_koth_game(now_ms, dt_ms, btn_active[BUTTON_BLUE], btn_active[BUTTON_RED]);

        // Numpad keys go to the bomb only while its screen is showing
        const char numpad_key = menu_active ? 0 : numpad_get_key();
        if (active_mode == GameMode::BOMB) {
            update_bomb(now_ms, numpad_key);
        }
        if (!menu_active && active_mode == GameMode::SAFE) {
            update_safe(now_ms, numpad_key);
        }
        if (!menu_active && active_mode == GameMode::COMBO) {
            update_combo(now_ms, numpad_key);
        }
        if (!menu_active && active_mode == GameMode::TALK) {
            update_talk(now_ms, numpad_key != 0 ? numpad_key : (talk_enter ? 'E' : 0),
                        btn_active[BUTTON_ENTER] != 0);
        }
        if (!menu_active) {
            if (active_mode == GameMode::BOMB) {
                draw_bomb(now_ms);
            } else if (active_mode == GameMode::SAFE) {
                draw_safe(now_ms);
            } else if (active_mode == GameMode::TALK) {
                draw_talk(now_ms);
            } else if (active_mode == GameMode::COMBO) {
                if (combo_stage == ComboStage::SAFE) {
                    draw_safe(now_ms);
                } else {
                    draw_bomb(now_ms);
                }
            } else {
                draw_koth_debug(now_ms);
            }
        }

        // Read-only views of the game phase for rendering and sound
        const bool round_start_active = game.phase == GamePhase::COUNTDOWN;
        const bool round_active = game.phase == GamePhase::ROUND;
        const bool overtime_active = game.phase == GamePhase::OVERTIME;
        const bool game_over = game.phase == GamePhase::GAME_OVER;
        const bool blue_won = game.winner == Winner::BLUE;
        const bool red_won = game.winner == Winner::RED;
        const bool tie_game = game.winner == Winner::TIE;

        // Read the throttle ADC and use it to control the moving pattern speed.
        // This lets the rope animate faster or slower based on the live input signal.
        uint16_t raw = read_adc_averaged();
        float throttle_normalized = raw / 4095.0f;
        float pattern_speed = PATTERN_SPEED;

        
        // Map the ADC value to a usable speed range. Higher throttle means faster motion.
        // float pattern_speed = PATTERN_SPEED + (throttle_normalized * (PATTERN_SPEED_MAX - PATTERN_SPEED));
        // if (pattern_speed < PATTERN_SPEED_MIN) {
        //     pattern_speed = PATTERN_SPEED_MIN;
        // }
        // if (pattern_speed > PATTERN_SPEED_MAX) {
        //     pattern_speed = PATTERN_SPEED_MAX;
        // }

        // Advance the pattern by a fractional step so the rope can speed up or slow down.
        // This also keeps the pattern moving smoothly instead of stalling when the speed is < 1.
        phase += PATTERN_SPEED;
        if (phase >= PATTERN_PERIOD) {
            phase -= PATTERN_PERIOD;
        }

        // The rope renders the score state instead of the ADC test pattern.
        bool blue_capping = false;
        bool red_capping = false;
        if (round_active || overtime_active) {
            blue_capping = btn_active[BUTTON_BLUE] && !btn_active[BUTTON_RED];
            red_capping = btn_active[BUTTON_RED] && !btn_active[BUTTON_BLUE];
        }

        // This render uses a centered fill: the score grows from the middle toward each side.
        const int phase_index = (int) phase;
        if (menu_active && led_test_active) {
            render_led_test();
        } else if (!menu_active && (active_mode == GameMode::SAFE ||
                                    (active_mode == GameMode::COMBO && combo_stage == ComboStage::SAFE))) {
            render_safe_leds(now_ms);
        } else if (!menu_active && active_mode == GameMode::TALK) {
            render_talk_leds();
        } else {
            render_rope(blue_team_color,
                        red_team_color,
                        neutral_rope_color,
                        round_timer_color,
                        overtime_timer_color,
                        game.blue_time_ms,
                        game.red_time_ms,
                        game.win_time_ms,
                        blue_capping,
                        red_capping,
                        blue_won,
                        red_won,
                        round_start_active,
                        round_active,
                        tie_game,
                        overtime_active,
                        now_ms,
                        game.round_start_ms,
                        game.round_time_ms,
                        game.overtime_end_time_ms,
                        game.overtime_current_max_time_ms,
                        game.countdown_start_ms,
                        round_start_duration_ms,
                        phase_index);
        }
        

        // Play sounds based on gameplay state
        // Testing Round active = 1 hz beep
        // During overtime: Only play the capping sound if the non leading team is capping
        // For Blue Capping use DOUBLE_ONE_HZ beep pattern, for Red Capping use TRIPLE_ONE_HZ beep pattern
        static bool ear_test_playing = false;
        if (beeper_test_requested != BeeperTest::NONE) {
            ear_test_playing = beeper_test_requested == BeeperTest::EAR;
            buzzer_level_override = ear_test_playing ? ear_safe_level() : 0;
            printf("Test beep%s\n", ear_test_playing ? " (EAR VOL)" : "");
            beeper_test_requested = BeeperTest::NONE;
            play_beep_pattern_once(BeepPattern::TEST_BEEP, now_ms);
        }

        if (buzzer.pattern == BeepPattern::TEST_BEEP) {
            // Let the test beep finish
        } else if (ear_test_playing) {
            ear_test_playing = false;
            buzzer_level_override = 0; // The EAR VOL test beep is done
        } else if (active_mode == GameMode::BOMB) {
            update_bomb_sound(now_ms);
        } else if (active_mode == GameMode::SAFE) {
            update_safe_sound(now_ms, menu_active);
        } else if (active_mode == GameMode::COMBO) {
            update_combo_sound(now_ms, menu_active);
        } else if (active_mode == GameMode::TALK) {
            update_talk_sound(now_ms, menu_active);
        } else if((blue_capping && (!game.blue_leading && overtime_active))){
            start_beep_pattern(BeepPattern::DOUBLE_ONE_HZ,now_ms);
        } else if((red_capping && (!game.red_leading && overtime_active))){
            start_beep_pattern(BeepPattern::TRIPLE_ONE_HZ,now_ms);
        } else if (round_active && blue_capping) {
            start_beep_pattern(BeepPattern::DOUBLE_ONE_HZ,now_ms);
        } else if (round_active && red_capping) {
            start_beep_pattern(BeepPattern::TRIPLE_ONE_HZ,now_ms);
        }
        else if (overtime_active){
            start_beep_pattern(BeepPattern::OVERTIME,now_ms);
        } else if (game_over){ // Games over
            if (game.game_over_play_sound){
                play_beep_pattern_once(BeepPattern::GAME_OVER,now_ms);
                game.game_over_play_sound = false; // play sound once
            }
        } else if (round_start_active || buzzer.pattern == BeepPattern::START_GAME){
            if(game.game_start_play_sound){
                play_beep_pattern_once(BeepPattern::START_GAME,now_ms);
                game.game_start_play_sound = false;
            }
        } else {
            stop_buzzer();
        }
        
        
        const char *round_status = "done";
        if (round_active) {
            round_status = "live";
        } else if (tie_game) {
            round_status = "tie";
        }
        
        static uint32_t koth_status_last_ms = 0;
        if (DEBUG_KOTH_STATUS && active_mode == GameMode::KOTH && now_ms - koth_status_last_ms >= 1000u) {
            koth_status_last_ms = now_ms;
            printf("B:%lu R:%lu blue:%d red:%d boot:%d round:%s pattern_speed:%f\n",
                   (unsigned long) game.blue_time_ms,
                   (unsigned long) game.red_time_ms,
                   btn_active[BUTTON_BLUE],
                   btn_active[BUTTON_RED],
                   btn_state[BUTTON_BOOT],
                   round_status,
                   pattern_speed);
        }
        display.render();
        sleep_ms(10); // Need sleep to show leds
    }
    return 0;
}