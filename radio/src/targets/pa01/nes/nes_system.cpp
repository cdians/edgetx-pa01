/*
 * InfoNES system adapter for FlySky PA01 / EdgeTX
 * GPLv2 - based on InfoNES (kluoyun branch)
 *
 * Handles: ROM loading via FatFs, RGB565 frame output, pad input,
 *          APU sound output and memory helpers.
 */

#include "nes_system.h"

#include <stdlib.h>
#include <string.h>
#include <string>

#include "ff.h"
#include "hal/audio_driver.h"

extern "C" {
#include "InfoNES.h"
#include "InfoNES_Mapper.h"
#include "InfoNES_System.h"
}

/*---------------------------------------------------------------------------*/
/* Frame buffer / pad state exported to GUI                                 */
/*---------------------------------------------------------------------------*/

uint16_t* nesFrameBuffer = nullptr;
uint32_t nesPadState = 0;

/*---------------------------------------------------------------------------*/
/* Palette: standard 2C02 -> 15-bit RGB (bit15 reserved by InfoNES as the
 * transparent background marker for sprite priority). Stored as RGB555, then
 * expanded to RGB565 in InfoNES_LoadFrame().                               */
/*---------------------------------------------------------------------------*/

// FCEUX default palette, quantized to RGB555.
const WORD NesPalette[64] = {
  0x39CE, 0x1071, 0x0015, 0x2013, 0x440E, 0x5402, 0x5000, 0x3C20,
  0x20A0, 0x0100, 0x0140, 0x00E2, 0x0CEB, 0x0000, 0x0000, 0x0000,
  0x5EF7, 0x01DD, 0x10FD, 0x401E, 0x5C17, 0x700B, 0x6CA0, 0x6521,
  0x45C0, 0x0240, 0x02A0, 0x0247, 0x0211, 0x0000, 0x0000, 0x0000,
  0x7FFF, 0x1EFF, 0x2E5F, 0x663F, 0x79FF, 0x7DD6, 0x7DCC, 0x7E67,
  0x7AE7, 0x4342, 0x2769, 0x2FF3, 0x03BB, 0x3DEF, 0x0000, 0x0000,
  0x7FFF, 0x579F, 0x635F, 0x6B3F, 0x7F1F, 0x7F1B, 0x7EF6, 0x7F75,
  0x7F94, 0x73F4, 0x57D7, 0x5BF9, 0x4FFE, 0x6318, 0x0000, 0x0000,
};

/*---------------------------------------------------------------------------*/
/* NES pad bit layout (InfoNES convention)                                   */
/*   bit0 A, bit1 B, bit2 SELECT, bit3 START,                                */
/*   bit4 UP, bit5 DOWN, bit6 LEFT, bit7 RIGHT                               */
/*---------------------------------------------------------------------------*/

void InfoNES_PadState(DWORD* pdwPad1, DWORD* pdwPad2, DWORD* pdwSystem)
{
  *pdwPad1 = nesPadState & 0xFF;
  *pdwPad2 = 0;
  *pdwSystem = 0;  /* Quit is handled by the GUI long-RTN hook, not by core */
}

/*---------------------------------------------------------------------------*/
/* ROM loading via FatFs                                                     */
/*---------------------------------------------------------------------------*/

static BYTE* s_romAlloc = nullptr;
static BYTE* s_vromAlloc = nullptr;
static BYTE* saveRam = nullptr;
static BYTE* savedRam = nullptr;
static unsigned saveRamSize = 0;
static std::string savePath;

static bool loadSaveRam(const char* romPath)
{
  if (!ROM_SRAM) return true;

  const unsigned capacity = MapperNo == 5 ? MAP5_WRAM_SIZE : SRAM_SIZE;
  unsigned size = SRAM_SIZE;
  if ((NesHeader.byInfo2 & 0x0c) == 0x08) {
    const unsigned shift = NesHeader.byReserve[2] >> 4;
    if (!shift) return true;
    size = 64u << shift;
  }
  if (size > capacity) return false;

  savePath = romPath;
  const auto separator = savePath.find_last_of("/\\");
  const auto dot = savePath.find_last_of('.');
  if (dot != std::string::npos && (separator == std::string::npos || dot > separator))
    savePath.resize(dot);
  savePath += ".sav";

  saveRam = MapperNo == 5 ? Map5_Wram : SRAM;
  savedRam = static_cast<BYTE*>(malloc(size));
  if (!savedRam) return false;

  FIL file;
  FRESULT result = f_open(&file, savePath.c_str(), FA_READ);
  if (result == FR_NO_FILE) {
    // Recover the last complete save if power was lost during replacement.
    result = f_open(&file, (savePath + ".bak").c_str(), FA_READ);
  }
  if (result == FR_OK) {
    UINT bytes = 0;
    const bool valid = f_size(&file) == size &&
                       f_read(&file, saveRam, size, &bytes) == FR_OK && bytes == size;
    if (f_close(&file) != FR_OK || !valid) return false;
  } else if (result != FR_NO_FILE) {
    return false;
  }

  saveRamSize = size;
  memcpy(savedRam, saveRam, size);
  return true;
}

bool nesSaveRam()
{
  if (!saveRamSize || memcmp(saveRam, savedRam, saveRamSize) == 0) return true;

  const std::string temporary = savePath + ".tmp";
  const std::string backup = savePath + ".bak";
  FIL file;
  if (f_open(&file, temporary.c_str(), FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
  UINT bytes = 0;
  const bool written = f_write(&file, saveRam, saveRamSize, &bytes) == FR_OK &&
                       bytes == saveRamSize;
  if (f_close(&file) != FR_OK || !written) return false;

  FRESULT result = f_stat(savePath.c_str(), nullptr);
  const bool havePrevious = result == FR_OK;
  if (havePrevious) {
    result = f_unlink(backup.c_str());
    if (result != FR_OK && result != FR_NO_FILE) return false;
    if (f_rename(savePath.c_str(), backup.c_str()) != FR_OK) return false;
  } else if (result != FR_NO_FILE) {
    return false;
  }

  if (f_rename(temporary.c_str(), savePath.c_str()) != FR_OK) {
    if (havePrevious) f_rename(backup.c_str(), savePath.c_str());
    return false;
  }

  memcpy(savedRam, saveRam, saveRamSize);
  f_unlink(backup.c_str());
  return true;
}

int InfoNES_ReadRom(const char* pszFileName)
{
  FIL fp;
  FRESULT fr = f_open(&fp, pszFileName, FA_READ);
  if (fr != FR_OK) return -1;

  NesHeader_tag hdr;
  UINT br = 0;
  if (f_read(&fp, &hdr, sizeof(hdr), &br) != FR_OK || br != sizeof(hdr) ||
      memcmp(hdr.byID, "NES\x1a", 4) != 0) {
    f_close(&fp);
    return -1;
  }

  if (hdr.byRomSize == 0 || hdr.byRomSize > 64 || hdr.byVRomSize > 128) {
    f_close(&fp);
    return -1;
  }

  size_t romSize = (size_t)hdr.byRomSize * 16 * 1024;
  size_t vromSize = (size_t)hdr.byVRomSize * 8 * 1024;

  s_romAlloc = (BYTE*)malloc(romSize);
  s_vromAlloc = (BYTE*)malloc(vromSize ? vromSize : 8192);
  if (!s_romAlloc || !s_vromAlloc) {
    free(s_romAlloc);
    free(s_vromAlloc);
    s_romAlloc = s_vromAlloc = nullptr;
    f_close(&fp);
    return -1;
  }

  if (hdr.byInfo1 & 0x04) {  /* 512-byte trainer */
    BYTE trainer[512];
    if (f_read(&fp, trainer, sizeof(trainer), &br) != FR_OK || br != sizeof(trainer)) {
      free(s_romAlloc); free(s_vromAlloc);
      s_romAlloc = s_vromAlloc = nullptr;
      f_close(&fp);
      return -1;
    }
  }

  if (f_read(&fp, s_romAlloc, romSize, &br) != FR_OK || br != romSize) {
    free(s_romAlloc); free(s_vromAlloc);
    s_romAlloc = s_vromAlloc = nullptr;
    f_close(&fp);
    return -1;
  }

  if (vromSize) {
    if (f_read(&fp, s_vromAlloc, vromSize, &br) != FR_OK || br != vromSize) {
      free(s_romAlloc); free(s_vromAlloc);
      s_romAlloc = s_vromAlloc = nullptr;
      f_close(&fp);
      return -1;
    }
  } else {
    /* CHR RAM: zero-filled */
    memset(s_vromAlloc, 0, 8192);
  }
  f_close(&fp);

  /* Header info consumed by InfoNES_Reset() */
  memcpy(&NesHeader, &hdr, sizeof(NesHeader));
  ROM = s_romAlloc;
  VROM = s_vromAlloc;
  return 0;
}

void InfoNES_ReleaseRom()
{
  free(s_romAlloc);
  free(s_vromAlloc);
  s_romAlloc = s_vromAlloc = nullptr;
  ROM = VROM = nullptr;
  free(savedRam);
  savedRam = saveRam = nullptr;
  saveRamSize = 0;
  savePath.clear();
}

int nesLoadRom(const char* path)
{
  InfoNES_Init();
  if (InfoNES_Load(path) < 0) return -1;
  if (loadSaveRam(path)) return 0;
  InfoNES_Fin();
  return NES_SAVE_LOAD_FAILED;
}

/*---------------------------------------------------------------------------*/
/* Convert InfoNES RGB555 with a priority bit to RGB565.                    */
/*---------------------------------------------------------------------------*/

void InfoNES_LoadFrame()
{
  if (!nesFrameBuffer) return;
  for (int i = 0; i < NES_DISP_WIDTH * NES_DISP_HEIGHT; i++) {
    uint16_t c = WorkFrame[i] & 0x7FFF;  /* strip sprite marker */
    uint16_t r = (c >> 10) & 0x1F;
    uint16_t g = (c >> 5) & 0x1F;
    uint16_t b = c & 0x1F;
    nesFrameBuffer[i] = (uint16_t)((r << 11) | (g << 6) | ((g >> 4) << 5) | b);
  }
}

/*---------------------------------------------------------------------------*/
/* Diagnostic log: /FCLOG.TXT on SD root, flushed every write                */
/*---------------------------------------------------------------------------*/
void nesDiag(const char* msg)
{
  FIL fp;
  if (f_open(&fp, "/FCLOG.TXT", FA_OPEN_ALWAYS | FA_WRITE | FA_OPEN_APPEND) != FR_OK) return;
  UINT bw = 0;
  f_write(&fp, msg, strlen(msg), &bw);
  f_write(&fp, "\r\n", 2, &bw);
  f_sync(&fp);
  f_close(&fp);
}

/*---------------------------------------------------------------------------*/
/* Required stubs                                                            */
/*---------------------------------------------------------------------------*/

int InfoNES_Menu() { return 0; }

void* InfoNES_MemoryCopy(void* dest, const void* src, int count)
{
  return memcpy(dest, src, count);
}

void* InfoNES_MemorySet(void* dest, int c, int count)
{
  return memset(dest, c, count);
}

void InfoNES_DebugPrint(char*) {}
void InfoNES_Wait() {}
void InfoNES_MessageBox(const char*, ...) {}

static bool soundEnabled = true;
static unsigned sourceRate = 0;
static unsigned samplePhase = 0;
static int sampleArea = 0;
static int dcLevel = 0;
static int speakerLevel = 0;

void nesSetSoundEnabled(bool enabled) { soundEnabled = enabled; }

void InfoNES_SoundInit(void) {}

int InfoNES_SoundOpen(int, int sampleRate)
{
  sourceRate = sampleRate;
  samplePhase = 0;
  sampleArea = 0;
  dcLevel = 0;
  speakerLevel = 0;
  if (soundEnabled) nesBeginSpeakerSamples();
  return 0;
}

void InfoNES_SoundClose(void)
{
  nesClearSpeakerSamples();
  sourceRate = 0;
}

void InfoNES_SoundOutput(int samples, BYTE* pulse1, BYTE* pulse2,
                         BYTE* triangle, BYTE* noise, BYTE* dpcm)
{
  if (!soundEnabled || !sourceRate) return;

  int16_t pcm[AUDIO_SAMPLE_RATE / 60 + 1];
  unsigned count = 0;
  for (int i = 0; i < samples; ++i) {
    const int mixed = (pulse1[i] + pulse2[i]) * 12 + triangle[i] * 16 +
                      noise[i] * 96 + dpcm[i] * 24;
    // The APU channels are unipolar. Remove the DC component before mixing.
    dcLevel += (mixed * 256 - dcLevel) / 128;
    // Limit high-frequency energy and leave headroom for the PA01 speaker.
    speakerLevel += (mixed * 256 - dcLevel - speakerLevel) / 2;
    const int sample = speakerLevel * 3 / 1024;

    // Average the input over each DAC sample, preserving the fractional tail
    // across NES frames. This reduces aliasing from the square and noise waves.
    unsigned width = AUDIO_SAMPLE_RATE;
    while (width >= sourceRate - samplePhase) {
      const unsigned remaining = sourceRate - samplePhase;
      sampleArea += sample * static_cast<int>(remaining);
      pcm[count++] = sampleArea / static_cast<int>(sourceRate);
      width -= remaining;
      samplePhase = 0;
      sampleArea = 0;
      if (count == sizeof(pcm) / sizeof(pcm[0])) {
        nesQueueSpeakerSamples(pcm, count);
        count = 0;
      }
    }
    sampleArea += sample * static_cast<int>(width);
    samplePhase += width;
  }
  if (count) nesQueueSpeakerSamples(pcm, count);
}
