/**
 * @file metronome.c
 * @brief Metronome: beat engine on TIM4 and BPM display on the LED matrix.
 * @author Dominic Diekmann, 2026
 */
#include "metronome.h"

#include <math.h>

#include "main.h"
#include "matrix.h"
#include "task_audio.h"

// ==== Timer Settings =========================================================

// TIM4 tick rate. SYSCLK is locked to the LSE crystal and is 79.954 MHz, not 80 MHz
// (see task_audio.h). With the nominal 10 kHz every tempo would be 0.06 % slow.
#define TICK_HZ (AUDIO_SYSCLK_HZ / (float)(htim4.Init.Prescaler + 1))

// ==== Static Variables (shared with the TIM4 interrupt) ======================

static volatile uint32_t beat = 0;          // Position in the bar, 0 = downbeat.
static volatile uint32_t beats = 0;         // Beats since the start.
static volatile uint32_t elapsed_ticks = 0; // Length of all finished beats (TIM4 ticks).
static volatile uint32_t period_ticks = 0;  // Length of the current beat (TIM4 ticks).

// ==== Interrupt Callbacks ====================================================

// TIM4 update (counter overflow or UG event): a new beat starts.
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim) {
  if (htim->Instance != TIM4) return; // TIM2/TIM5 belong to the tracer.

  // The update has just copied the ARR preload into the active register, so ARR is
  // the length of the beat that starts now:
  elapsed_ticks += period_ticks;
  period_ticks = htim->Instance->ARR + 1;

  beat = (beat + 1) % BEATS_PER_BAR;
  beats++;
  if (beat == 0) {
    HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_SET);
  } else {
    HAL_GPIO_WritePin(LED2_GPIO_Port, LED2_Pin, GPIO_PIN_SET);
  }
}

// TIM4 channel 1 compare (FLASH_MS after the beat): end of the flash.
void HAL_TIM_OC_DelayElapsedCallback(TIM_HandleTypeDef *htim) {
  if (htim->Instance != TIM4 || htim->Channel != HAL_TIM_ACTIVE_CHANNEL_1) return;

  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED2_GPIO_Port, LED2_Pin, GPIO_PIN_RESET);
}

// ==== Beat Engine ============================================================

// Auto-reload value for a tempo (one beat = ARR + 1 ticks):
static uint32_t bpm_to_arr(uint32_t bpm) {
  return (uint32_t)lroundf(60.0f * TICK_HZ / (float)bpm) - 1;
}

/**
 * @brief Start the beat. The first downbeat flashes immediately.
 *
 * @param bpm tempo (BPM_MIN ... BPM_MAX).
 * @return 0 if successful, non-zero otherwise
 */
int metronome_start(uint32_t bpm) {
  __HAL_TIM_SET_AUTORELOAD(&htim4, bpm_to_arr(bpm));
  __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_1, (uint32_t)lroundf(FLASH_MS * TICK_HZ / 1000.0f));

  beat = BEATS_PER_BAR - 1; // The first update makes this the downbeat.
  beats = 0;
  elapsed_ticks = 0;
  period_ticks = 0;

  // Update event: resets the counter, loads ARR and sets the update flag. The pending
  // flag triggers the first beat as soon as the interrupt is enabled. A compare flag
  // left over from the last run would end the first flash at once, so clear it:
  __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_UPDATE | TIM_FLAG_CC1);
  if (HAL_TIM_GenerateEvent(&htim4, TIM_EVENTSOURCE_UPDATE) != HAL_OK) return 1;

  if (HAL_TIM_OC_Start_IT(&htim4, TIM_CHANNEL_1) != HAL_OK) return 1;
  if (HAL_TIM_Base_Start_IT(&htim4) != HAL_OK) return 1;
  return 0;
}

/**
 * @brief Stop the beat (both LEDs are left off).
 *
 * @return 0 if successful, non-zero otherwise
 */
int metronome_stop(void) {
  int err = 0;
  if (HAL_TIM_OC_Stop_IT(&htim4, TIM_CHANNEL_1) != HAL_OK) err = 1;
  if (HAL_TIM_Base_Stop_IT(&htim4) != HAL_OK) err = 1;

  // The interrupts are off now, so nothing switches an LED on again:
  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED2_GPIO_Port, LED2_Pin, GPIO_PIN_RESET);
  return err;
}

/**
 * @brief Change the tempo. While running, the new tempo starts with the next beat
 *        (auto-reload preload), so no beat is shortened or doubled.
 *
 * @param bpm tempo (BPM_MIN ... BPM_MAX).
 */
void metronome_set_bpm(uint32_t bpm) {
  __HAL_TIM_SET_AUTORELOAD(&htim4, bpm_to_arr(bpm));
}

/**
 * @brief Number of beats since the last start (including the first downbeat).
 */
uint32_t metronome_beats(void) { return beats; }

/**
 * @brief Time since the last start in seconds, measured by TIM4 (for the tempo check).
 */
float metronome_elapsed_s(void) {
  uint32_t ticks, cnt;
  do { // Read again if a beat started in between.
    ticks = elapsed_ticks;
    cnt = __HAL_TIM_GET_COUNTER(&htim4);
  } while (ticks != elapsed_ticks);
  return (float)(ticks + cnt) / TICK_HZ;
}

// ==== Display ================================================================

/**
 * @brief LED matrix mask showing a tempo: top row = number of 50s, middle row =
 *        number of 10s, bottom row = number of 2s (LEDs fill from the left).
 *
 * @param bpm tempo (even, BPM_MIN ... BPM_MAX).
 * @return 12-bit matrix mask
 */
uint32_t metronome_bpm_mask(uint32_t bpm) {
  uint32_t n50 = bpm / 50;
  uint32_t n10 = (bpm % 50) / 10;
  uint32_t n2 = (bpm % 10) / 2;

  // Row 2 = top, row 0 = bottom:
  return MATRIX_ROW_BITS(2, n50) | MATRIX_ROW_BITS(1, n10) | MATRIX_ROW_BITS(0, n2);
}
