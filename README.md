[Deutsch](README.de.md)

# Balancing Ball

A tilt-controlled game for the M5Stack StopWatch C152 and its 466 × 466 AMOLED display. Guide the striped ball along the leather-covered beam to the target burned into the leather.

## Controls

| Action | Input |
| --- | --- |
| Dismiss the splash screen | Blue, Yellow, or tap |
| Start or restart a timed run | Blue |
| Change levels | Swipe left or right |
| Open High Scores | Yellow during play |
| Close High Scores | Blue |
| Open Settings | Yellow from High Scores |
| Return to the game from Settings | Yellow or Blue |

The 15 levels progress from straight beams and curves to sharp turns, a maze that fills most of the display, and bridges with multiple crossings. High Scores keeps the five fastest times for each level with the date, time, and difficulty. Opening a menu pauses the current run.

Choose **English** or **Deutsch** in Settings. English is the default. The StopWatch saves the language, beam difficulty, and bird attention. Beam difficulty controls the depth of the shallow groove and takes effect on the next run.

### Bird attention

The bird flies in levels 11 through 15. It approaches according to how far the ball has rolled and turns away when the ball speeds up.

| Setting | The bird approaches |
| --- | --- |
| 1 (default) | When the ball is stationary |
| 2 | Below one ball radius in two seconds. It turns away at one radius per second. |
| 3 | Below one ball diameter per second |
| 4 | Below two ball diameters per second |
| 5 | Below three ball diameters per second |

## Build and flash

Run these commands from the project directory in an activated ESP-IDF 6.1.1 PowerShell. Substitute your StopWatch's serial port if it differs from COM5.

```powershell
idf.py build
idf.py -p COM5 flash
```

To enter download mode, connect the StopWatch over USB and hold the red power button until the green LED flashes. If the StopWatch stays in download mode after flashing, briefly press the red button to start it.

The RX8130 clock uses the firmware's local build time on first boot when it needs initialization. To sync it with the computer or check its status, run the following in a Python environment with PySerial.

```powershell
python tools/stopwatch.py --port COM5 time
python tools/stopwatch.py --port COM5 status
```

- `python tools/stopwatch.py --port COM5 capture screen.png` saves the current display with Pillow.
- `python tools/assets.py` rebuilds the packed display assets with Pillow and NumPy. It generates `assets/font.bin` from the included Noto Sans Regular and Bold fonts under the [SIL Open Font License 1.1](LICENSES/NotoSans-OFL-1.1.txt). The build copies the license text next to the firmware for redistribution.
- `python tools/sounds.py --preview build/sounds` rebuilds the three sound assets and writes WAV previews.

## Hardware and artwork

The board code and license notices come from the local StopWatch effects project. The implementation uses the [M5Stack StopWatch documentation](https://docs.m5stack.com/en/core/StopWatch), [M5GFX](https://github.com/m5stack/M5GFX), the [Bosch BMI270 SensorAPI](https://github.com/boschsensortec/BMI270_SensorAPI), the [Espressif ES8311 reference driver](https://github.com/espressif/esp-bsp/tree/master/components/es8311), and the [Epson RX8130 application manual](https://download.epsondevice.com/td/pdf/app/RX8130CE_en.pdf).

The [splash artwork](assets/startbild.png) was created with ImageGen. The firmware draws the instructions and version number over the artwork. The original prompt is in the [German README](README.de.md#startbild).
