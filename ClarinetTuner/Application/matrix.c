/**
 * @file matrix.c
 * @brief 3x4 bicolor LED matrix (3x 74HC595 shift registers on SPI2).
 * @author Dominic Diekmann, 2026 (based on the Lab 09 golf game by Philipp Schilk)
 */
#include "matrix.h"

#include "main.h"
#include "rtos_spi.h"

// ==== Public Functions =======================================================

/**
 * @brief Show a new pattern on the LED matrix.
 *
 * Must be called from a task (uses the RTOS-safe SPI2 interface).
 *
 * @param red 12-bit mask of the red LEDs, bit index = col + 4 * row
 * @param green 12-bit mask of the green LEDs, bit index = col + 4 * row
 * @return 0 if successful, non-zero otherwise
 */
int matrix_update(uint32_t red, uint32_t green) {
  // Construct 3 byte buffer for the three shift registers:
  uint8_t buf[] = {
      red >> 4,
      (red & 0xF) << 4 | (green >> 8),
      green & 0xff,
  };

  // Transmit. The RCK pin is used as "chip-select": it is pulled low during
  // the transfer and its rising edge at the end latches the new pattern.
  return rtos_spi2_transmit(MATRIX_RCK_GPIO_Port, MATRIX_RCK_Pin, buf, 3, 20);
}
