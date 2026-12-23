/**
 * @file pitch_fft.h
 * @brief Pitch detection in the frequency domain: FFT + Harmonic Product Spectrum
 *        (algorithm A) and the naive loudest-bin method of Lab 11 (baseline).
 * @author Dominic Diekmann, 2026
 */
#ifndef PITCH_FFT_H_
#define PITCH_FFT_H_

#include "pitch.h"

// Number of harmonics multiplied in the Harmonic Product Spectrum:
#define HPS_HARMONICS 3

// Minimum magnitude of the fundamental relative to the spectrum peak (0.03 = -30 dB).
// Bins below it are no HPS candidates: otherwise a subharmonic of a pure tone (only
// noise at f0/2, f0, 3f0/2) can win the product. A clarinet always has a fundamental.
#define HPS_MIN_FUNDAMENTAL 0.03f

/**
 * @brief Initialise the FFT and the window table. Must be called once before
 *        any estimate.
 *
 * @return 0 if successful, non-zero otherwise
 */
int pitch_fft_init(void);

/**
 * @brief Algorithm A: estimate the pitch with Hann window, FFT, Harmonic Product
 *        Spectrum and log-parabolic interpolation.
 *
 * @param frame AUDIO_FRAME_N samples (not modified).
 * @param res result. The confidence is the spectral peak-to-mean ratio between
 *            PITCH_F_MIN and HPS_HARMONICS * PITCH_F_MAX.
 */
void pitch_fft_estimate(const float *frame, struct pitch_result *res);

/**
 * @brief Baseline (Lab 11): FFT without window, the loudest bin is the pitch.
 *
 * @param frame AUDIO_FRAME_N samples (not modified).
 * @param res result. The confidence is the peak divided by the mean magnitude.
 */
void pitch_naive_estimate(const float *frame, struct pitch_result *res);

#endif /* PITCH_FFT_H_ */
