/**
 * @file pitch.h
 * @brief Definitions shared by all pitch detection algorithms.
 * @author Dominic Diekmann, 2026
 */
#ifndef PITCH_H_
#define PITCH_H_

// Search range. Bb clarinet: written E3 ... C7 = concert D3 ... Bb6 (147 ... 1873 Hz at A4 = 442 Hz):
#define PITCH_F_MIN 140.0f
#define PITCH_F_MAX 2000.0f

// Result of one pitch estimate:
struct pitch_result {
  float f0;         // Fundamental frequency in Hz, 0 if no pitch was found.
  float confidence; // Algorithm specific quality measure (larger = more reliable).
};

// Scratch buffer shared by the pitch algorithms. They run one after another in the
// audio task, so they can use the same memory instead of 16 KB each:
#define PITCH_SCRATCH_N 4096
extern float pitch_scratch[PITCH_SCRATCH_N];

#endif /* PITCH_H_ */
