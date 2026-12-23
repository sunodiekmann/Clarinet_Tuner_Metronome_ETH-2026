/**
 * @file pitch_yin.c
 * @brief Pitch detection in the time domain: YIN (algorithm B).
 * @author Dominic Diekmann, 2026
 *
 * YIN (de Cheveigne & Kawahara, 2002) searches the lag tau after which the signal
 * repeats itself best:
 *
 *   d(tau)  = sum_{j=0}^{W-1} (x[j] - x[j+tau])^2               difference function
 *   d'(tau) = d(tau) * tau / sum_{i=1}^{tau} d(i),  d'(0) = 1    cumulative mean normalisation
 *
 * The period is the *first* lag where d'(tau) dips below a fixed threshold (then
 * walked down to the bottom of the dip). Taking the first dip instead of the global
 * minimum avoids octave-too-low errors: a period of the fundamental always comes
 * before its multiples. Unlike a spectrum based method, YIN does not need the
 * fundamental to be present in the spectrum.
 *
 * Uses the shared scratch buffer `pitch_scratch` (YIN_FAST only).
 */
#include "pitch_yin.h"

#include <stdint.h>

#include "arm_math.h"
#include "task_audio.h"

// ==== Static Variables/Definitions ===========================================

// Smallest lag in the search range (fs / PITCH_F_MAX = 8.2):
#define TAU_MIN ((uint32_t)(AUDIO_FS_HZ / PITCH_F_MAX))

// Largest lag in the search range (one less than YIN_TAU_MAX, for the interpolation):
#define TAU_HIGH (YIN_TAU_MAX - 1)

// Number of samples used: the window plus the largest lag:
#define YIN_N (YIN_W + YIN_TAU_MAX)

// Difference function d(tau) and its normalised version d'(tau):
static float d[YIN_TAU_MAX + 1];
static float d_norm[YIN_TAU_MAX + 1];

// ==== Difference Function ====================================================

#if YIN_FAST

// Expanding the square gives
//
//   d(tau) = sum x[j]^2 + sum x[j+tau]^2 - 2 sum x[j] x[j+tau] = e(0) + e(tau) - 2 r(tau)
//
// The energy e(tau) of the shifted window changes by one sample per lag, and the
// autocorrelation r(tau) is one CMSIS dot product per lag. The mean is removed first:
// with a large DC offset the three terms would be huge and their difference inaccurate.
static void difference_function(const float *x) {
  // Mean-free copy in the shared scratch buffer:
  float *y = pitch_scratch;
  float mean;
  arm_mean_f32(x, YIN_N, &mean);
  arm_offset_f32(x, -mean, y, YIN_N);

  float e0;
  arm_power_f32(y, YIN_W, &e0); // Sum of squares of the unshifted window.
  float e_tau = e0;

  for (uint32_t tau = 1; tau <= YIN_TAU_MAX; tau++) {
    // Shift the window by one sample: add the new sample, remove the old one.
    e_tau += y[tau + YIN_W - 1] * y[tau + YIN_W - 1] - y[tau - 1] * y[tau - 1];

    float r;
    arm_dot_prod_f32(y, &y[tau], YIN_W, &r);

    float value = e0 + e_tau - 2.0f * r;
    d[tau] = (value > 0.0f) ? value : 0.0f; // Rounding can make it slightly negative.
  }
}

#else

// Direct form: W * YIN_TAU_MAX squared differences. A DC offset cancels in
// x[j] - x[j+tau], so no mean removal is needed.
static void difference_function(const float *x) {
  for (uint32_t tau = 1; tau <= YIN_TAU_MAX; tau++) {
    float sum = 0.0f;
    for (uint32_t j = 0; j < YIN_W; j++) {
      float diff = x[j] - x[j + tau];
      sum += diff * diff;
    }
    d[tau] = sum;
  }
}

#endif /* YIN_FAST */

// ==== Algorithm B: YIN =======================================================

/**
 * @brief Algorithm B: estimate the pitch with YIN (difference function, cumulative
 *        mean normalisation, absolute threshold, parabolic interpolation).
 *
 * @param frame AUDIO_FRAME_N samples (not modified). Only the newest
 *              YIN_W + YIN_TAU_MAX samples are used.
 * @param res result. The confidence is 1 - d'(tau) at the chosen lag (1 = perfectly periodic).
 */
void pitch_yin_estimate(const float *frame, struct pitch_result *res) {
  // Use the newest samples of the frame:
  difference_function(&frame[AUDIO_FRAME_N - YIN_N]);

  // Cumulative mean normalisation:
  d_norm[0] = 1.0f;
  float running_sum = 0.0f;
  for (uint32_t tau = 1; tau <= YIN_TAU_MAX; tau++) {
    running_sum += d[tau];
    d_norm[tau] = (running_sum > 0.0f) ? d[tau] * (float)tau / running_sum : 1.0f;
  }

  // Absolute threshold: first lag below the threshold ...
  uint32_t tau = TAU_MIN;
  while (tau < TAU_HIGH && d_norm[tau] >= YIN_THRESHOLD) {
    tau++;
  }

  if (d_norm[tau] < YIN_THRESHOLD) {
    // ... then walk down to the bottom of that dip:
    while (tau < TAU_HIGH && d_norm[tau + 1] < d_norm[tau]) {
      tau++;
    }
  } else {
    // No dip below the threshold: use the global minimum (low confidence).
    tau = TAU_MIN;
    for (uint32_t t = TAU_MIN + 1; t <= TAU_HIGH; t++) {
      if (d_norm[t] < d_norm[tau]) tau = t;
    }
  }

  // Parabolic interpolation around the minimum (sub-sample period). Done on the raw
  // d(tau) as in the YIN paper: the normalisation of d'(tau) depends on tau and
  // skews the parabola, which matters for short periods (high notes).
  float a = d[tau - 1];
  float b = d[tau];
  float c = d[tau + 1];
  float denom = a - 2.0f * b + c;
  float delta = 0.0f;
  if (denom > 0.0f) { // Only a minimum (parabola open upwards) can be interpolated.
    delta = 0.5f * (a - c) / denom;
    if (delta > 1.0f) delta = 1.0f; // d and d' minima can differ by a sample.
    if (delta < -1.0f) delta = -1.0f;
  }

  res->f0 = AUDIO_FS_HZ / ((float)tau + delta);
  res->confidence = 1.0f - d_norm[tau];
}
