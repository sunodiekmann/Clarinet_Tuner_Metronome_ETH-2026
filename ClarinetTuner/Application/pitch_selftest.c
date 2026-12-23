/**
 * @file pitch_selftest.c
 * @brief On-target test of the pitch algorithms with synthetic tones.
 * @author Dominic Diekmann, 2026
 *
 * The test tones have a known f0, so the error of every algorithm can be computed
 * exactly and repeatably (unlike with a microphone). Three spectra are tested:
 *  - sine:    only the fundamental,
 *  - odd:     clarinet-like, odd harmonics, the 3rd louder than the fundamental,
 *  - missing: harmonics 2-5 only (the fundamental is missing).
 */
#include "pitch_selftest.h"

#include <math.h>
#include <stdio.h>

#include "arm_math.h"
#include "main.h"
#include "pitch_fft.h"
#include "pitch_yin.h"
#include "rtos_logf.h"
#include "task_audio.h"

// ==== Static Variables/Definitions ===========================================

#define TONE_AMPLITUDE  10000.0f // Similar to a loud note at the microphone.
#define NOISE_AMPLITUDE 100.0f   // White noise, 40 dB below the tone.
#define GROSS_ERROR_CT  50.0f    // Larger errors mean a wrong note.

// Test frequencies (tone generator list, covers the clarinet range):
static const float test_f0[] = {147.5f, 221.0f, 442.0f, 468.3f, 884.0f, 1402.0f, 1873.0f};
#define NUM_F0 (sizeof(test_f0) / sizeof(test_f0[0]))

// Amplitudes of the harmonics 1 ... 5 of each test spectrum:
#define NUM_HARMONICS 5
static const float test_spectra[][NUM_HARMONICS] = {
    {1.0f, 0.0f, 0.0f, 0.0f, 0.0f}, // sine
    {1.0f, 0.1f, 1.5f, 0.1f, 0.8f}, // odd
    {0.0f, 1.0f, 1.0f, 1.0f, 1.0f}, // missing
};
static const char *test_names[] = {"sine", "odd", "missing"};
#define NUM_SPECTRA (sizeof(test_spectra) / sizeof(test_spectra[0]))

// Algorithms under test:
struct algorithm {
  const char *name;
  void (*estimate)(const float *frame, struct pitch_result *res);
};
static const struct algorithm algorithms[] = {
    {"naive", pitch_naive_estimate},
    {"A", pitch_fft_estimate},
    {"B", pitch_yin_estimate},
};
#define NUM_ALGORITHMS (sizeof(algorithms) / sizeof(algorithms[0]))

// Simple pseudo random number generator (xorshift32), so every run is identical:
static uint32_t rng_state = 0x12345678;

// ==== Helpers ================================================================

// Uniform pseudo random number in [-1, 1):
static float noise(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return (float)rng_state / 2147483648.0f - 1.0f;
}

// Generate a tone with fundamental f0 and the given harmonic amplitudes:
static void make_tone(float *x, float f0, const float *amplitudes) {
  for (uint32_t n = 0; n < AUDIO_FRAME_N; n++) {
    x[n] = NOISE_AMPLITUDE * noise();
  }

  for (uint32_t h = 1; h <= NUM_HARMONICS; h++) {
    float f = (float)h * f0;
    if (amplitudes[h - 1] == 0.0f || f >= AUDIO_FS_HZ / 2.0f) continue; // No aliasing.

    for (uint32_t n = 0; n < AUDIO_FRAME_N; n++) {
      // Phase in periods, computed in double: in float, f * n / fs (up to ~2000 periods)
      // would lose too much precision.
      double periods = (double)f * (double)n / (double)AUDIO_FS_HZ;
      float phase = (float)(periods - floor(periods));
      x[n] += TONE_AMPLITUDE * amplitudes[h - 1] * arm_sin_f32(2.0f * PI * phase);
    }
  }
}

// Error of an estimate in cents (+-9999 if nothing was found):
static float error_cents(float f_est, float f_true) {
  if (f_est <= 0.0f) return -9999.0f;
  return 1200.0f * log2f(f_est / f_true);
}

// ==== Test ===================================================================

/**
 * @brief Generate test tones with known f0, run all pitch algorithms on them and
 *        log the errors in cents and the cycle counts. Needs the DWT cycle counter.
 *
 * @param scratch buffer of AUDIO_FRAME_N floats used for the test signal.
 */
void pitch_selftest_run(float *scratch) {
  LOGF_INF("==== Pitch self-test (synthetic tones) ====\r\n");
  LOGF_INF("spectrum  f0 [Hz] | per algorithm: f0 [Hz], error [ct], cycles\r\n");

  for (uint32_t s = 0; s < NUM_SPECTRA; s++) {
    // Statistics per algorithm: gross errors (wrong note) separately from the fine accuracy.
    float sum_abs[NUM_ALGORITHMS] = {0};
    uint32_t gross[NUM_ALGORITHMS] = {0};

    for (uint32_t i = 0; i < NUM_F0; i++) {
      make_tone(scratch, test_f0[i], test_spectra[s]);

      // One line per tone, one column per algorithm:
      char line[200];
      int len = snprintf(line, sizeof(line), "%-8s %7.2f", test_names[s], test_f0[i]);

      for (uint32_t k = 0; k < NUM_ALGORITHMS; k++) {
        struct pitch_result res;
        uint32_t start = DWT->CYCCNT;
        algorithms[k].estimate(scratch, &res);
        uint32_t cycles = DWT->CYCCNT - start;

        float err = error_cents(res.f0, test_f0[i]);
        if (fabsf(err) > GROSS_ERROR_CT) {
          gross[k]++;
        } else {
          sum_abs[k] += fabsf(err);
        }

        len += snprintf(&line[len], sizeof(line) - len, " | %-5s %7.2f %+7.1f %7lu", algorithms[k].name, res.f0, err,
                        (unsigned long)cycles);
      }
      LOGF_INF("%s\r\n", line);
    }

    // Mean absolute error of the correct notes, number of wrong notes:
    for (uint32_t k = 0; k < NUM_ALGORITHMS; k++) {
      float mean = (gross[k] < NUM_F0) ? sum_abs[k] / (float)(NUM_F0 - gross[k]) : 0.0f;
      LOGF_INF("%-8s summary %-5s: mean |err| %5.2f ct, %lu of %lu wrong\r\n", test_names[s], algorithms[k].name, mean,
               (unsigned long)gross[k], (unsigned long)NUM_F0);
    }
  }

  LOGF_INF("==== Self-test done ====\r\n");
}
