/**
 * @file imu_tap.h
 * @brief Single-tap detection with the LSM6DSV16BX (tap tempo, wake-up).
 * @author Dominic Diekmann, 2026 (IMU access based on Lab 09 by Philipp Schilk)
 *
 * The IMU detects taps by itself and pulses INT1 (PA12, EXTI12) for each one, so the
 * MCU does not have to read any samples. The EXTI callback in task_ui.c turns the
 * pulse into an EVT_TAP.
 */
#ifndef IMU_TAP_H_
#define IMU_TAP_H_

/**
 * @brief Configure the IMU for single-tap detection on INT1.
 *
 * Must be called from a task (uses the RTOS-safe SPI2 interface).
 *
 * @return 0 if successful, non-zero otherwise
 */
int imu_tap_init(void);

#endif /* IMU_TAP_H_ */
