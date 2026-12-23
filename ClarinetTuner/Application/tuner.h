/**
 * @file tuner.h
 * @brief Music theory: frequency to note and cents, Bb transposition, smoothing.
 * @author Dominic Diekmann, 2026
 */
#ifndef TUNER_H_
#define TUNER_H_

#include <stdint.h>

// Reference pitch A4 in Hz (adjustable with UP/DOWN):
#define A4_REF_DEFAULT 442.0f
#define A4_REF_MIN     438.0f
#define A4_REF_MAX     446.0f

// A note within +-IN_TUNE_CENTS counts as in tune:
#define IN_TUNE_CENTS 5.0f

// A Bb clarinet sounds 2 semitones lower than written:
#define CLARINET_TRANSPOSE 2

// LED blink frequency: BLINK_HZ_MIN at BLINK_CENTS_MAX (and beyond), BLINK_HZ_MAX just
// outside +-IN_TUNE_CENTS, steady light when in tune. Above ~6 Hz the eye can hardly
// tell blink rates apart, so the useful range is spent on the last 30 cents:
#define BLINK_HZ_MIN    1.0f
#define BLINK_HZ_MAX    6.0f
#define BLINK_CENTS_MAX 30.0f

// Number of estimates in the median filter (~0.6 s):
#define MEDIAN_LEN 5

// A detected note:
struct tuner_note {
  int32_t concert; // Concert pitch as MIDI note number (A4 = 69).
  int32_t written; // Written pitch for the Bb clarinet (concert + 2).
  float cents;     // Deviation from the equal-tempered note, -50 ... +50 cents.
};

// Median filter state:
struct tuner_median {
  float values[MEDIAN_LEN]; // Ring buffer of the latest estimates.
  uint32_t count;           // Number of valid values (up to MEDIAN_LEN).
  uint32_t next;            // Index that is overwritten next.
};

/**
 * @brief Convert a frequency to the nearest note and its deviation in cents.
 *
 * @param f frequency in Hz (> 0).
 * @param a4 reference pitch A4 in Hz.
 * @param note result.
 */
void tuner_freq_to_note(float f, float a4, struct tuner_note *note);

/**
 * @brief Name of a note without octave, e.g. "C#" or "Bb".
 *
 * @param midi MIDI note number.
 * @return note name
 */
const char *tuner_note_name(int32_t midi);

/**
 * @brief Octave of a note in scientific pitch notation (MIDI 60 = C4).
 *
 * @param midi MIDI note number.
 * @return octave
 */
int32_t tuner_note_octave(int32_t midi);

/**
 * @brief Blink frequency of the tuner LED for a deviation (closer = faster).
 *
 * @param cents deviation from the note in cents.
 * @return blink frequency in Hz, 0 if in tune (steady light)
 */
float tuner_blink_hz(float cents);

/**
 * @brief Clear the median filter (e.g. when no note is played).
 *
 * @param m median filter.
 */
void tuner_median_reset(struct tuner_median *m);

/**
 * @brief Add a value to the median filter.
 *
 * @param m median filter.
 * @param value new value.
 * @return median of the latest (up to MEDIAN_LEN) values
 */
float tuner_median_add(struct tuner_median *m, float value);

#endif /* TUNER_H_ */
