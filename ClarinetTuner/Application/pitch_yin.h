/**
 * @file pitch_yin.h
 * @brief Pitch detection in the time domain: YIN (algorithm B).
 * @author Dominic Diekmann, 2026
 */
#ifndef PITCH_YIN_H_
#define PITCH_YIN_H_

#include "pitch.h"

// Integration window of the difference function (samples):
#define YIN_W 2048

// Largest lag: fs / PITCH_F_MIN = 117.4, plus 2 for the search and the interpolation:
#define YIN_TAU_MAX 120

// First dip of the normalised difference function below this value is the period:
#define YIN_THRESHOLD 0.15f

// Computation of the difference function:
//  0: direct sum of squared differences (plain C, textbook form),
//  1: d(tau) = e(0) + e(tau) - 2 r(tau) with the CMSIS dot product (same result, faster).
#define YIN_FAST 1

/**
 * @brief Algorithm B: estimate the pitch with YIN (difference function, cumulative
 *        mean normalisation, absolute threshold, parabolic interpolation).
 *
 * @param frame AUDIO_FRAME_N samples (not modified). Only the newest
 *              YIN_W + YIN_TAU_MAX samples are used.
 * @param res result. The confidence is 1 - d'(tau) at the chosen lag (1 = perfectly periodic).
 */
void pitch_yin_estimate(const float *frame, struct pitch_result *res);

#endif /* PITCH_YIN_H_ */
