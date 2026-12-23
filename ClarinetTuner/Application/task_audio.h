/**
 * @file task_audio.h
 * @brief FreeRTOS task acquiring microphone data (DFSDM1 + circular DMA).
 * @author Dominic Diekmann, 2026
 */
#ifndef TASK_AUDIO_H_
#define TASK_AUDIO_H_

// Sample rate: SYSCLK / 32 (PDM clock ~2.5 MHz) / (Sinc4 FOSR 38 * IOSR 4).
// The MSI is locked to the 32.768 kHz LSE crystal (MSI PLL mode): MSI = 122 * 32768 Hz
// = 3.997696 MHz, SYSCLK = 20 * MSI = 79.954 MHz (not exactly 80 MHz):
#define AUDIO_SYSCLK_HZ (32768.0f * 122.0f * 20.0f)       // = 79.954 MHz
#define AUDIO_FS_HZ     (AUDIO_SYSCLK_HZ / 32.0f / 152.0f) // = 16437.89 Hz

// Samples per DMA half-buffer (one "hop", 124.5 ms):
#define AUDIO_HOP_N 2048

// Samples per analysis frame (two hops, 249 ms, 50% overlap):
#define AUDIO_FRAME_N (2 * AUDIO_HOP_N)

/**
 * @brief Start streaming microphone data.
 *
 * @return 0 if successful, non-zero otherwise
 */
int audio_start(void);

/**
 * @brief Stop streaming microphone data.
 *
 * @return 0 if successful, non-zero otherwise
 */
int audio_stop(void);

/**
 * @brief Initial setup for audio task.
 *
 * @return 0 if successful, non-zero otherwise
 */
int task_audio_setup(void);

#endif /* TASK_AUDIO_H_ */
