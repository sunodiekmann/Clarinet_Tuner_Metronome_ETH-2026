/**
 * @file task_ui.c
 * @brief FreeRTOS task running the user interface (modes, buttons, matrix, LEDs, serial).
 * @author Dominic Diekmann, 2026 (structure based on Lab 09 by Philipp Schilk)
 *
 * All UI state belongs to this task. Buttons, the IMU tap interrupt and the audio
 * task send events through `queue_ui`; this task reacts to them and draws the matrix.
 * In tuner mode a software timer (Lab 08) blinks the LEDs: LED1 = too low, LED2 = too
 * high, closer = faster, both steady = in tune. While the metronome runs, its TIM4
 * interrupt owns the LEDs (see metronome.c). While nothing runs, one LED shows the
 * mode: LED1 = metronome, LED2 = tuner.
 */

#include "task_ui.h"

#include <math.h>
#include <stdio.h>

#include "imu_tap.h"
#include "main.h"
#include "matrix.h"
#include "metronome.h"
#include "power.h"
#include "rtos_logf.h"
#include "task_audio.h"
#include "tuner.h"

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include "timers.h"

// ==== Settings ===============================================================

#define BTN_DEBOUNCE_MS   150   // Edges of the same button closer than this are contact bounce.
#define BTN_REPEAT_DLY_MS 500   // UP/DOWN held this long start to repeat ...
#define BTN_REPEAT_MS     100   // ... one step every BTN_REPEAT_MS.
#define BTN_HELD_POLL_MS  20    // Queue timeout while UP/DOWN is held.
#define TUNER_AUTOSTOP_MS 10000 // A running tuner stops after this long without a note.
#define IDLE_STOP2_MS     10000 // Stop 2 after this long without any event (nothing running).
#define TUNER_PRINT_MS    1000  // Period of the serial tuner output.
#define REF_DISPLAY_MS    1500  // How long the matrix shows a changed reference A4.
#define UI_POLL_MS        100   // Queue timeout while something time based is pending.
#define BLINK_TICK_MS     20    // Period of the LED blink timer.
#define TAP_MIN           4     // Taps (3 intervals) needed for a tempo ...
#define TAP_MAX           8     // ... averaged over up to this many taps.
#define TAP_TIMEOUT_MS    2000  // A longer gap between taps starts a new sequence.
#define TAP_TOLERANCE     0.25f // An interval this far from the mean starts a new sequence.

// ==== Static Variables =======================================================

#define STACK_SIZE 1000
TaskHandle_t task_ui = 0;              // Task handle.
StaticTask_t task_ui_tcb = {0};        // Task tcb.
StackType_t task_ui_stack[STACK_SIZE]; // Task stack.

#define UI_QUEUE_LEN 16
QueueHandle_t queue_ui = 0;                                       // Queue handle.
StaticQueue_t queue_ui_buf = {0};                                 // Queue control buffer.
uint8_t queue_ui_storage[UI_QUEUE_LEN * sizeof(struct ui_event)]; // Queue data buffer.

TimerHandle_t tim_blink = 0;       // Timer handle (tuner LED blinking).
StaticTimer_t tim_blink_buf = {0}; // Timer buffer.

// Tick of the last accepted edge per event type (written only from ISRs):
static volatile TickType_t last_event_tick[EVT_TAP + 1] = {0};

// LED state, written by the UI task and read by the blink timer callback. All LED
// writes go through apply_leds(), so a timer callback that still runs after the timer
// was stopped writes the same state again instead of overwriting it:
enum led_state {
  LEDS_OFF,           // Tuner running without a note, metronome running (or sleeping).
  LEDS_METRO_STOPPED, // LED1 steady: metronome mode, stopped.
  LEDS_TUNER_STOPPED, // LED2 steady: tuner mode, stopped.
  LEDS_FLAT,          // LED1 blinks: too low.
  LEDS_SHARP,         // LED2 blinks: too high.
  LEDS_IN_TUNE,       // Both LEDs steady on.
};
static volatile enum led_state led_state = LEDS_METRO_STOPPED;
static volatile float blink_hz = 0.0f; // Blink frequency of LEDS_FLAT / LEDS_SHARP.
static float blink_phase = 0.0f;       // 0 ... 1 = one blink period (only used by the timer).

// UI state (only used by this task):
enum ui_mode { MODE_METRONOME, MODE_TUNER };
static enum ui_mode mode = MODE_METRONOME;
static uint32_t bpm = BPM_DEFAULT;     // Metronome tempo.
static int metro_running = 0;          // Beat running.
static float a4_ref = A4_REF_DEFAULT;  // Tuner reference.
static int tuner_running = 0;          // Microphone on.
static int note_valid = 0;             // A note is detected right now.
static float note_f0 = 0.0f;           // Its smoothed frequency in Hz.
static struct tuner_note note = {0};   // Its note and deviation.
static TickType_t last_note_tick = 0;  // For the auto-stop.
static TickType_t last_print_tick = 0; // For the serial output.
static int ref_display = 0;            // The matrix shows the reference A4 ...
static TickType_t ref_display_end = 0; // ... until this tick.
static int held_direction = 0;          // UP (+1) or DOWN (-1) held down, 0 = none.
static TickType_t next_repeat_tick = 0; // Next auto-repeat step of the held button.
static TickType_t last_activity_tick = 0; // Last event (button, tap, note), for Stop 2.
static TickType_t tap_ticks[TAP_MAX] = {0};   // Taps of the sequence, oldest first ...
static uint32_t tap_n = 0;                    // ... number of valid entries.

// Pattern currently shown on the matrix (only changes are sent over SPI):
static uint32_t shown_red = 0xFFFFFFFF;
static uint32_t shown_green = 0xFFFFFFFF;

// ==== Interrupt Callbacks ====================================================

// Push a button/tap event to the UI queue (debounced). Must only be called from an ISR.
static void send_event_from_isr(enum ui_event_type type) {
  if (queue_ui == 0) return; // Not set up yet.

  TickType_t now = xTaskGetTickCountFromISR();
  if ((now - last_event_tick[type]) < pdMS_TO_TICKS(BTN_DEBOUNCE_MS)) {
    return; // Bounce: ignore.
  }
  last_event_tick[type] = now;

  struct ui_event evt = {.type = type, .tick = now};
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  xQueueSendFromISR(queue_ui, &evt, &xHigherPriorityTaskWoken); // Drop the event if the queue is full.
  portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// Buttons UP, DOWN, RIGHT, ENTER and the IMU tap interrupt (EXTI):
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin) {
  switch (GPIO_Pin) {
    case BTN_UP_Pin:
      send_event_from_isr(EVT_BTN_UP);
      break;
    case BTN_DOWN_Pin:
      send_event_from_isr(EVT_BTN_DOWN);
      break;
    case BTN_R_Pin:
      send_event_from_isr(EVT_BTN_RIGHT);
      break;
    case BTN_ENTER_Pin:
      send_event_from_isr(EVT_BTN_ENTER);
      break;
    case IMU_INT1_Pin:
      send_event_from_isr(EVT_TAP);
      break;
    default:
      break;
  }
}

// Button LEFT (TIM3 CH3 input capture, falling edge). LEFT shares EXTI line 0
// with ENTER, so it is read through the timer instead (see Lab 06).
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim) {
  if (htim == &htim3 && htim->Channel == HAL_TIM_ACTIVE_CHANNEL_3) {
    send_event_from_isr(EVT_BTN_LEFT);
  }
}

// ==== LEDs ===================================================================

// Write the LEDs for the current `led_state`. `blink` is the current blink phase
// (only used by LEDS_FLAT and LEDS_SHARP).
static void apply_leds(GPIO_PinState blink) {
  GPIO_PinState led1 = GPIO_PIN_RESET;
  GPIO_PinState led2 = GPIO_PIN_RESET;

  switch (led_state) {
    case LEDS_METRO_STOPPED:
      led1 = GPIO_PIN_SET;
      break;
    case LEDS_TUNER_STOPPED:
      led2 = GPIO_PIN_SET;
      break;
    case LEDS_FLAT:
      led1 = blink;
      break;
    case LEDS_SHARP:
      led2 = blink;
      break;
    case LEDS_IN_TUNE:
      led1 = GPIO_PIN_SET;
      led2 = GPIO_PIN_SET;
      break;
    default:
      break;
  }

  HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, led1);
  HAL_GPIO_WritePin(LED2_GPIO_Port, LED2_Pin, led2);
}

// Set a steady LED state (from the UI task):
static void set_leds(enum led_state state) {
  led_state = state;
  apply_leds(GPIO_PIN_SET);
}

// Called every BLINK_TICK_MS by the timer daemon task. A phase accumulator instead
// of changing the timer period: the blink frequency can change with every hop
// (8 times per second) without restarting the timer, so slow blinks still work.
static void tim_blink_cb(TimerHandle_t timer) {
  UNUSED(timer);

  blink_phase += blink_hz * (BLINK_TICK_MS / 1000.0f);
  if (blink_phase >= 1.0f) blink_phase -= 1.0f;
  apply_leds((blink_phase < 0.5f) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

// ==== Display ================================================================

static void print_banner(void) {
  printf("\r\n\r\n=== Clarinet Tuner & Metronome ===\r\n");
  printf("LEFT: metronome | RIGHT: tuner | ENTER: start/stop | UP/DOWN: BPM or A4 | tap: tap tempo / wake\r\n");
  printf("Note: LEFT cannot wake the board from sleep.\r\n\r\n");
}

// Show a pattern on the matrix (only if it changed):
static void show(uint32_t red, uint32_t green) {
  if (red == shown_red && green == shown_green) return;
  if (matrix_update(red, green) != 0) {
    LOGF_ERR("Matrix update failed!\r\n");
    return;
  }
  shown_red = red;
  shown_green = green;
}

// Draw the matrix for the current state.
static void draw(void) {
  if (mode == MODE_METRONOME) {
    uint32_t mask = metronome_bpm_mask(bpm);
    if (metro_running) {
      show(0, mask); // Green = running.
    } else {
      show(mask, 0); // Red = stopped.
    }
    return;
  }

  // Tuner, reference just changed: middle row green = 442 Hz. Each Hz above adds a
  // green LED in the top row, each Hz below a red LED in the bottom row.
  if (ref_display) {
    int32_t offset = (int32_t)lroundf(a4_ref - A4_REF_DEFAULT);
    uint32_t green = MATRIX_ROW_BITS(1, MATRIX_COLS);
    uint32_t red = 0;
    if (offset > 0) {
      green |= MATRIX_ROW_BITS(2, (uint32_t)offset);
    } else if (offset < 0) {
      red = MATRIX_ROW_BITS(0, (uint32_t)(-offset));
    }
    show(red, green);
    return;
  }

  // Tuner stopped or no note: dark.
  if (!tuner_running || !note_valid) {
    show(0, 0);
    return;
  }

  // Tuner needle: left = flat, right = sharp, both middle columns in green = in tune.
  float cents = note.cents;
  if (fabsf(cents) <= IN_TUNE_CENTS) {
    show(0, MATRIX_COL_BITS(1) | MATRIX_COL_BITS(2));
  } else if (cents < -25.0f) {
    show(MATRIX_COL_BITS(0), 0);
  } else if (cents < 0.0f) {
    show(MATRIX_COL_BITS(1), 0);
  } else if (cents <= 25.0f) {
    show(MATRIX_COL_BITS(2), 0);
  } else {
    show(MATRIX_COL_BITS(3), 0);
  }
}

// One serial line with the current tuner reading:
static void print_tuner(void) {
  if (!note_valid) {
    LOGF_INF("[TUNER] -- no note --\r\n");
    return;
  }

  // ASCII needle: -50 ... +50 cents in steps of 10, '|' = target, '*' = reading.
  char needle[] = "[-----|-----]";
  int pos = 6 + (int)lroundf(note.cents / 10.0f);
  if (pos < 1) pos = 1;
  if (pos > 11) pos = 11;
  needle[pos] = '*';

  const char *verdict = (fabsf(note.cents) <= IN_TUNE_CENTS) ? "IN TUNE" : (note.cents < 0.0f) ? "LOW" : "HIGH";

  char written[6], concert[6];
  snprintf(written, sizeof(written), "%s%ld", tuner_note_name(note.written), (long)tuner_note_octave(note.written));
  snprintf(concert, sizeof(concert), "%s%ld", tuner_note_name(note.concert), (long)tuner_note_octave(note.concert));

  LOGF_INF("[TUNER] A4=%.0f | Bb-clar: written %-3s (concert %-3s) | %6.1f Hz | %+3.0f ct  %s  %s\r\n", a4_ref, written,
           concert, note_f0, note.cents, needle, verdict);
}

// ==== Metronome Control ======================================================

static void metro_start(void) {
  set_leds(LEDS_OFF); // From now on the TIM4 interrupt owns the LEDs.
  if (metronome_start(bpm) != 0) {
    LOGF_ERR("[METRO] Failed to start TIM4!\r\n");
    metronome_stop();
    set_leds(LEDS_METRO_STOPPED);
    return;
  }
  metro_running = 1;
  LOGF_INF("[METRO] start (%lu BPM)\r\n", (unsigned long)bpm);
}

static void metro_stop(const char *reason) {
  if (!metro_running) return;
  if (metronome_stop() != 0) {
    LOGF_ERR("[METRO] Failed to stop TIM4!\r\n");
  }
  metro_running = 0;
  set_leds(LEDS_METRO_STOPPED);

  // Beats and timer time for the tempo check (beat n starts at (n - 1) * 60 / BPM):
  LOGF_INF("[METRO] stop (%s) after %lu beats, %.3f s\r\n", reason, (unsigned long)metronome_beats(),
           metronome_elapsed_s());
}

// Tap tempo: from the TAP_MIN-th tap on, every tap sets the tempo from the mean
// interval of the whole sequence (the last TAP_MAX taps), so the tempo gets steadier
// with every tap. A tap far off the mean (tempo change, missed tap) starts a new
// sequence with the last two taps. A running metronome keeps running.
static void handle_tap(TickType_t tick) {
  if (mode != MODE_METRONOME) return;

  // A long pause starts a new sequence:
  if (tap_n > 0 && (tick - tap_ticks[tap_n - 1]) > pdMS_TO_TICKS(TAP_TIMEOUT_MS)) {
    tap_n = 0;
  }

  // An interval far off the mean so far starts a new sequence with it:
  if (tap_n >= 2) {
    float mean = (float)(tap_ticks[tap_n - 1] - tap_ticks[0]) / (float)(tap_n - 1);
    float interval = (float)(tick - tap_ticks[tap_n - 1]);
    if (fabsf(interval - mean) > TAP_TOLERANCE * mean) {
      tap_ticks[0] = tap_ticks[tap_n - 1];
      tap_n = 1;
    }
  }

  // Keep the last TAP_MAX taps:
  if (tap_n == TAP_MAX) {
    for (uint32_t i = 1; i < TAP_MAX; i++) {
      tap_ticks[i - 1] = tap_ticks[i];
    }
    tap_n--;
  }
  tap_ticks[tap_n++] = tick;

  if (tap_n < TAP_MIN) {
    LOGF_INF("[METRO] tap %lu/%d\r\n", (unsigned long)tap_n, TAP_MIN);
    return;
  }

  // Tempo from the mean interval, rounded to the nearest even BPM:
  float mean_ms = (float)(tap_ticks[tap_n - 1] - tap_ticks[0]) * portTICK_PERIOD_MS / (float)(tap_n - 1);
  float exact_bpm = 60000.0f / mean_ms;
  int32_t new_bpm = BPM_STEP * (int32_t)lroundf(exact_bpm / BPM_STEP);
  if (new_bpm < BPM_MIN) new_bpm = BPM_MIN;
  if (new_bpm > BPM_MAX) new_bpm = BPM_MAX;

  bpm = (uint32_t)new_bpm;
  if (metro_running) {
    metronome_set_bpm(bpm); // Takes effect with the next beat.
  }
  LOGF_INF("[METRO] tap tempo: %lu BPM (%.1f, %lu taps, last interval %lu ms)\r\n", (unsigned long)bpm, exact_bpm,
           (unsigned long)tap_n, (unsigned long)(tap_ticks[tap_n - 1] - tap_ticks[tap_n - 2]));
}

// ==== Tuner Control ==========================================================

static void tuner_start(void) {
  if (audio_start() != 0) {
    LOGF_ERR("[TUNER] Failed to start the microphone!\r\n");
    return;
  }
  tuner_running = 1;
  note_valid = 0;
  set_leds(LEDS_OFF);
  last_note_tick = xTaskGetTickCount();
  last_print_tick = last_note_tick;
  if (xTimerStart(tim_blink, 0) != pdPASS) {
    LOGF_ERR("[TUNER] Failed to start the blink timer!\r\n");
  }
  LOGF_INF("[TUNER] start (A4 = %.0f Hz)\r\n", a4_ref);
}

static void tuner_stop(const char *reason) {
  if (!tuner_running) return;
  if (audio_stop() != 0) {
    LOGF_ERR("[TUNER] Failed to stop the microphone!\r\n");
  }
  tuner_running = 0;
  note_valid = 0;

  // Mode LED (a callback still running before the timer stops writes the same):
  set_leds(LEDS_TUNER_STOPPED);
  if (xTimerStop(tim_blink, 0) != pdPASS) {
    LOGF_ERR("[TUNER] Failed to stop the blink timer!\r\n");
  }
  LOGF_INF("[TUNER] stop (%s)\r\n", reason);
}

// Show the current reading on the LEDs:
static void update_leds(void) {
  if (!note_valid) {
    led_state = LEDS_OFF;
    return;
  }
  float hz = tuner_blink_hz(note.cents);
  blink_hz = hz;
  led_state = (hz == 0.0f) ? LEDS_IN_TUNE : (note.cents < 0.0f) ? LEDS_FLAT : LEDS_SHARP;
}

// ==== Event Handling =========================================================

// UP (+1) or DOWN (-1): tempo in metronome mode, reference in tuner mode.
static void change_value(int direction) {
  if (mode == MODE_METRONOME) {
    int32_t new_bpm = (int32_t)bpm + direction * BPM_STEP;
    if (new_bpm < BPM_MIN || new_bpm > BPM_MAX) return;
    bpm = (uint32_t)new_bpm;
    if (metro_running) {
      metronome_set_bpm(bpm); // Takes effect with the next beat.
    }
    LOGF_INF("[METRO] %lu BPM\r\n", (unsigned long)bpm);
    return;
  }

  float new_ref = a4_ref + (float)direction;
  if (new_ref < A4_REF_MIN || new_ref > A4_REF_MAX) return;
  a4_ref = new_ref;
  ref_display = 1;
  ref_display_end = xTaskGetTickCount() + pdMS_TO_TICKS(REF_DISPLAY_MS);
  if (note_valid) {
    tuner_freq_to_note(note_f0, a4_ref, &note);
    update_leds();
  }
  LOGF_INF("[TUNER] A4 = %.0f Hz\r\n", a4_ref);
}

// UP (+1) or DOWN (-1) was pressed: watch it for auto-repeat while it stays down.
static void start_repeat(int direction, TickType_t press_tick) {
  held_direction = direction;
  next_repeat_tick = press_tick + pdMS_TO_TICKS(BTN_REPEAT_DLY_MS);
}

// Called by the task loop while UP or DOWN is held (buttons are active low):
static void check_repeat(TickType_t now) {
  GPIO_PinState level = (held_direction > 0) ? HAL_GPIO_ReadPin(BTN_UP_GPIO_Port, BTN_UP_Pin)
                                             : HAL_GPIO_ReadPin(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin);
  if (level != GPIO_PIN_RESET) {
    held_direction = 0; // Released.
  } else if ((int32_t)(now - next_repeat_tick) >= 0) {
    change_value(held_direction);
    next_repeat_tick = now + pdMS_TO_TICKS(BTN_REPEAT_MS);
    last_activity_tick = now;
  }
}

static void handle_event(const struct ui_event *evt) {
  switch (evt->type) {
    case EVT_BTN_LEFT:
      if (mode != MODE_METRONOME) {
        tuner_stop("mode change");
        mode = MODE_METRONOME;
        ref_display = 0;
        set_leds(LEDS_METRO_STOPPED);
        LOGF_INF("[METRO] %lu BPM (stopped)\r\n", (unsigned long)bpm);
      }
      break;

    case EVT_BTN_RIGHT:
      if (mode != MODE_TUNER) {
        metro_stop("mode change");
        mode = MODE_TUNER;
        set_leds(LEDS_TUNER_STOPPED);
        LOGF_INF("[TUNER] A4 = %.0f Hz, ENTER to start\r\n", a4_ref);
      }
      break;

    case EVT_BTN_ENTER:
      if (mode == MODE_TUNER) {
        if (tuner_running) {
          tuner_stop("ENTER");
        } else {
          tuner_start();
        }
      } else {
        if (metro_running) {
          metro_stop("ENTER");
        } else {
          metro_start();
        }
      }
      break;

    case EVT_BTN_UP:
      change_value(+1);
      start_repeat(+1, evt->tick);
      break;

    case EVT_BTN_DOWN:
      change_value(-1);
      start_repeat(-1, evt->tick);
      break;

    case EVT_TAP:
      handle_tap(evt->tick);
      break;

    case EVT_PITCH:
      if (!tuner_running) break; // Late result after a stop.
      note_valid = 1;
      note_f0 = evt->pitch.f0;
      tuner_freq_to_note(note_f0, a4_ref, &note);
      last_note_tick = evt->tick;
      update_leds();
      break;

    case EVT_NO_NOTE:
      if (!tuner_running) break; // Late result after a stop.
      note_valid = 0;
      update_leds();
      break;

    default:
      break;
  }
}

// ==== Stop 2 =================================================================

// Nothing runs and nothing happened for IDLE_STOP2_MS: enter Stop 2 until a button or
// a tap wakes the board. The event that woke it is dropped (it only wakes).
static void deep_sleep(void) {
  LOGF_INF("[POWER] Stop 2 (wake: tap, UP, DOWN, RIGHT, ENTER)\r\n");
  show(0, 0); // The shift registers would keep showing the pattern.
  set_leds(LEDS_OFF);

  power_enter_stop2(); // Returns after the wake-up.

  // Tell what woke us, then drop it:
  struct ui_event evt;
  const char *source = "?";
  if (xQueuePeek(queue_ui, &evt, 0) == pdTRUE) {
    source = (evt.type == EVT_TAP) ? "tap" : "button";
  }
  xQueueReset(queue_ui);

  tap_n = 0;
  held_direction = 0;
  last_activity_tick = xTaskGetTickCount();
  set_leds((mode == MODE_METRONOME) ? LEDS_METRO_STOPPED : LEDS_TUNER_STOPPED);
  LOGF_INF("[POWER] awake (%s)\r\n", source);
}

// ==== Entry Point ============================================================

static void task_ui_entry(void *args) {
  UNUSED(args);

  // Inform tonbandgeraet that the RTOS has started running:
  tband_freertos_scheduler_started();

  print_banner();
  LOGF_INF("[METRO] %lu BPM (stopped)\r\n", (unsigned long)bpm);
  set_leds(LEDS_METRO_STOPPED);

  // Tap detection (tap tempo). Without it, everything else still works:
  if (imu_tap_init() != 0) {
    LOGF_ERR("IMU tap detection setup failed!\r\n");
  }

  last_activity_tick = xTaskGetTickCount();

  // Start the input capture for button LEFT:
  if (HAL_TIM_IC_Start_IT(&htim3, TIM_CHANNEL_3) != HAL_OK) {
    LOGF_ERR("Failed to start TIM3 input capture!\r\n");
  }

  while (1) {
    draw();

    // Wait for the next event. Poll while a timeout (held button, auto-stop, serial
    // output, reference display) is pending. When idle, wait until Stop 2 is due. While
    // the metronome runs, wait until something happens:
    TickType_t timeout = portMAX_DELAY;
    if (held_direction != 0) {
      timeout = pdMS_TO_TICKS(BTN_HELD_POLL_MS);
    } else if (tuner_running || ref_display) {
      timeout = pdMS_TO_TICKS(UI_POLL_MS);
    } else if (!metro_running) {
      TickType_t idle = xTaskGetTickCount() - last_activity_tick;
      timeout = (idle < pdMS_TO_TICKS(IDLE_STOP2_MS)) ? pdMS_TO_TICKS(IDLE_STOP2_MS) - idle : 0;
    }
    struct ui_event evt;
    if (xQueueReceive(queue_ui, &evt, timeout) == pdTRUE) {
      last_activity_tick = xTaskGetTickCount();
      handle_event(&evt);
    }

    // Timeouts:
    TickType_t now = xTaskGetTickCount();
    if (held_direction != 0) {
      check_repeat(now);
    }
    if (ref_display && (int32_t)(now - ref_display_end) >= 0) {
      ref_display = 0;
    }
    if (tuner_running) {
      if (now - last_note_tick >= pdMS_TO_TICKS(TUNER_AUTOSTOP_MS)) {
        tuner_stop("10 s without a note");
      } else if (now - last_print_tick >= pdMS_TO_TICKS(TUNER_PRINT_MS)) {
        last_print_tick = now;
        print_tuner();
      }
    }
    if (!metro_running && !tuner_running && held_direction == 0 && !ref_display &&
        now - last_activity_tick >= pdMS_TO_TICKS(IDLE_STOP2_MS)) {
      deep_sleep();
    }
  }
}

// ==== Setup ==================================================================

/**
 * @brief Initial setup for the user interface task.
 *
 * @return 0 if successful, non-zero otherwise
 */
int task_ui_setup(void) {
  task_ui = xTaskCreateStatic(task_ui_entry, // Function that implements the task.
                              "ui",          // Text name for the task.
                              STACK_SIZE,    // Number of indexes in the stack array.
                              0,             // Parameter passed into the task.
                              2,             // Priority at which the task is created.
                              task_ui_stack, // Array to use as the task's stack.
                              &task_ui_tcb); // Variable to hold the task's TCB.

  // Check for error:
  if (task_ui == 0) return 1;

  queue_ui = xQueueCreateStatic(UI_QUEUE_LEN,            // Queue length in items.
                                sizeof(struct ui_event), // Size of each queue item.
                                queue_ui_storage,        // Queue data storage.
                                &queue_ui_buf);          // Queue control buffer.
  // Check for error:
  if (queue_ui == 0) return 1;

  tband_freertos_queue_name(queue_ui, "queue_ui");

  // LED blink timer for the tuner (started with the tuner):
  tim_blink = xTimerCreateStatic("tim_blink",                  // Timer name.
                                 pdMS_TO_TICKS(BLINK_TICK_MS), // Timer period (in ticks).
                                 pdTRUE,                       // Timer auto-reload.
                                 0,                            // Timer ID.
                                 &tim_blink_cb,                // Timer callback.
                                 &tim_blink_buf);              // Variable to hold timer's buffer.
  // Check for error:
  if (tim_blink == 0) return 1;

  return 0;
}
