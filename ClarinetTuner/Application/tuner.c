/**
 * @file tuner.c
 * @brief Music theory: frequency to note and cents, Bb transposition, smoothing.
 * @author Dominic Diekmann, 2026
 *
 * Equal temperament: every semitone is a factor of 2^(1/12), one cent is 1/100 of
 * a semitone. With the MIDI numbering (A4 = 69), a frequency f corresponds to the
 * continuous note number
 *
 *   m = 69 + 12 * log2(f / A4)
 *
 * The nearest note is round(m), the deviation is 100 * (m - round(m)) cents.
 */
#include "tuner.h"

#include <math.h>

// ==== Static Variables/Definitions ===========================================

// Note names (flats for Eb and Bb, like on clarinet sheet music):
static const char *note_names[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "G#", "A", "Bb", "B"};

// ==== Notes & Deviation ======================================================

/**
 * @brief Convert a frequency to the nearest note and its deviation in cents.
 *
 * @param f frequency in Hz (> 0).
 * @param a4 reference pitch A4 in Hz.
 * @param note result.
 */
void tuner_freq_to_note(float f, float a4, struct tuner_note *note) {
  float m = 69.0f + 12.0f * log2f(f / a4);
  float nearest = roundf(m);

  note->concert = (int32_t)nearest;
  note->written = note->concert + CLARINET_TRANSPOSE;
  note->cents = 100.0f * (m - nearest);
}

/**
 * @brief Name of a note without octave, e.g. "C#" or "Bb".
 *
 * @param midi MIDI note number.
 * @return note name
 */
const char *tuner_note_name(int32_t midi) {
  if (midi < 0) return "?";
  return note_names[midi % 12];
}

/**
 * @brief Octave of a note in scientific pitch notation (MIDI 60 = C4).
 *
 * @param midi MIDI note number.
 * @return octave
 */
int32_t tuner_note_octave(int32_t midi) {
  return midi / 12 - 1;
}

/**
 * @brief Blink frequency of the tuner LED for a deviation (closer = faster).
 *
 * @param cents deviation from the note in cents.
 * @return blink frequency in Hz, 0 if in tune (steady light)
 */
float tuner_blink_hz(float cents) {
  float deviation = fabsf(cents);
  if (deviation <= IN_TUNE_CENTS) return 0.0f;
  if (deviation > BLINK_CENTS_MAX) deviation = BLINK_CENTS_MAX;

  // Geometric: every cent closer multiplies the frequency by the same factor, because
  // the eye judges changes of a blink rate as ratios (1.0, 1.4, 2.0, 2.9, 4.2, 6.0 Hz
  // at 30, 25, 20, 15, 10, 5 cents).
  float closeness = (BLINK_CENTS_MAX - deviation) / (BLINK_CENTS_MAX - IN_TUNE_CENTS); // 0 = far, 1 = close
  return BLINK_HZ_MIN * powf(BLINK_HZ_MAX / BLINK_HZ_MIN, closeness);
}

// ==== Median Filter ==========================================================

/**
 * @brief Clear the median filter (e.g. when no note is played).
 *
 * @param m median filter.
 */
void tuner_median_reset(struct tuner_median *m) {
  m->count = 0;
  m->next = 0;
}

/**
 * @brief Add a value to the median filter.
 *
 * @param m median filter.
 * @param value new value.
 * @return median of the latest (up to MEDIAN_LEN) values
 */
float tuner_median_add(struct tuner_median *m, float value) {
  // Store the new value in the ring buffer:
  m->values[m->next] = value;
  m->next = (m->next + 1) % MEDIAN_LEN;
  if (m->count < MEDIAN_LEN) m->count++;

  // Sort a copy (insertion sort, at most MEDIAN_LEN values):
  float sorted[MEDIAN_LEN];
  for (uint32_t i = 0; i < m->count; i++) {
    float v = m->values[i];
    uint32_t j = i;
    while (j > 0 && sorted[j - 1] > v) {
      sorted[j] = sorted[j - 1];
      j--;
    }
    sorted[j] = v;
  }

  return sorted[m->count / 2];
}
