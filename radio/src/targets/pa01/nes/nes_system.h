/*
 * PA01 NES system adapter (InfoNES port)
 * GPLv2 - derived from InfoNES project
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* RGB565 frame buffer supplied by the GUI (256 x 240). */
extern uint16_t* nesFrameBuffer;

enum {
  NES_A      = 1 << 0,
  NES_B      = 1 << 1,
  NES_SELECT = 1 << 2,
  NES_START  = 1 << 3,
  NES_UP     = 1 << 4,
  NES_DOWN   = 1 << 5,
  NES_LEFT   = 1 << 6,
  NES_RIGHT  = 1 << 7,
};

/* Current NES controller 1 buttons. */
extern uint32_t nesPadState;

/* Load a ROM from SD card. Returns 0 on success. */
int nesLoadRom(const char* path);
enum { NES_SAVE_LOAD_FAILED = -2 };
bool nesSaveRam();

void nesSetSoundEnabled(bool enabled);
void nesBeginSpeakerSamples();
void nesQueueSpeakerSamples(const int16_t* samples, unsigned count);
void nesClearSpeakerSamples();

/* Diagnostic log to /FCLOG.TXT (SD root). One-shot, syncs each write. */
void nesDiag(const char* msg);

#ifdef __cplusplus
}
#endif
