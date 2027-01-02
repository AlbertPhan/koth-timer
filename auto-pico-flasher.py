"""
Auto Pico flasher for this repo (Windows).

Waits for a Pico in bootloader mode (the RPI-RP2 drive), copies build/koth-timer.uf2 onto it,
then waits for the next one. Leave it running to flash several boxes, or to reflash after each build:
the UF2 is read fresh every time, so a new `ninja -C build` is picked up automatically.

Run from anywhere:  python auto-pico-flasher.py      (Ctrl+C to stop)
"""
import importlib
import os
import shutil
import subprocess
import sys
import time

# Installs pywin32 on first run, then restarts this script
try:
    importlib.import_module('win32api')
except ImportError:
    subprocess.check_call([sys.executable, '-m', 'pip', 'install', 'pywin32'])
    subprocess.check_call([sys.executable] + sys.argv)
    sys.exit()

import win32api

REPO_DIR = os.path.dirname(os.path.abspath(__file__))
UF2_FILE = os.path.join(REPO_DIR, 'build', 'koth-timer.uf2')
VOLUME_NAME = 'RPI-RP2'


def find_pico_drive():
    """Returns the drive of a Pico in bootloader mode, or None."""
    for drive in win32api.GetLogicalDriveStrings().split('\000')[:-1]:
        try:
            if win32api.GetVolumeInformation(drive)[0] == VOLUME_NAME:
                return drive
        except Exception:
            pass  # Empty card readers, disconnected network drives, etc.
    return None


def wait_for(condition):
    while True:
        result = condition()
        if result:
            return result
        time.sleep(1)


def main():
    print(f"Flashing: {UF2_FILE}")
    while True:
        print(f"Waiting for a Pico ({VOLUME_NAME} drive)...")
        drive = wait_for(find_pico_drive)
        print(f"Found Pico at {drive}")

        if not os.path.isfile(UF2_FILE):
            print("No UF2 found: build first with  ninja -C build")
        else:
            built = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(os.path.getmtime(UF2_FILE)))
            try:
                shutil.copy(UF2_FILE, drive)
                print(f"Flashed at {time.strftime('%H:%M:%S')} (UF2 built {built})")
            except Exception as e:
                print(f"Failed to copy UF2: {e}")

        # The Pico reboots into the firmware and its drive disappears; wait for that before looking again
        wait_for(lambda: find_pico_drive() is None)


if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        print("\nStopped.")
