# Clarinet Tuner and Metronome

A tuner and metronome for the Bb clarinet on the STM32L476 (Nucleo board with the PBL shield).
Mini project for the course Embedded Systems 2026 at ETH Zurich.

The full description and all results are in the [report](report/report.pdf).

## Functions

- **Tuner:** detects the played note with the microphone and shows the deviation in cents on the LEDs,
  the LED matrix and the serial monitor. A4 = 442 Hz, adjustable from 438 to 446 Hz.
- **Metronome:** 40 to 248 BPM, set with the buttons or by tapping on the board (IMU).
- **Low power:** Stop 2 after 10 s without use, wakes up with a tap or a button.

| Button | Function |
|---|---|
| LEFT / RIGHT | Metronome / tuner |
| ENTER | Start and stop |
| UP / DOWN | Tempo or reference pitch |

LEFT cannot wake the board from Stop 2.

## Two pitch algorithms

| | A: FFT + Harmonic Product Spectrum | B: YIN |
|---|---|---|
| Mean error | 0.36 ct | 0.07 ct |
| Processing time per window | 6.61 ms | 17.46 ms |
| Calculated energy per hop | 349 µJ | 782 µJ |

A is used by default. `TUNER_ALGO` in `task_audio.c` selects the algorithm.

## Folders

- `ClarinetTuner/Application/`: the application code
- `ClarinetTuner/Core/`: CubeMX code
- `measurements/`: raw logs of the tests
- `tools/`: Python scripts for the analysis
- `report/`: the report

## Missing files

The project does **not compile as it is**. These files come from the course labs and are not published here,
because they have no public licence:

- `ClarinetTuner/Drivers/lsm6dsv16bx/` (IMU driver by Philipp Schilk)
- `ClarinetTuner/Application/rtos_spi.c/.h` and `rtos_logf.c/.h` (based on Lab 09 by Philipp Schilk)

Other libraries (STM32 HAL, CMSIS, FreeRTOS, Tonbandgerät) are under their own licences.
