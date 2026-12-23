/**
 * @file pitch_fft.c
 * @brief Pitch detection in the frequency domain: FFT + Harmonic Product Spectrum
 *        (algorithm A) and the naive loudest-bin method of Lab 11 (baseline).
 * @author Dominic Diekmann, 2026 (CMSIS-DSP FFT usage based on Lab 11 by Philipp Schilk)
 *
 * A clarinet has strong odd and weak even harmonics, and through the MEMS microphone
 * the 3rd harmonic is often louder than the fundamental. The loudest FFT bin is then
 * an octave + fifth too high. The Harmonic Product Spectrum multiplies the spectrum
 * with itself compressed by 2, 3, ...:
 *
 *   HPS[k] = |X[k]| * |X[2k]| * |X[3k]|
 *
 * At the true fundamental all factors are harmonics of the note. At 3 * f0 the
 * factors are the 3rd, 6th (even, weak) and 9th harmonic, so the product collapses.
 */
#include "pitch_fft.h"

#include "arm_math.h"
#include "task_audio.h"

// ==== Static Variables/Definitions ===========================================

#define FFT_N  AUDIO_FRAME_N               // FFT length.
#define BIN_HZ (AUDIO_FS_HZ / (float)FFT_N) // Frequency resolution, ~4.01 Hz per bin.

static arm_rfft_fast_instance_f32 rfft; // CMSIS real FFT instance.

// Search range in bins (set in pitch_fft_init):
static uint32_t k_min = 0;
static uint32_t k_max = 0;

// Highest bin used by the HPS (HPS_HARMONICS * k_max):
static uint32_t k_top = 0;

// Large buffers that only the CPU uses are placed in SRAM2 (see linker script),
// because SRAM1 is too small for all audio buffers:
static float hann[FFT_N] __attribute__((section(".ram2")));    // Hann window table.
static float fft_out[FFT_N] __attribute__((section(".ram2"))); // FFT output: N/2 complex values.

// Scratch buffer shared by all pitch algorithms (see pitch.h). Here: the windowed
// input; the RFFT destroys its input, so afterwards it holds the N/2 magnitudes.
float pitch_scratch[PITCH_SCRATCH_N];

// Harmonic Product Spectrum, indexed by bin (only [k_min, k_max] is used):
static float hps[FFT_N / 4];

// ==== Init ===================================================================

/**
 * @brief Initialise the FFT and the window table. Must be called once before
 *        any estimate.
 *
 * @return 0 if successful, non-zero otherwise
 */
int pitch_fft_init(void) {
  if (arm_rfft_fast_init_f32(&rfft, FFT_N) != ARM_MATH_SUCCESS) {
    return 1;
  }

  // Hann window (computed once instead of one cosine per sample and frame):
  for (uint32_t i = 0; i < FFT_N; i++) {
    hann[i] = 0.5f - 0.5f * arm_cos_f32(2.0f * PI * (float)i / (float)FFT_N);
  }

  // Search range in bins:
  k_min = (uint32_t)(PITCH_F_MIN / BIN_HZ);
  k_max = (uint32_t)(PITCH_F_MAX / BIN_HZ) + 1;

  // The highest harmonic of the highest candidate (plus one bin for the
  // interpolation) must stay below N/2. Only matters for many harmonics:
  if (HPS_HARMONICS * k_max > FFT_N / 2 - 2) {
    k_max = (FFT_N / 2 - 2) / HPS_HARMONICS;
  }
  k_top = HPS_HARMONICS * k_max;

  return 0;
}

// ==== Helpers ================================================================

// Refine the peak at bin k with a parabola through the log magnitudes of the bins
// k-1, k, k+1 and return the interpolated frequency in Hz. With a Hann window this
// is accurate to a few hundredths of a bin.
static float interpolate_peak(const float *mag, uint32_t k) {
  float a = logf(mag[k - 1] + 1e-20f);
  float b = logf(mag[k] + 1e-20f);
  float c = logf(mag[k + 1] + 1e-20f);

  float denom = a - 2.0f * b + c;
  float delta = 0.0f;
  if (denom < 0.0f) { // Only a peak (parabola open downwards) can be interpolated.
    delta = 0.5f * (a - c) / denom;
  }

  return ((float)k + delta) * BIN_HZ;
}

// ==== Algorithm A: FFT + Harmonic Product Spectrum ===========================

/**
 * @brief Algorithm A: estimate the pitch with Hann window, FFT, Harmonic Product
 *        Spectrum and log-parabolic interpolation.
 *
 * @param frame AUDIO_FRAME_N samples (not modified).
 * @param res result. The confidence is the spectral peak-to-mean ratio between
 *            PITCH_F_MIN and HPS_HARMONICS * PITCH_F_MAX.
 */
void pitch_fft_estimate(const float *frame, struct pitch_result *res) {
  res->f0 = 0.0f;
  res->confidence = 0.0f;

  // Remove the DC offset and apply the window:
  float mean;
  arm_mean_f32(frame, FFT_N, &mean);
  arm_offset_f32(frame, -mean, pitch_scratch, FFT_N);
  arm_mult_f32(pitch_scratch, hann, pitch_scratch, FFT_N);

  // Magnitude spectrum (bin 0 holds DC and Nyquist packed together and is not used):
  arm_rfft_fast_f32(&rfft, pitch_scratch, fft_out, 0);
  float *mag = pitch_scratch;
  arm_cmplx_mag_f32(fft_out, mag, FFT_N / 2);

  // Normalise to the largest peak in the range of the fundamentals and their harmonics,
  // so that the product of several magnitudes can't overflow. Rumble below k_min is
  // excluded: for a quiet note it can be louder than the note itself.
  float mag_max;
  uint32_t index;
  arm_max_f32(&mag[k_min], k_top - k_min + 1, &mag_max, &index);
  if (mag_max <= 0.0f) return; // Silence.
  arm_scale_f32(mag, 1.0f / mag_max, mag, k_top + 2);

  // Voicing measure: peak-to-mean ratio of that range (the peak is 1 now). Large for
  // a tone with a few strong harmonics, small for noise.
  float mag_mean;
  arm_mean_f32(&mag[k_min], k_top - k_min + 1, &mag_mean);
  res->confidence = 1.0f / mag_mean;

  // Harmonic Product Spectrum over the search range:
  for (uint32_t k = k_min; k <= k_max; k++) {
    if (mag[k] < HPS_MIN_FUNDAMENTAL) { // No fundamental at this frequency.
      hps[k] = 0.0f;
      continue;
    }
    float product = mag[k];
    for (uint32_t r = 2; r <= HPS_HARMONICS; r++) {
      product *= mag[r * k];
    }
    hps[k] = product;
  }

  // Coarse estimate: the HPS peak.
  float hps_max;
  arm_max_f32(&hps[k_min], k_max - k_min + 1, &hps_max, &index);
  if (hps_max <= 0.0f) return;
  uint32_t k0 = k_min + index;

  // The harmonics r * k0 can fall next to the true harmonic peaks, so the HPS peak
  // may be one bin off. Move to the actual magnitude peak of the fundamental:
  if (mag[k0 - 1] > mag[k0] && mag[k0 - 1] >= mag[k0 + 1]) {
    k0--;
  } else if (mag[k0 + 1] > mag[k0]) {
    k0++;
  }

  // Fine estimate:
  res->f0 = interpolate_peak(mag, k0);
}

// ==== Baseline: Loudest Bin (Lab 11) =========================================

/**
 * @brief Baseline (Lab 11): FFT without window, the loudest bin is the pitch.
 *
 * @param frame AUDIO_FRAME_N samples (not modified).
 * @param res result. The confidence is the peak divided by the mean magnitude.
 */
void pitch_naive_estimate(const float *frame, struct pitch_result *res) {
  // The RFFT modifies its input, so work on a copy:
  arm_copy_f32(frame, pitch_scratch, FFT_N);

  // Magnitude spectrum:
  arm_rfft_fast_f32(&rfft, pitch_scratch, fft_out, 0);
  float *mag = pitch_scratch;
  arm_cmplx_mag_f32(fft_out, mag, FFT_N / 2);

  // Loudest bin in the same search range as the other algorithms:
  float mag_max, mag_mean;
  uint32_t index;
  arm_max_f32(&mag[k_min], k_max - k_min + 1, &mag_max, &index);
  arm_mean_f32(&mag[k_min], k_max - k_min + 1, &mag_mean);

  res->f0 = (float)(k_min + index) * BIN_HZ;
  res->confidence = (mag_mean > 0.0f) ? mag_max / mag_mean : 0.0f;
}
