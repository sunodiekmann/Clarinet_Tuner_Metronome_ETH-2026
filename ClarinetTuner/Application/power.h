/**
 * @file power.h
 * @brief Low-power modes: Sleep in the RTOS idle task, Stop 2 when the device is idle.
 * @author Dominic Diekmann, 2026 (based on Lab 10)
 *
 * Sleep: whenever no task is ready, the idle hook stops the CPU until the next
 * interrupt (RTOS tick, DMA, TIM4, buttons). All peripherals keep running.
 *
 * Stop 2: all clocks except LSE/LSI stop, SRAM and registers are kept. Only EXTI lines
 * wake the MCU: buttons UP, DOWN, RIGHT, ENTER and the IMU tap interrupt (the IMU is
 * an external chip and keeps detecting taps). LEFT (TIM3 input capture) cannot wake it.
 */
#ifndef POWER_H_
#define POWER_H_

/**
 * @brief Enter Stop 2 and return after the wake-up (system clock restored).
 *
 * Must be called from a task. The caller must stop the microphone and the metronome
 * and clear the LED matrix and LEDs first. The interrupt that woke the MCU has already
 * run when this function returns.
 */
void power_enter_stop2(void);

#endif /* POWER_H_ */
