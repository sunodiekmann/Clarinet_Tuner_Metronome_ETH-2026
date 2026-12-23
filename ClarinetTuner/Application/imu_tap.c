/**
 * @file imu_tap.c
 * @brief Single-tap detection with the LSM6DSV16BX (tap tempo, wake-up).
 * @author Dominic Diekmann, 2026 (IMU access based on Lab 09 by Philipp Schilk)
 *
 * Register settings follow the single-tap example for the LSM6DSV family (ST
 * application note): ODR 480 Hz, tap on Z only (board lying flat), double tap off so
 * every tap is reported at once, pulsed (not latched) interrupt on INT1.
 */
#include "imu_tap.h"

#include "lsm6dsv16bx.h"
#include "lsm6dsv16bx_reg_utils.h"
#include "lsm6dsv16bx_regs.h"
#include "main.h"
#include "rtos_spi.h"

// ==== Settings ===============================================================

// Tap threshold on Z, 1 LSB = full scale / 32 = 62.5 mg at +/- 2 g:
#define TAP_THS_Z 4 // 0.25 g (9 = 0.56 g needed a tap on the board itself)

// Maximum length of the acceleration peak: 0 = 4/ODR, else n * 8/ODR (2 -> 33 ms):
#define TAP_SHOCK 2

// Quiet time after a tap: 0 = 2/ODR, else n * 4/ODR (1 -> 8 ms). Also the INT1 pulse length:
#define TAP_QUIET 1

// ==== Static Variables =======================================================

static lsm6dsv16bx_err_t read_regs(uint8_t reg_adr, uint32_t n, uint8_t *buf);
static lsm6dsv16bx_err_t write_regs(uint8_t reg_adr, uint32_t n, const uint8_t *buf);

static struct lsm6dsv16bx_h h = {
    .write_regs = &write_regs,
    .read_regs = &read_regs,
};

// ==== Setup ==================================================================

/**
 * @brief Configure the IMU for single-tap detection on INT1.
 *
 * Must be called from a task (uses the RTOS-safe SPI2 interface).
 *
 * @return 0 if successful, non-zero otherwise
 */
int imu_tap_init(void) {
  struct lsm6dsv16bx_global_conf conf_global = {
      .disable_i2c_i3c = false,                             // Keep I2C/I3C interface.
      .spi_mode = LSM6DSV16BX_SIM_4WIRE,                    // SPI serial interface mode selection.
      .sdo_pu_en = false,                                   // Disable internal pull-up on SDO pin.
      .sda_pu_en = false,                                   // Disable internal pull-up on SDA pin.
      .tdm_wclk_pu_disable = true,                          // Disable internal pull-up on TDM WCLK pin.
      .tdm_out_pu_enable = false,                           // Disable internal pull-up on TDM OUT pin.
      .fifo_mode = LSM6DSV16BX_FIFO_MODE_BYPASS,            // FIFO not used (no samples are read).
      .fifo_wtm = 0,                                        // FIFO not used.
      .fifo_stop_on_wtm = false,                            // FIFO not used.
      .fifo_enable_odr_change = false,                      // Disable "ODR Changed" virtual sensor.
      .ts_en = false,                                       // Disable timestamp counter.
      .fifo_ts_batch_rate = LSM6DSV16BX_DEC_TS_BATCH_FALSE, // Timestamp fifo batching, not used.
  };

  // Init device, apply global config:
  if (lsm6dsv16bx_init(&h, &conf_global) != E_LSM6DSV16BX_SUCCESS) return 1;

  // Configure and start accelerometer (tap detection needs a high ODR):
  struct lsm6dsv16bx_xl_conf conf_xl = {
      .mode = LSM6DSV16BX_OP_MODE_XL_HIGH_PERF, // High-performance mode.
      .odr = LSM6DSV16BX_ODR_XL_480HZ,          // 480Hz sample rate.
      .fs_xl = LSM6DSV16BX_FS_XL_2G,            // +/- 2G scale.
      .hp_slope_xl_en = false,
      .lpf2_xl_en = false,
      .hp_lpf2_xl_bw = 0,
      .offset_enable = false,
      .offset_weight = LSM6DSV16BX_USR_OFF_W_2_NEG10,
      .offset_x = 0,
      .offset_y = 0,
      .offset_z = 0,
      .batch_rate = 0, // Not batched in FIFO.
  };
  if (lsm6dsv16bx_config_xl(&h, &conf_xl) != E_LSM6DSV16BX_SUCCESS) return 1;

  // Tap detection on Z, pulsed interrupt (no latch, so the ISR needs no SPI read):
  struct lsm6dsv16bx_reg_tap_cfg0 tap_cfg0 = {
      .lir = false,
      .tap_x_en = false,
      .tap_y_en = false,
      .tap_z_en = true,
  };
  struct lsm6dsv16bx_reg_tap_cfg1 tap_cfg1 = {
      .tap_ths_z = TAP_THS_Z,
      .tap_priority = 0,
  };
  struct lsm6dsv16bx_reg_tap_cfg2 tap_cfg2 = {0};     // Y threshold (Y disabled).
  struct lsm6dsv16bx_reg_tap_ths_6d tap_ths_6d = {0}; // X threshold (X disabled), 6D unused.
  struct lsm6dsv16bx_reg_tap_dur tap_dur = {
      .shock = TAP_SHOCK,
      .quiet = TAP_QUIET,
      .dur = 0, // Double-tap window (unused).
  };
  h.regs[LSM6DSV16BX_REG_TAP_CFG0] = LSM6DSV16BX_PACK(&tap_cfg0);
  h.regs[LSM6DSV16BX_REG_TAP_CFG1] = LSM6DSV16BX_PACK(&tap_cfg1);
  h.regs[LSM6DSV16BX_REG_TAP_CFG2] = LSM6DSV16BX_PACK(&tap_cfg2);
  h.regs[LSM6DSV16BX_REG_TAP_THS_6D] = LSM6DSV16BX_PACK(&tap_ths_6d);
  h.regs[LSM6DSV16BX_REG_TAP_DUR] = LSM6DSV16BX_PACK(&tap_dur);
  if (write_regs(LSM6DSV16BX_REG_TAP_CFG0, 5, &h.regs[LSM6DSV16BX_REG_TAP_CFG0]) != E_LSM6DSV16BX_SUCCESS) return 1;

  // Single tap only (with double tap enabled, every single tap is delayed):
  struct lsm6dsv16bx_reg_wake_up_ths wake_up_ths = {
      .wk_ths = 0,
      .usr_off_on_wu = false,
      .single_double_tap = false,
  };
  h.regs[LSM6DSV16BX_REG_WAKE_UP_THS] = LSM6DSV16BX_PACK(&wake_up_ths);
  if (write_regs(LSM6DSV16BX_REG_WAKE_UP_THS, 1, &h.regs[LSM6DSV16BX_REG_WAKE_UP_THS]) != E_LSM6DSV16BX_SUCCESS) {
    return 1;
  }

  // Route single tap to INT1:
  struct lsm6dsv16bx_reg_md1_cfg md1_cfg = {
      .int1_single_tap = true,
  };
  h.regs[LSM6DSV16BX_REG_MD1_CFG] = LSM6DSV16BX_PACK(&md1_cfg);
  if (write_regs(LSM6DSV16BX_REG_MD1_CFG, 1, &h.regs[LSM6DSV16BX_REG_MD1_CFG]) != E_LSM6DSV16BX_SUCCESS) return 1;

  // Enable the basic interrupts (tap, free-fall, wake-up, 6D):
  struct lsm6dsv16bx_reg_func_en func_en = LSM6DSV16BX_UNPACK_FUNC_EN(h.regs[LSM6DSV16BX_REG_FUNC_EN]);
  func_en.interrupts_enable = true;
  h.regs[LSM6DSV16BX_REG_FUNC_EN] = LSM6DSV16BX_PACK(&func_en);
  if (write_regs(LSM6DSV16BX_REG_FUNC_EN, 1, &h.regs[LSM6DSV16BX_REG_FUNC_EN]) != E_LSM6DSV16BX_SUCCESS) return 1;

  return 0;
}

// ==== SPI Access (Lab 09) ====================================================

static lsm6dsv16bx_err_t read_regs(uint8_t reg_adr, uint32_t n, uint8_t *buf) {
  reg_adr |= 0x80;
  if (rtos_spi2_transmit_receive(IMU_CS_GPIO_Port, IMU_CS_Pin, &reg_adr, 1, buf, n, 10) != 0) {
    return E_LSM6DSV16BX_COM_ERR;
  }
  return E_LSM6DSV16BX_SUCCESS;
}

static lsm6dsv16bx_err_t write_regs(uint8_t reg_adr, uint32_t n, const uint8_t *buf) {
  for (uint8_t i = 0; i < n; i++) {
    uint8_t tx[2] = {(reg_adr + i), buf[i]};
    if (rtos_spi2_transmit(IMU_CS_GPIO_Port, IMU_CS_Pin, tx, 2, 10) != 0) {
      return E_LSM6DSV16BX_COM_ERR;
    }
  }
  return E_LSM6DSV16BX_SUCCESS;
}
