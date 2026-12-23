/**
 * @file application.c
 * @brief Clarinet Tuner & Metronome: application entry point.
 * @author Dominic Diekmann, 2026 (structure based on Lab 09 by Philipp Schilk)
 */

#include "application.h"

#include "main.h"
#include "rtos_logf.h"
#include "rtos_spi.h"
#include "task_audio.h"
#include "task_ui.h"

#include "FreeRTOS.h"
#include "task.h"

// ==== Entry Point ============================================================

/**
 * @brief Application Entry Point.
 *
 * Initializes all RTOS resources & starts the scheduler. If this is done successfully,
 * it never returns and hands control to FreeRTOS. If initialization fails, it returns
 * an error code.
 */
int app_main(void) {

#ifdef DEBUG
  // Keep the debugger connected in Sleep and Stop 2 (Debug builds only: the clocks keep
  // running in Stop 2, so the current is higher):
  HAL_DBGMCU_EnableDBGSleepMode();
  HAL_DBGMCU_EnableDBGStopMode();
#endif

  // Start tracer acquisition:
  tband_gather_system_metadata();
  if (tband_trigger_snapshot() != 0) return 1;

  // Setup shared SPI2 (IMU + LED matrix):
  if (rtos_spi2_setup() != 0) return 1;

  // Setup logging over UART2:
  if (rtos_logf_init() != 0) return 1;

  // Create user interface task:
  if (task_ui_setup() != 0) return 1;

  // Create audio acquisition task:
  if (task_audio_setup() != 0) return 1;

  // Start the FreeRTOS scheduler to allow tasks to run:
  vTaskStartScheduler(); // never returns
  return 0;
}
