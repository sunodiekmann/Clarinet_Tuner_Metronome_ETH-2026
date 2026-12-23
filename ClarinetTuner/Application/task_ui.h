/**
 * @file task_ui.h
 * @brief FreeRTOS task running the user interface (modes, buttons, matrix, serial).
 * @author Dominic Diekmann, 2026
 */
#ifndef TASK_UI_H_
#define TASK_UI_H_

#include "pitch.h"

#include "FreeRTOS.h"
#include "queue.h"

/**
 * @brief Everything that can happen to the user interface.
 */
enum ui_event_type {
  EVT_BTN_UP,
  EVT_BTN_DOWN,
  EVT_BTN_LEFT,
  EVT_BTN_RIGHT,
  EVT_BTN_ENTER,
  EVT_TAP,
  EVT_PITCH,   // The tuner detected a note (smoothed estimate in `pitch`).
  EVT_NO_NOTE, // The note has ended.
};

/**
 * @brief An entry in the UI event queue.
 */
struct ui_event {
  enum ui_event_type type; // What happened.
  TickType_t tick;         // When it happened (RTOS tick, 1ms).
  struct pitch_result pitch; // Only for EVT_PITCH.
};

/**
 * @brief Initial setup for the user interface task.
 *
 * @return 0 if successful, non-zero otherwise
 */
int task_ui_setup(void);

// UI event queue. Filled by interrupts and other tasks, emptied by the UI task.
extern QueueHandle_t queue_ui;

#endif /* TASK_UI_H_ */
