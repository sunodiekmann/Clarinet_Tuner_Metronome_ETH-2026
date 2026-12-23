/**
 * @file matrix.h
 * @brief 3x4 bicolor LED matrix (3x 74HC595 shift registers on SPI2).
 * @author Dominic Diekmann, 2026 (based on the Lab 09 golf game by Philipp Schilk)
 */
#ifndef MATRIX_H_
#define MATRIX_H_

#include <stdint.h>

#define MATRIX_COLS 4
#define MATRIX_ROWS 3

// Bit of the LED in column `_col_` and row `_row_` inside a red/green mask:
#define MATRIX_BIT(_col_, _row_) (0x1UL << ((_col_) + MATRIX_COLS * (_row_)))

// Mask with the first `_n_` LEDs (from the left) of row `_row_` set:
#define MATRIX_ROW_BITS(_row_, _n_) (((0x1UL << (_n_)) - 1) << (MATRIX_COLS * (_row_)))

// Mask with all LEDs of column `_col_` set:
#define MATRIX_COL_BITS(_col_) (MATRIX_BIT(_col_, 0) | MATRIX_BIT(_col_, 1) | MATRIX_BIT(_col_, 2))

/**
 * @brief Show a new pattern on the LED matrix.
 *
 * Must be called from a task (uses the RTOS-safe SPI2 interface).
 *
 * @param red 12-bit mask of the red LEDs, bit index = col + 4 * row
 * @param green 12-bit mask of the green LEDs, bit index = col + 4 * row
 * @return 0 if successful, non-zero otherwise
 */
int matrix_update(uint32_t red, uint32_t green);

#endif /* MATRIX_H_ */
