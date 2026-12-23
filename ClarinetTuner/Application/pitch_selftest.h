/**
 * @file pitch_selftest.h
 * @brief On-target test of the pitch algorithms with synthetic tones.
 * @author Dominic Diekmann, 2026
 */
#ifndef PITCH_SELFTEST_H_
#define PITCH_SELFTEST_H_

/**
 * @brief Generate test tones with known f0, run all pitch algorithms on them and
 *        log the errors in cents and the cycle counts. Needs the DWT cycle counter.
 *
 * @param scratch buffer of AUDIO_FRAME_N floats used for the test signal.
 */
void pitch_selftest_run(float *scratch);

#endif /* PITCH_SELFTEST_H_ */
