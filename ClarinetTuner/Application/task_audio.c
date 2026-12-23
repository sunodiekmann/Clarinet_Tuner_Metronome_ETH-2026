/**
 * @file task_audio.c
 * @brief FreeRTOS task acquiring microphone data (DFSDM1 + circular DMA) and
 *        running the pitch detection on it.
 * @author Dominic Diekmann, 2026 (DFSDM/CMSIS usage based on Lab 11 by Philipp Schilk)
 *
 * The DFSDM writes microphone samples into `mic_buffer` via DMA in circular mode.
 * Every time one half of the buffer is full (one "hop" of AUDIO_HOP_N samples),
 * the DMA interrupt notifies this task. The task converts the new hop to float and
 * appends it to the sliding analysis frame of AUDIO_FRAME_N samples, then estimates
 * the pitch of the frame. While waiting for the next hop, the CPU is free (idle).
 */
#include "task_audio.h"

#include <string.h>

#include "arm_math.h"
#include "main.h"
#include "pitch_fft.h"
#include "pitch_selftest.h"
#include "pitch_yin.h"
#include "rtos_logf.h"
#include "task_ui.h"
#include "tuner.h"

#include "FreeRTOS.h"
#include "task.h"

// ==== Settings ===============================================================

// Run the synthetic pitch self-test once at boot (takes ~25 s, the UI is blocked meanwhile):
#define TUNER_SELFTEST 0

// Benchmark mode: additionally run the baseline and the other algorithm on every frame,
// print one CSV line per hop and the cycle statistics every PROFILE_FRAMES frames:
#define TUNER_BENCHMARK 0
#define PROFILE_FRAMES  100

// Algorithm used by the tuner:
#define TUNER_ALGO_FFT 0 // A: FFT + Harmonic Product Spectrum.
#define TUNER_ALGO_YIN 1 // B: YIN.
#define TUNER_ALGO     TUNER_ALGO_FFT

// Voicing (is a note played?). The level alone can't decide: room rumble below 20 Hz
// can be louder than a quiet high note. The confidence of the algorithm decides,
// the level is only a floor (measured: background 500 ... 3200, notes down to ~1600):
#define RMS_MIN    1000.0f
#define CONF_MIN_A 60.0f // A: spectral peak-to-mean (background <= 40, tones ~490).
#define CONF_MIN_B 0.8f  // B: 1 - d'(tau), i.e. d' <= 0.2 (background <= 0.21, tones >= 0.95).

// ==== Static Variables/Definitions ===========================================

#define STACK_SIZE 1000
TaskHandle_t task_audio = 0;              // Task handle.
StaticTask_t task_audio_tcb = {0};        // Task tcb.
StackType_t task_audio_stack[STACK_SIZE]; // Task stack.

// Task notification bits, set by the DMA callbacks:
#define NOTIFY_HALF_FIRST  (0x1UL << 0) // First half of `mic_buffer` is ready.
#define NOTIFY_HALF_SECOND (0x1UL << 1) // Second half of `mic_buffer` is ready.
#define NOTIFY_ALL         (NOTIFY_HALF_FIRST | NOTIFY_HALF_SECOND)

// DMA target buffer: two halves of one hop each.
static int32_t mic_buffer[2 * AUDIO_HOP_N] = {0};

// Analysis frame: the newest AUDIO_FRAME_N samples as floats, oldest first.
static float frame[AUDIO_FRAME_N] = {0};

// Statistics:
static uint32_t hop_count = 0;     // Number of processed hops since start.
static uint32_t overrun_count = 0; // Number of hops that were lost because processing was too slow.

// Median filter over the voiced estimates of the selected algorithm:
static struct tuner_median median = {0};

// Was the previous frame voiced? (EVT_NO_NOTE is only sent when a note ends.)
static int was_voiced = 0;

// Cycle statistics of one algorithm (benchmark mode):
struct profile {
  uint32_t count;      // Number of measured frames.
  uint64_t sum_cycles; // Sum of the cycles of all measured frames.
  uint32_t max_cycles; // Largest number of cycles of one frame.
};

// ==== Interrupt Callbacks ====================================================

// DMA has filled the first half of `mic_buffer`:
void HAL_DFSDM_FilterRegConvHalfCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
  if (hdfsdm_filter == &hdfsdm1_filter0) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xTaskNotifyFromISR(task_audio, NOTIFY_HALF_FIRST, eSetBits, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
  }
}

// DMA has filled the second half of `mic_buffer` (and wraps around):
void HAL_DFSDM_FilterRegConvCpltCallback(DFSDM_Filter_HandleTypeDef *hdfsdm_filter) {
  if (hdfsdm_filter == &hdfsdm1_filter0) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xTaskNotifyFromISR(task_audio, NOTIFY_HALF_SECOND, eSetBits, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
  }
}

// ==== Acquisition ============================================================

/**
 * @brief Start streaming microphone data.
 *
 * @return 0 if successful, non-zero otherwise
 */
int audio_start(void) {
  // The audio task has a higher priority than the caller, so it is blocked now and
  // these variables can be reset safely:
  hop_count = 0;
  overrun_count = 0;
  tuner_median_reset(&median);
  was_voiced = 0;
  if (HAL_DFSDM_FilterRegularStart_DMA(&hdfsdm1_filter0, mic_buffer, 2 * AUDIO_HOP_N) != HAL_OK) {
    return 1;
  }
  return 0;
}

/**
 * @brief Stop streaming microphone data.
 *
 * @return 0 if successful, non-zero otherwise
 */
int audio_stop(void) {
  if (HAL_DFSDM_FilterRegularStop_DMA(&hdfsdm1_filter0) != HAL_OK) {
    return 1;
  }
  return 0;
}

// Shift the analysis frame by one hop and append the new hop as floats.
static void frame_push_hop(const int32_t *hop) {
  memmove(&frame[0], &frame[AUDIO_HOP_N], AUDIO_HOP_N * sizeof(float));
  for (uint32_t i = 0; i < AUDIO_HOP_N; i++) {
    // The 24-bit filter result is stored in bits 31:8 of the DFSDM data register:
    frame[AUDIO_HOP_N + i] = (float)(hop[i] >> 8);
  }
}

// ==== Processing =============================================================

// Level of the newest hop (standard deviation = RMS without DC):
static float hop_level(void) {
  float level;
  arm_std_f32(&frame[AUDIO_HOP_N], AUDIO_HOP_N, &level);
  return level;
}

#if TUNER_BENCHMARK

static struct profile prof_naive = {0};
static struct profile prof_a = {0};
static struct profile prof_b = {0};

// Run one pitch algorithm on the frame and measure its cycles (only the algorithm
// call is inside the DWT measurement):
static uint32_t run_timed(void (*estimate)(const float *, struct pitch_result *), struct pitch_result *res,
                          struct profile *prof) {
  uint32_t start = DWT->CYCCNT;
  estimate(frame, res);
  uint32_t cycles = DWT->CYCCNT - start;

  prof->count++;
  prof->sum_cycles += cycles;
  if (cycles > prof->max_cycles) prof->max_cycles = cycles;
  return cycles;
}

// Log mean and max of the cycle statistics and reset them:
static void profile_report(const char *name, struct profile *prof) {
  float mean = (float)prof->sum_cycles / (float)prof->count;
  LOGF_INF("PROFILE %-5s n=%lu mean %7.0f cyc (%6.3f ms) max %7lu cyc (%6.3f ms)\r\n", name,
           (unsigned long)prof->count, mean, mean * 1000.0f / AUDIO_SYSCLK_HZ, (unsigned long)prof->max_cycles,
           (float)prof->max_cycles * 1000.0f / AUDIO_SYSCLK_HZ);
  prof->count = 0;
  prof->sum_cycles = 0;
  prof->max_cycles = 0;
}

// Benchmark mode: run all algorithms on the same frame and log a CSV line.
// Silent frames are logged too, so that the voicing decision can be tuned offline.
// Returns the result of the algorithm selected by TUNER_ALGO.
static void estimate_pitch(float level, struct pitch_result *res) {
  struct pitch_result res_naive, res_a, res_b;

  uint32_t cycles_naive = run_timed(pitch_naive_estimate, &res_naive, &prof_naive);
  uint32_t cycles_a = run_timed(pitch_fft_estimate, &res_a, &prof_a);
  uint32_t cycles_b = run_timed(pitch_yin_estimate, &res_b, &prof_b);

  LOGF_INF("CSV,%lu,%.0f,%.2f,%.1f,%lu,%.2f,%.1f,%lu,%.2f,%.3f,%lu\r\n", (unsigned long)hop_count, level, res_naive.f0,
           res_naive.confidence, (unsigned long)cycles_naive, res_a.f0, res_a.confidence, (unsigned long)cycles_a,
           res_b.f0, res_b.confidence, (unsigned long)cycles_b);

  if (prof_a.count >= PROFILE_FRAMES) {
    profile_report("naive", &prof_naive);
    profile_report("A", &prof_a);
    profile_report("B", &prof_b);
  }

  *res = (TUNER_ALGO == TUNER_ALGO_FFT) ? res_a : res_b;
}

#else

// Normal mode: run only the selected algorithm.
static void estimate_pitch(float level, struct pitch_result *res) {
  UNUSED(level);
#if TUNER_ALGO == TUNER_ALGO_FFT
  pitch_fft_estimate(frame, res);
#else
  pitch_yin_estimate(frame, res);
#endif
}

#endif /* TUNER_BENCHMARK */

// Send an event to the UI (dropped if the queue is full, the next hop follows soon):
static void send_event(enum ui_event_type type, const struct pitch_result *pitch) {
  struct ui_event evt = {.type = type, .tick = xTaskGetTickCount()};
  if (pitch != 0) evt.pitch = *pitch;
  xQueueSend(queue_ui, &evt, 0);
}

// Analyse the current frame: pitch, voicing, smoothing. Called once per hop.
static void process_frame(void) {
  float level = hop_level();

  struct pitch_result res;
  estimate_pitch(level, &res);

  // Voicing: is a note played?
#if TUNER_ALGO == TUNER_ALGO_FFT
  int voiced = (level >= RMS_MIN && res.confidence >= CONF_MIN_A && res.f0 > 0.0f);
#else
  int voiced = (level >= RMS_MIN && res.confidence >= CONF_MIN_B && res.f0 > 0.0f);
#endif

  if (!voiced) {
    tuner_median_reset(&median);
    if (was_voiced) send_event(EVT_NO_NOTE, 0);
    was_voiced = 0;
    return;
  }

  // Smooth over the last estimates (removes single wrong frames, e.g. at note onsets):
  res.f0 = tuner_median_add(&median, res.f0);
  send_event(EVT_PITCH, &res);
  was_voiced = 1;
}

// ==== Entry Point ============================================================

static void task_audio_entry(void *args) {
  UNUSED(args);

  // Enable the DWT cycle counter (Lab 11):
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  if (pitch_fft_init() != 0) {
    LOGF_ERR("Failed to initialise the FFT!\r\n");
  }

#if TUNER_SELFTEST
  // The frame is not used yet, so it serves as scratch buffer:
  pitch_selftest_run(frame);
#endif

#if TUNER_BENCHMARK
  LOGF_INF("CSV,hop,level,naive_f0,naive_conf,naive_cyc,A_f0,A_conf,A_cyc,B_f0,B_conf,B_cyc\r\n");
#endif

  // The UI starts and stops the stream (audio_start/audio_stop).

  while (1) {
    uint32_t bits = 0;

    // Wait for the DMA to fill a half-buffer (blocks forever while the tuner is stopped):
    if (xTaskNotifyWait(0, NOTIFY_ALL, &bits, portMAX_DELAY) != pdTRUE) {
      continue;
    }

    // Both halves ready means we missed one:
    if ((bits & NOTIFY_ALL) == NOTIFY_ALL) {
      overrun_count++;
      LOGF_WRN("Overrun: processing took longer than one hop!\r\n");
    }

    // Append the half that was just filled:
    const int32_t *hop = (bits & NOTIFY_HALF_SECOND) ? &mic_buffer[AUDIO_HOP_N] : &mic_buffer[0];
    frame_push_hop(hop);
    hop_count++;

    // Skip the first two hops (filter settling, frame not yet full):
    if (hop_count <= 2) continue;

    process_frame();
  }
}

// ==== Setup ==================================================================

/**
 * @brief Initial setup for audio task.
 *
 * @return 0 if successful, non-zero otherwise
 */
int task_audio_setup(void) {
  task_audio = xTaskCreateStatic(task_audio_entry, // Function that implements the task.
                                 "audio",          // Text name for the task.
                                 STACK_SIZE,       // Number of indexes in the stack array.
                                 0,                // Parameter passed into the task.
                                 3,                // Priority at which the task is created.
                                 task_audio_stack, // Array to use as the task's stack.
                                 &task_audio_tcb); // Variable to hold the task's TCB.

  // Check for error:
  if (task_audio == 0) return 1;

  return 0;
}
