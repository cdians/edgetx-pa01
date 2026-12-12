/*
 * FC Simulator (NES/Famicom) tool page for FlySky PA01
 * GPLv2
 */

#include "radio_fcsim.h"

#if defined(PCBPA01)

#include <array>
#include <string.h>

#include "button.h"
#include "choice.h"
#include "dialog.h"
#include "edgetx.h"
#include "etx_lv_theme.h"
#include "file_browser.h"
#include "hal/switch_driver.h"
#include "input_mapping.h"
#include "keys.h"
#include "lib_file.h"
#include "sdcard.h"
#include "tasks.h"

extern "C" {
#include "../../../targets/pa01/nes/InfoNES.h"
#include "../../../targets/pa01/nes/nes_system.h"
}

/* Stick deadzone on the calibrated -1024..1024 scale */
static constexpr int NES_STICK_DEADZONE = 400;
// PA01 hardware switch order is SA through SF.
static constexpr uint8_t PA01_SWITCH_SE = 4;
static constexpr uint8_t PA01_SWITCH_SF = 5;
static constexpr uint32_t NES_FRAMES_PER_SECOND = 60;
static constexpr uint32_t MAX_FRAME_BACKLOG_MS = 150;
static constexpr uint32_t MAX_FRAMES_PER_TICK = 3;
static constexpr uint32_t GAME_REFRESH_PERIOD_MS = 25;
static constexpr uint32_t SAVE_RAM_INTERVAL_MS = 2000;

static uint16_t s_fcFrame[NES_DISP_WIDTH * NES_DISP_HEIGHT];

namespace {

enum FcInput : uint8_t {
  Unbound, SwitchSE, SwitchSF, Enter, PageUp, PageDown, Model,
  StickUp, StickDown, StickLeft, StickRight, InputCount
};

constexpr const char* inputNames[] = {
    "Unbound", "SE", "SF", "ENT", "P<", "P>", "MDL",
    "Stick up", "Stick down", "Stick left", "Stick right"};
// Match the bit order of the NES controller port.
constexpr const char* actionNames[] = {
    "A", "B", "SELECT", "START", "UP", "DOWN", "LEFT", "RIGHT"};
using FcMapping = std::array<uint8_t, DIM(actionNames)>;
struct FcSettings {
  FcMapping mapping;
  bool soundEnabled;
};
constexpr FcSettings defaultSettings{
    {SwitchSE, SwitchSF, PageDown, Model, StickUp, StickDown, StickLeft, StickRight}, true};
constexpr char fcMappingFile[] = "/RADIO/fc-controls.cfg";
constexpr char fcMappingMagic[] = {'F', 'C', 'P', '1'};
FcSettings fcSettings = defaultSettings;

FcSettings loadFcSettings()
{
  FIL file;
  if (f_open(&file, fcMappingFile, FA_READ) != FR_OK) return defaultSettings;

  char magic[sizeof(fcMappingMagic)];
  FcSettings settings = defaultSettings;
  const auto mappingEnd = sizeof(magic) + settings.mapping.size();
  const auto size = f_size(&file);
  UINT bytes;
  bool valid = (size == mappingEnd || size == mappingEnd + 1) &&
               f_read(&file, magic, sizeof(magic), &bytes) == FR_OK &&
               bytes == sizeof(magic) && memcmp(magic, fcMappingMagic, bytes) == 0 &&
               f_read(&file, settings.mapping.data(), settings.mapping.size(), &bytes) == FR_OK &&
               bytes == settings.mapping.size();
  if (valid && size == mappingEnd + 1) {
    uint8_t sound;
    valid = f_read(&file, &sound, 1, &bytes) == FR_OK && bytes == 1 && sound <= 1;
    if (valid) settings.soundEnabled = sound != 0;
  }
  f_close(&file);
  if (!valid) return defaultSettings;
  for (const auto input : settings.mapping) {
    if (input >= InputCount) return defaultSettings;
  }
  return settings;
}

bool saveFcSettings(const FcSettings& settings)
{
  FIL file;
  if (f_open(&file, fcMappingFile, FA_WRITE | FA_OPEN_ALWAYS) != FR_OK) return false;

  uint8_t record[sizeof(fcMappingMagic) + defaultSettings.mapping.size() + 1];
  memcpy(record, fcMappingMagic, sizeof(fcMappingMagic));
  memcpy(record + sizeof(fcMappingMagic), settings.mapping.data(), settings.mapping.size());
  record[sizeof(record) - 1] = settings.soundEnabled;
  UINT bytes;
  const bool written = f_write(&file, record, sizeof(record), &bytes) == FR_OK &&
                       bytes == sizeof(record) &&
                       (f_size(&file) == sizeof(record) || f_truncate(&file) == FR_OK);
  return f_close(&file) == FR_OK && written;
}

class FcControlsPage : public SubPage
{
 public:
  FcControlsPage() : SubPage(ICON_RADIO_TOOLS, "FC Simulator", "Controls")
  {
    setupLine("Sound", [this](SetupLine* line, coord_t x, coord_t y) {
      static const char* const values[] = {"Off", "On"};
      new Choice(line, {x, y, line->width() - x - PAD_SMALL, 0}, values, 0, 1,
                 [this]() { return draft.soundEnabled; },
                 [this](int value) { draft.soundEnabled = value != 0; }, "Sound");
    });
    for (size_t i = 0; i < draft.mapping.size(); ++i) {
      setupLine(actionNames[i], [this, i](SetupLine* line, coord_t x, coord_t y) {
        new Choice(line, {x, y, line->width() - x - PAD_SMALL, 0}, inputNames,
                   0, InputCount - 1, [this, i]() { return draft.mapping[i]; },
                   [this, i](int value) { draft.mapping[i] = value; }, actionNames[i]);
      });
    }

    const coord_t buttonY = y + PAD_SMALL;
    const coord_t buttonWidth = (body->width() - 5 * PAD_SMALL) / 2;
    new TextButton(body, {PAD_SMALL, buttonY, buttonWidth, 0}, "Defaults", [this]() {
      draft = defaultSettings;
      return 0;
    });
    new TextButton(body, {buttonWidth + 2 * PAD_SMALL, buttonY, buttonWidth, 0}, "Save", [this]() {
      if (saveFcSettings(draft)) {
        fcSettings = draft;
        closeWindow();
      } else {
        new MessageDialog("FC Simulator", "Unable to save controls to SD");
      }
      return 0;
    });
  }

 private:
  FcSettings draft = fcSettings;
};

}  // namespace

RadioFcSim::RadioFcSim() : Page(ICON_RADIO_TOOLS)
{
  header->setTitle(STR_MENUTOOLS);
  header->setTitle2("FC Simulator");
  fcSettings = loadFcSettings();
  buildBody(body);
  onClosing([this]() {
    if (running) nesSaveRam();
    stopGame();
  });
}

void RadioFcSim::buildBody(Window* window)
{
  window->padAll(PAD_ZERO);
  constexpr coord_t footerHeight = EdgeTxStyles::STD_FONT_HEIGHT + PAD_SMALL;
  const coord_t browserHeight = window->height() - footerHeight;

  browser = new FileBrowser(window, {0, 0, window->width(), browserHeight},
                            romDirectory.c_str());
  new StaticText(window, {0, browserHeight, window->width(), footerHeight},
                 "Hold P> for Controls    Hold RTN to exit", COLOR_THEME_PRIMARY1_INDEX,
                 CENTERED | FONT(XS));
  browser->adjustWidth();   /* set column width = browser width, else text is clipped */
  auto pickRom = [this](const char* path, const char*, const char* fullpath, bool isDir) {
    if (isDir || !fullpath) return;
    const char* ext = getFileExtension(fullpath);
    if (!ext || !isExtensionMatching(ext, ".nes")) return;
    romDirectory = path;
    romPath = fullpath;
    /* Defer: clearing the window from inside its own event callback
     * would destroy the browser while it is still dispatching. */
    startPending = true;
  };
  /* DO NOT use setFileSelected(): setAutoEdit() fires onSelected() on the
   * first row during construction, which would auto-launch the first ROM.
   * setFileAction() requires an explicit press on an already-selected file. */
  browser->setFileAction(pickRom);

  /* FileBrowser's constructor does NOT scan the directory. Without this the
   * LVGL table keeps its default empty row: one file icon, no name, and press
   * does nothing. SD Manager calls refresh() for the same reason. */
  browser->refresh();
}

void RadioFcSim::startGame()
{
  // Only one session may own the emulator core and its frame buffer.
  if (running) return;
  running = true;

  // nesDiag("START load rom");

  nesSetSoundEnabled(fcSettings.soundEnabled);
  const int loadResult = nesLoadRom(romPath.c_str());
  if (loadResult < 0) {
    // nesDiag("LOAD FAILED");
    running = false;
    new MessageDialog("FC Simulator", loadResult == NES_SAVE_LOAD_FAILED ?
                      "Unable to read cartridge save" : "Unable to load ROM");
    return;
  }
  // nesDiag("LOAD ok");
  useRightStick = inputMappingConvertMode(inputMappingGetThrottle()) == 1;
  memset(s_fcFrame, 0, sizeof(s_fcFrame));
  nesFrameBuffer = s_fcFrame;
  emulatedFrames = previousEmulatedFrames = displayedFrames = lastDrawnFrame = 0;

  /* Detach the browser from the page and restore the LVGL input group. */
  browser->closeWindow();
  browser = nullptr;

  /* Hide header/body, draw the game full-screen on the page object. */
  header->hide();
  body->hide();
  auto* screen = lv_obj_create(this->getLvObj());
  gameScreen = screen;
  lv_obj_set_size(screen, LCD_W, LCD_H);
  lv_obj_set_style_bg_color(screen, lv_color_black(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_pad_all(screen, 0, LV_PART_MAIN);
  lv_obj_set_style_border_width(screen, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(screen, 0, LV_PART_MAIN);
  lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

  canvas = lv_canvas_create(screen);
  lv_canvas_set_buffer(canvas, s_fcFrame, NES_DISP_WIDTH, NES_DISP_HEIGHT,
                       LV_IMG_CF_TRUE_COLOR);
  lv_obj_center(canvas);
  lv_obj_add_event_cb(canvas, canvasDrawn, LV_EVENT_DRAW_POST, this);

  auto sideLabel = [screen](const char* text, lv_align_t align, lv_coord_t y) {
    auto* label = lv_label_create(screen);
    lv_label_set_text(label, text);
    etx_font(label, FONT_XS_INDEX);
    lv_obj_set_width(label, (LCD_W - NES_DISP_WIDTH) / 2);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_white(), LV_PART_MAIN);
    lv_obj_align(label, align, 0, y);
    return label;
  };
  displayFps = sideLabel("LCD\n--\nFPS", LV_ALIGN_TOP_LEFT, 4);
  emulatorFps = sideLabel("NES\n--\nFPS", LV_ALIGN_TOP_RIGHT, 4);
  sideLabel("Hold\nRTN\nROMs", LV_ALIGN_BOTTOM_RIGHT, -2);

  // nesDiag("UI ready, create timer");
  emuTimer = lv_timer_create(emuTimerCb, 1, this);
  if (auto* display = lv_obj_get_disp(canvas)) {
    refreshTimer = _lv_disp_get_refr_timer(display);
    if (refreshTimer) {
      previousRefreshPeriod = refreshTimer->period;
      lv_timer_set_period(refreshTimer, GAME_REFRESH_PERIOD_MS);
    }
  }
  setMenusTaskFast(true);
  // nesDiag("timer created");
  lastEmuTick = fpsTick = lastSaveTick = lv_tick_get();
  frameTime = 0;
}

void RadioFcSim::stopGame()
{
  if (!running) return;
  if (emuTimer) {
    lv_timer_del(emuTimer);
    emuTimer = nullptr;
  }
  if (refreshTimer) {
    lv_timer_set_period(refreshTimer, previousRefreshPeriod);
    refreshTimer = nullptr;
  }
  setMenusTaskFast(false);
  nesFrameBuffer = nullptr;
  nesPadState = 0;
  InfoNES_Fin();
  running = false;

  if (gameScreen) {
    lv_obj_del(gameScreen);
    gameScreen = nullptr;
    canvas = displayFps = emulatorFps = nullptr;
  }
}

void RadioFcSim::emuTimerCb(lv_timer_t* timer)
{
  auto* self = static_cast<RadioFcSim*>(timer->user_data);
  if (!self || !self->running) return;

  // Keep emulated time independent of the slower SPI panel refresh.
  uint32_t now = lv_tick_get();
  const uint32_t elapsed = min(now - self->lastEmuTick, MAX_FRAME_BACKLOG_MS);
  self->lastEmuTick = now;
  // Pay back time lost to a slow display refresh or SD operation over several
  // callbacks. A bounded batch still leaves time for keys and screen updates.
  self->frameTime = min(self->frameTime + elapsed * NES_FRAMES_PER_SECOND,
                        MAX_FRAME_BACKLOG_MS * NES_FRAMES_PER_SECOND);
  uint32_t frames = min(self->frameTime / 1000, MAX_FRAMES_PER_TICK);
  self->frameTime -= frames * 1000;
  if (!frames) return;

  self->emulatedFrames += frames;
  self->updatePad();
  for (; frames > 1; --frames)
    InfoNES_CycleFrame(false);
  InfoNES_CycleFrame();

  // The true-colour canvas decoder retains a pointer to the live frame pixels.
  lv_obj_invalidate(self->canvas);

  if (now - self->lastSaveTick >= SAVE_RAM_INTERVAL_MS) {
    self->lastSaveTick = now;
    nesSaveRam();
  }

  const uint32_t fpsElapsed = now - self->fpsTick;
  if (fpsElapsed >= 1000) {
    const uint32_t emulated = self->emulatedFrames - self->previousEmulatedFrames;
    lv_label_set_text_fmt(self->displayFps, "LCD\n%u\nFPS",
                          unsigned((self->displayedFrames * 1000 + fpsElapsed / 2) / fpsElapsed));
    lv_label_set_text_fmt(self->emulatorFps, "NES\n%u\nFPS",
                          unsigned((emulated * 1000 + fpsElapsed / 2) / fpsElapsed));
    self->fpsTick = now;
    self->previousEmulatedFrames = self->emulatedFrames;
    self->displayedFrames = 0;
  }
}

void RadioFcSim::canvasDrawn(lv_event_t* event)
{
  auto* self = static_cast<RadioFcSim*>(lv_event_get_user_data(event));
  // A refresh can draw multiple clipped areas of the same frame.
  if (self->lastDrawnFrame != self->emulatedFrames) {
    self->lastDrawnFrame = self->emulatedFrames;
    ++self->displayedFrames;
  }
}

void RadioFcSim::updatePad()
{
  const int16_t x = anaIn(useRightStick ? 3 : 0) - RESX;
  const int16_t y = anaIn(useRightStick ? 2 : 1) - RESX;
  const bool active[InputCount] = {
      false,
      switchGetPosition(PA01_SWITCH_SE) == SWITCH_HW_DOWN,
      switchGetPosition(PA01_SWITCH_SF) == SWITCH_HW_DOWN,
      keysGetState(KEY_ENTER), keysGetState(KEY_PAGEUP), keysGetState(KEY_PAGEDN),
      keysGetState(KEY_MODEL),
      y > NES_STICK_DEADZONE, y < -NES_STICK_DEADZONE,
      x < -NES_STICK_DEADZONE, x > NES_STICK_DEADZONE};

  uint32_t pad = 0;
  for (size_t i = 0; i < fcSettings.mapping.size(); ++i) {
    if (active[fcSettings.mapping[i]]) pad |= 1u << i;
  }
  nesPadState = pad;
}

void RadioFcSim::checkEvents()
{
  if (returnPending) {
    returnPending = false;
    if (!nesSaveRam()) {
      new MessageDialog("FC Simulator", "Unable to save game to SD");
      return;
    }
    stopGame();
    body->clear();
    header->show();
    body->show();
    buildBody(body);
  } else if (startPending) {
    startPending = false;
    startGame();
  }
  Page::checkEvents();
}

void RadioFcSim::onEvent(event_t event)
{
  if (running) {
    // Game controls are polled separately. Only long RTN reaches navigation.
    if (event == EVT_KEY_LONG(KEY_EXIT))
      Page::onEvent(event);
    return;
  }
  Page::onEvent(event);
}

void RadioFcSim::onCancel()
{
  // Navigation between the game, list and tools requires a long RTN press.
}

void RadioFcSim::onLongPressRTN()
{
  killEvents(KEY_EXIT);
  if (running)
    returnPending = true;
  else
    closeWindow();
}

void RadioFcSim::onLongPressPGDN()
{
  if (!running) new FcControlsPage();
}

#endif  // PCBPA01
