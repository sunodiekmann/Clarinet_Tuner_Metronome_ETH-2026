/**
 * @file metronome.h
 * @brief Metronome: beat engine on TIM4 and BPM display on the LED matrix.
 * @author Dominic Diekmann, 2026
 *
 * TIM4 counts at SYSCLK / 8000 (~10 kHz). The update interrupt starts a beat (LED1 on
 * the downbeat, LED2 on beats 2-4), the channel 1 compare interrupt ends the flash.
 * The interrupt (priority 2) is above the RTOS and uses no RTOS API, so the beat has
 * no jitter from tasks. While the metronome runs, the TIM4 interrupt owns the LEDs.
 */
#ifndef METRONOME_H_
#define METRONOME_H_

#include <stdint.h>

// Tempo range in beats per minute (the matrix can show even values 40 ... 248):
#define BPM_MIN     40
#define BPM_MAX     248
#define BPM_STEP    2
#define BPM_DEFAULT 120

#define BEATS_PER_BAR 4  // LED1 flashes on beat 1, LED2 on the others.
#define FLASH_MS      80 // How long an LED flashes per beat.

/**
 * @brief Start the beat. The first downbeat flashes immediately.
 *
 * @param bpm tempo (BPM_MIN ... BPM_MAX).
 * @return 0 if successful, non-zero otherwise
 */
int metronome_start(uint32_t bpm);

/**
 * @brief Stop the beat (both LEDs are left off).
 *
 * @return 0 if successful, non-zero otherwise
 */
int metronome_stop(void);

/**
 * @brief Change the tempo. While running, the new tempo starts with the next beat
 *        (auto-reload preload), so no beat is shortened or doubled.
 *
 * @param bpm tempo (BPM_MIN ... BPM_MAX).
 */
void metronome_set_bpm(uint32_t bpm);

/**
 * @brief Number of beats since the last start (including the first downbeat).
 */
uint32_t metronome_beats(void);

/**
 * @brief Time since the last start in seconds, measured by TIM4 (for the tempo check).
 */
float metronome_elapsed_s(void);

/**
 * @brief LED matrix mask showing a tempo: top row = number of 50s, middle row =
 *        number of 10s, bottom row = number of 2s (LEDs fill from the left).
 *
 * @param bpm tempo (even, BPM_MIN ... BPM_MAX).
 * @return 12-bit matrix mask
 */
uint32_t metronome_bpm_mask(uint32_t bpm);

#endif /* METRONOME_H_ */
