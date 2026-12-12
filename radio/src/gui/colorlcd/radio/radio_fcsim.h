/*
 * FC Simulator (NES/Famicom) tool page for FlySky PA01
 * GPLv2
 */

#pragma once

#include <string>

#include "page.h"

class FileBrowser;

class RadioFcSim : public Page
{
 public:
  RadioFcSim();

 protected:
  void buildBody(Window* window);
  void onEvent(event_t event) override;
  void onCancel() override;
  void onLongPressPGDN() override;
  void onLongPressRTN() override;
  void checkEvents() override;

 private:
  void startGame();
  void stopGame();
  void updatePad();
  static void emuTimerCb(lv_timer_t* timer);
  static void canvasDrawn(lv_event_t* event);

  lv_timer_t* emuTimer = nullptr;
  lv_timer_t* refreshTimer = nullptr;
  uint32_t previousRefreshPeriod = 0;
  uint32_t lastEmuTick = 0;
  uint32_t frameTime = 0;
  uint32_t fpsTick = 0;
  uint32_t lastSaveTick = 0;
  uint32_t emulatedFrames = 0;
  uint32_t previousEmulatedFrames = 0;
  uint32_t displayedFrames = 0;
  uint32_t lastDrawnFrame = 0;
  lv_obj_t* gameScreen = nullptr;
  lv_obj_t* canvas = nullptr;
  lv_obj_t* displayFps = nullptr;
  lv_obj_t* emulatorFps = nullptr;
  FileBrowser* browser = nullptr;
  std::string romDirectory = "/fc";
  std::string romPath;
  bool running = false;
  bool startPending = false;
  bool returnPending = false;
  bool useRightStick = false;
};
