#include <M5Unified.h>
#include <Preferences.h>
#include <math.h>
#include <stdarg.h>
#include "air_mouse_logic.h"
#include "ble_hid_mouse.h"

// Chain Captain BLE air mouse.
// Uses M5Unified remapped BMI270 axes from getImuData() (board X=-sensor Y,
// Y=-sensor X, Z=-sensor Z). Do not apply StickS3 transforms.
//
// Hold: screen up, top edge (+Y) pointing forward like a remote.

using air::Vec3;
static_assert(air::kLeft == kMouseBtnLeft && air::kRight == kMouseBtnRight &&
              air::kMiddle == kMouseBtnMiddle, "HID button masks must match");

static constexpr const char* kDeviceName = "Chain Captain Mouse";
static constexpr int kScreenW = 240;
static constexpr int kScreenH = 240;

static constexpr uint32_t kImuTargetHz = 200;
static constexpr uint32_t kUiPeriodMs = 120;
static constexpr uint32_t kSerialImuPeriodMs = 400;
static constexpr uint32_t kHidPeriodMs = 8;
static constexpr uint32_t kCalDurationMs = 1000;
static constexpr int kCalMaxAttempts = 4;

static M5Canvas canvas(&M5.Display);
static BleHidMouse mouse;
static air::Controls controls;
static air::Motion motion;
static air::PowerDoubleClick powerClick;

// M5PM1 button registers. Firmware owns PWR double-click so the LCD can show
// feedback; defaults are restored before the PM1 shutdown command.
static constexpr uint8_t kPm1Addr = 0x6E;
static constexpr uint8_t kPm1IrqStatus3 = 0x42;
static constexpr uint8_t kPm1BtnStatus = 0x48;
static constexpr uint8_t kPm1BtnCfg1 = 0x49;
static constexpr uint8_t kPm1BtnCfg2 = 0x4A;
static constexpr uint8_t kPm1FactoryCfg1 = 0x2A;
static constexpr uint8_t kPm1FactoryCfg2 = 0x00;
static constexpr uint8_t kPm1SingleResetDis = 0x01;
static constexpr uint8_t kPm1DoubleOffDis = 0x01;
static constexpr uint8_t kPm1DblMask = 0b11 << 5;
static constexpr uint8_t kPm1Dbl500ms = 0b10 << 5;
static constexpr uint8_t kPm1DblFactory = 0b01 << 5;
static constexpr int kPm1IrqPin = 14;
static constexpr uint32_t kPm1I2cHz = 100000;
static constexpr uint32_t kPowerOffHoldMs = 900;
static constexpr uint32_t kPm1RearmPeriodMs = 2000;
static constexpr uint32_t kPwrClickMinMs = 12;
static constexpr uint32_t kPwrClickMaxMs = 800;
static uint8_t pm1BtnCfg1 = kPm1FactoryCfg1;
static uint8_t pm1BtnCfg2 = kPm1FactoryCfg2;
static bool pm1BtnSaved = false;
static bool poweringOff = false;
static bool pm1PwrDown = false;
static uint32_t pm1PwrDownMs = 0;
static uint32_t lastPwrClickMs = 0;
static uint32_t lastPm1ArmMs = 0;

static bool imuReady = false;
static bool calibrated = false;
static bool calibrating = false;
static uint8_t calAttempt = 0;
static uint8_t calPercent = 0;

static Vec3 gyroBias = {0, 0, 0};
static Vec3 lastAccel = {0, 0, 1};
static Vec3 lastGyro = {0, 0, 0};
static uint32_t lastImuUs = 0;
static uint32_t lastHidMs = 0;
static uint32_t lastUiMs = 0;
static uint32_t lastSerialImuMs = 0;
static uint32_t imuSamples = 0;
static uint32_t imuHzWindowStart = 0;
static uint32_t imuHz = 0;

static int batteryPercent = -1;
static bool batteryCharging = false;
static uint32_t lastBatteryMs = 0;

static constexpr uint32_t kUiBtnHoldMs = 220;
static bool uiBtnSeen[3] = {false, false, false};
static uint32_t uiBtnLastMs[3] = {0, 0, 0};
static float uiRadarX = 0.0f;
static float uiRadarY = 0.0f;

namespace ui {

static constexpr uint16_t kBg          = lgfx::color565(10, 15, 24);
static constexpr uint16_t kTopBarBg    = lgfx::color565(15, 22, 35);
static constexpr uint16_t kCardBg      = lgfx::color565(19, 28, 43);
static constexpr uint16_t kCardBgDark  = lgfx::color565(13, 19, 31);
static constexpr uint16_t kBorder      = lgfx::color565(42, 58, 82);
static constexpr uint16_t kBorderHi    = lgfx::color565(64, 88, 120);
static constexpr uint16_t kKeycapBg    = lgfx::color565(28, 41, 61);
static constexpr uint16_t kKeycapBdr   = lgfx::color565(74, 100, 136);

static constexpr uint16_t kTextPrimary = lgfx::color565(232, 240, 248);
static constexpr uint16_t kTextMuted   = lgfx::color565(138, 156, 182);
static constexpr uint16_t kTextDim     = lgfx::color565(88, 106, 130);
static constexpr uint16_t kTextDark    = lgfx::color565(10, 16, 26);

static constexpr uint16_t kEmerald     = lgfx::color565(34, 211, 148);
static constexpr uint16_t kEmeraldDim  = lgfx::color565(16, 62, 52);
static constexpr uint16_t kCyan        = lgfx::color565(56, 189, 248);
static constexpr uint16_t kCyanDim     = lgfx::color565(16, 54, 78);
static constexpr uint16_t kAmber       = lgfx::color565(251, 191, 36);
static constexpr uint16_t kAmberDim    = lgfx::color565(70, 50, 16);
static constexpr uint16_t kCoral       = lgfx::color565(248, 113, 113);
static constexpr uint16_t kCoralDim    = lgfx::color565(72, 26, 32);

static void drawBluetoothGlyph(int cx, int cy, uint16_t color) {
  canvas.drawLine(cx, cy - 5, cx, cy + 5, color);
  canvas.drawLine(cx, cy - 5, cx + 3, cy - 2, color);
  canvas.drawLine(cx + 3, cy - 2, cx - 3, cy + 3, color);
  canvas.drawLine(cx, cy + 5, cx + 3, cy + 2, color);
  canvas.drawLine(cx + 3, cy + 2, cx - 3, cy - 3, color);
}

static void drawLightningBolt(int x, int y, uint16_t color) {
  canvas.fillTriangle(x + 5, y, x, y + 6, x + 4, y + 6, color);
  canvas.fillTriangle(x + 3, y + 5, x + 8, y + 5, x + 2, y + 12, color);
}

static void drawWarningTriangle(int cx, int cy, uint16_t accent, uint16_t fill) {
  canvas.fillTriangle(cx, cy - 13, cx - 15, cy + 12, cx + 15, cy + 12, fill);
  canvas.drawTriangle(cx, cy - 13, cx - 15, cy + 12, cx + 15, cy + 12, accent);
  canvas.fillRoundRect(cx - 1, cy - 5, 3, 9, 1, accent);
  canvas.fillCircle(cx, cy + 7, 1, accent);
}

static void drawLockIcon(int cx, int cy, uint16_t color, uint16_t fill) {
  canvas.drawCircle(cx, cy - 6, 6, color);
  canvas.drawCircle(cx, cy - 6, 5, color);
  canvas.fillRect(cx - 7, cy - 3, 15, 11, fill);
  canvas.fillRoundRect(cx - 9, cy - 3, 18, 13, 3, color);
  canvas.fillCircle(cx, cy + 2, 2, kTextDark);
  canvas.fillRect(cx - 1, cy + 3, 2, 4, kTextDark);
}

static void drawTopBar() {
  canvas.fillRect(0, 0, kScreenW, 32, kTopBarBg);
  canvas.drawFastHLine(0, 32, kScreenW, kBorder);

  const char* bleLabel = "OFFLINE";
  uint16_t bleAccent = kCoral;
  uint16_t bleFill = kCoralDim;
  if (mouse.isReady()) {
    bleLabel = "READY";
    bleAccent = kEmerald;
    bleFill = kEmeraldDim;
  } else if (mouse.isConnected()) {
    bleLabel = "PAIRING";
    bleAccent = kAmber;
    bleFill = kAmberDim;
  } else if (mouse.isAdvertising()) {
    bleLabel = "ADV";
    bleAccent = kCyan;
    bleFill = kCyanDim;
  }

  canvas.setFont(&fonts::DejaVu12);
  const int labelW = canvas.textWidth(bleLabel);
  const int pillW = labelW + 30;
  canvas.fillRoundRect(8, 5, pillW, 22, 11, bleFill);
  canvas.drawRoundRect(8, 5, pillW, 22, 11, bleAccent);
  drawBluetoothGlyph(19, 16, bleAccent);
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(bleAccent);
  canvas.drawString(bleLabel, 28, 16);

  // Right-aligned battery percentage and vector icon.
  char batBuf[8];
  if (batteryPercent >= 0) {
    snprintf(batBuf, sizeof(batBuf), "%d%%", batteryPercent);
  } else {
    snprintf(batBuf, sizeof(batBuf), "--%%");
  }
  canvas.setTextDatum(middle_right);
  canvas.setTextColor(kTextPrimary);
  canvas.drawString(batBuf, 232, 16);

  const int batX = 159;
  const int batY = 9;
  const int batW = 26;
  const int batH = 14;
  uint16_t fillCol = kEmerald;
  if (batteryPercent < 0) {
    fillCol = kTextDim;
  } else if (!batteryCharging && batteryPercent <= 15) {
    fillCol = kCoral;
  } else if (!batteryCharging && batteryPercent <= 35) {
    fillCol = kAmber;
  }
  const uint16_t frameCol = batteryCharging ? kEmerald : kTextMuted;
  canvas.fillRoundRect(batX, batY, batW, batH, 3, kBg);
  canvas.drawRoundRect(batX, batY, batW, batH, 3, frameCol);
  canvas.fillRect(batX + batW, batY + 4, 3, 6, frameCol);
  if (batteryPercent > 0) {
    int fillW = (22 * batteryPercent + 50) / 100;
    if (fillW < 2) fillW = 2;
    if (fillW > 22) fillW = 22;
    canvas.fillRoundRect(batX + 2, batY + 2, fillW, batH - 4, 2, fillCol);
  }
  if (batteryCharging) {
    drawLightningBolt(batX - 13, 10, kAmber);
  }
}

static void drawRadarCard(bool ready, bool frozen, bool scroll) {
  const int cardX = 8;
  const int cardY = 38;
  const int cardW = 130;
  const int cardH = 140;
  const int cx = 73;
  const int cy = 99;
  const int R = 49;

  uint16_t cardBorder = kBorderHi;
  if (!ready) cardBorder = kBorder;
  else if (frozen) cardBorder = kCyan;
  else if (scroll) cardBorder = kAmber;

  canvas.fillRoundRect(cardX, cardY, cardW, cardH, 12, kCardBg);
  canvas.drawRoundRect(cardX, cardY, cardW, cardH, 12, cardBorder);

  // Recessed circular dish with concentric range rings and crosshair.
  canvas.fillCircle(cx, cy, R, kCardBgDark);
  const uint16_t ringCol = frozen ? kCyanDim : (scroll ? kAmberDim : kBorder);
  const uint16_t outerRingCol = !ready ? kBorder : (frozen ? kCyan : (scroll ? kAmber : kBorderHi));
  canvas.drawCircle(cx, cy, R, outerRingCol);
  canvas.drawCircle(cx, cy, 32, ringCol);
  canvas.drawCircle(cx, cy, 15, ringCol);

  canvas.drawFastHLine(cx - R + 4, cy, (R - 4) * 2, ringCol);
  canvas.drawFastVLine(cx, cy - R + 4, (R - 4) * 2, ringCol);
  // Subtle cardinal ticks.
  canvas.drawFastVLine(cx, cy - R, 4, outerRingCol);
  canvas.drawFastVLine(cx, cy + R - 4, 4, outerRingCol);
  canvas.drawFastHLine(cx - R, cy, 4, outerRingCol);
  canvas.drawFastHLine(cx + R - 4, cy, 4, outerRingCol);

  if (!ready) {
    uiRadarX = 0.0f;
    uiRadarY = 0.0f;
    canvas.fillCircle(cx, cy, 16, kCardBg);
    canvas.drawCircle(cx, cy, 16, kBorder);
    canvas.fillRoundRect(cx - 6, cy - 7, 4, 14, 1, kTextDim);
    canvas.fillRoundRect(cx + 2, cy - 7, 4, 14, 1, kTextDim);
  } else if (frozen) {
    uiRadarX = 0.0f;
    uiRadarY = 0.0f;
    canvas.fillCircle(cx, cy, 20, kCyanDim);
    canvas.drawCircle(cx, cy, 20, kCyan);
    drawLockIcon(cx, cy + 1, kCyan, kCyanDim);
  } else if (scroll) {
    const float ty = motion.still ? 0.0f : fmaxf(-1.0f, fminf(1.0f, -motion.pitch / 60.0f));
    uiRadarX *= 0.4f;
    uiRadarY += (ty - uiRadarY) * 0.5f;
    canvas.fillRoundRect(cx - 10, cy - 38, 20, 76, 10, kAmberDim);
    canvas.drawRoundRect(cx - 10, cy - 38, 20, 76, 10, kAmber);

    const uint16_t upCol = (!motion.still && motion.pitch > 3.0f) ? kTextPrimary : kAmber;
    const uint16_t dnCol = (!motion.still && motion.pitch < -3.0f) ? kTextPrimary : kAmber;
    canvas.fillTriangle(cx, cy - 33, cx - 6, cy - 25, cx + 6, cy - 25, upCol);
    canvas.fillTriangle(cx, cy + 33, cx - 6, cy + 25, cx + 6, cy + 25, dnCol);

    const int thumbY = cy + static_cast<int>(lroundf(uiRadarY * 14.0f));
    canvas.fillCircle(cx, thumbY, 6, kAmber);
    canvas.fillCircle(cx, thumbY, 2, kTextPrimary);
  } else {
    float tx = 0.0f;
    float ty = 0.0f;
    if (!motion.still) {
      tx = -motion.yaw / 70.0f;
      ty = -motion.pitch / 70.0f;
      const float mag = sqrtf(tx * tx + ty * ty);
      if (mag > 1.0f) {
        tx /= mag;
        ty /= mag;
      }
    }
    uiRadarX += (tx - uiRadarX) * 0.45f;
    uiRadarY += (ty - uiRadarY) * 0.45f;
    if (fabsf(uiRadarX) < 0.01f) uiRadarX = 0.0f;
    if (fabsf(uiRadarY) < 0.01f) uiRadarY = 0.0f;

    const int dotX = cx + static_cast<int>(lroundf(uiRadarX * 37.0f));
    const int dotY = cy + static_cast<int>(lroundf(uiRadarY * 37.0f));
    const int dx = dotX - cx;
    const int dy = dotY - cy;
    const bool moving = (dx * dx + dy * dy) > 16;

    if (moving) {
      canvas.drawLine(cx, cy, dotX, dotY, kEmeraldDim);
      canvas.fillCircle(dotX, dotY, 9, kEmeraldDim);
      canvas.fillCircle(dotX, dotY, 5, kEmerald);
      canvas.fillCircle(dotX, dotY, 2, kTextPrimary);
    } else {
      canvas.fillCircle(cx, cy, 8, kEmeraldDim);
      canvas.fillCircle(cx, cy, 4, kEmerald);
    }
  }

  // Bottom corner micro-badges inside radar card: CAL OK and sampling Hz.
  canvas.setFont(&fonts::DejaVu9);
  canvas.fillCircle(17, 165, 2, kEmerald);
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(kEmerald);
  canvas.drawString("CAL OK", 23, 165);

  char hzBuf[12];
  snprintf(hzBuf, sizeof(hzBuf), "%luHz", (unsigned long)imuHz);
  canvas.setTextDatum(middle_right);
  canvas.setTextColor(kTextMuted);
  canvas.drawString(hzBuf, 130, 165);
}

static void drawRightPanel(bool ready, bool frozen, bool scroll, uint32_t now) {
  const int x = 144;
  const int w = 88;

  // 1) Mode status pill card (y = 38..72)
  const char* modeLabel = "LIVE";
  uint16_t modeAccent = kEmerald;
  uint16_t modeFill = kEmeraldDim;
  if (!ready) {
    modeLabel = "PAUSED";
    modeAccent = kTextMuted;
    modeFill = kCardBg;
  } else if (frozen) {
    modeLabel = "FROZEN";
    modeAccent = kCyan;
    modeFill = kCyanDim;
  } else if (scroll) {
    modeLabel = "SCROLL";
    modeAccent = kAmber;
    modeFill = kAmberDim;
  }
  canvas.fillRoundRect(x, 38, w, 34, 10, modeFill);
  canvas.drawRoundRect(x, 38, w, 34, 10, ready ? modeAccent : kBorder);
  canvas.setFont(&fonts::DejaVu12);
  const int modeW = canvas.textWidth(modeLabel);
  const int groupW = 11 + modeW;
  const int startX = x + (w - groupW) / 2;
  canvas.fillCircle(startX + 3, 55, 3, modeAccent);
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(modeAccent);
  canvas.drawString(modeLabel, startX + 11, 55);

  // 2) Sensitivity card with 8-segment step gauge (y = 78..130)
  canvas.fillRoundRect(x, 78, w, 52, 10, kCardBg);
  canvas.drawRoundRect(x, 78, w, 52, 10, kBorder);

  canvas.setFont(&fonts::DejaVu9);
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(kTextMuted);
  canvas.drawString("SENS", x + 8, 89);

  char sensBuf[8];
  snprintf(sensBuf, sizeof(sensBuf), "S%u", controls.sensitivity);
  canvas.setFont(&fonts::DejaVu12);
  canvas.setTextDatum(middle_right);
  canvas.setTextColor(kCyan);
  canvas.drawString(sensBuf, x + w - 8, 89);

  for (uint8_t i = 0; i < air::kSensMax; ++i) {
    const int bx = x + 9 + i * 9;
    const int bh = 8 + i;
    const int by = 123 - bh;
    const bool on = (i < controls.sensitivity);
    if (on) {
      canvas.fillRoundRect(bx, by, 7, bh, 2, kCyan);
    } else {
      canvas.fillRoundRect(bx, by, 7, bh, 2, kCardBgDark);
      canvas.drawRoundRect(bx, by, 7, bh, 2, kBorder);
    }
  }

  // 3) Real-time L / M / R button lamps (y = 136..178)
  canvas.fillRoundRect(x, 136, w, 42, 10, kCardBg);
  canvas.drawRoundRect(x, 136, w, 42, 10, kBorder);
  canvas.setFont(&fonts::DejaVu9);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(kTextMuted);
  canvas.drawString("BUTTONS", x + w / 2, 145);

  const uint8_t curBtns = controls.buttons();
  const char* btnLabels[3] = {"L", "M", "R"};
  const uint8_t btnMasks[3] = {air::kLeft, air::kMiddle, air::kRight};
  const uint16_t btnColors[3] = {kEmerald, kCyan, kAmber};
  for (int i = 0; i < 3; ++i) {
    const bool latched = uiBtnSeen[i] && (now - uiBtnLastMs[i] < kUiBtnHoldMs);
    const bool active = ((curBtns & btnMasks[i]) != 0) || latched;
    const int bx = x + 8 + i * 25;
    if (active) {
      canvas.fillRoundRect(bx, 154, 22, 18, 5, btnColors[i]);
      canvas.setTextColor(kTextDark);
    } else {
      canvas.fillRoundRect(bx, 154, 22, 18, 5, kCardBgDark);
      canvas.drawRoundRect(bx, 154, 22, 18, 5, kBorder);
      canvas.setTextColor(kTextDim);
    }
    canvas.drawString(btnLabels[i], bx + 11, 163);
  }
}

static void drawCalibrationCard() {
  const int cardX = 8;
  const int cardY = 38;
  const int cardW = 224;
  const int cardH = 140;

  if (calibrating) {
    canvas.fillRoundRect(cardX, cardY, cardW, cardH, 12, kCardBg);
    canvas.drawRoundRect(cardX, cardY, cardW, cardH, 12, kAmber);

    canvas.fillRoundRect(74, 46, 92, 18, 9, kAmberDim);
    canvas.drawRoundRect(74, 46, 92, 18, 9, kAmber);
    canvas.setFont(&fonts::DejaVu9);
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(kAmber);
    canvas.drawString("CALIBRATING", 120, 55);

    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(kTextPrimary);
    canvas.drawString("Hold Still", 120, 82);

    canvas.setFont(&fonts::DejaVu9);
    canvas.setTextColor(kTextMuted);
    canvas.drawString("Keep device flat & steady", 120, 104);

    // Smooth rounded progress bar.
    canvas.fillRoundRect(24, 120, 192, 16, 8, kCardBgDark);
    canvas.drawRoundRect(24, 120, 192, 16, 8, kBorder);
    const uint8_t pct = calPercent > 100 ? 100 : calPercent;
    if (pct > 0) {
      int fillW = (188 * pct) / 100;
      if (fillW < 12) fillW = 12;
      const uint16_t barCol = (pct >= 95) ? kEmerald : kAmber;
      canvas.fillRoundRect(26, 122, fillW, 12, 6, barCol);
    }

    char attemptBuf[20];
    snprintf(attemptBuf, sizeof(attemptBuf), "Attempt %u/%d", calAttempt, kCalMaxAttempts);
    canvas.setFont(&fonts::DejaVu12);
    canvas.setTextDatum(middle_left);
    canvas.setTextColor(kTextMuted);
    canvas.drawString(attemptBuf, 24, 155);

    char pctBuf[8];
    snprintf(pctBuf, sizeof(pctBuf), "%u%%", pct);
    canvas.setTextDatum(middle_right);
    canvas.setTextColor(kAmber);
    canvas.drawString(pctBuf, 216, 155);
    return;
  }

  if (!imuReady) {
    canvas.fillRoundRect(cardX, cardY, cardW, cardH, 12, kCardBg);
    canvas.drawRoundRect(cardX, cardY, cardW, cardH, 12, kCoral);
    drawWarningTriangle(120, 62, kCoral, kCoralDim);

    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(kCoral);
    canvas.drawString("IMU NOT FOUND", 120, 98);

    canvas.setFont(&fonts::DejaVu12);
    canvas.setTextColor(kTextMuted);
    canvas.drawString("Check sensor & reboot", 120, 126);

    canvas.setFont(&fonts::DejaVu9);
    canvas.setTextColor(kTextDim);
    canvas.drawString("Motion disabled", 120, 154);
    return;
  }

  // !calibrated (either CAL FAILED or initial pre-calibration frame).
  const bool failed = (calAttempt > 0);
  const uint16_t accent = failed ? kCoral : kAmber;
  const uint16_t fill = failed ? kCoralDim : kAmberDim;
  canvas.fillRoundRect(cardX, cardY, cardW, cardH, 12, kCardBg);
  canvas.drawRoundRect(cardX, cardY, cardW, cardH, 12, accent);
  drawWarningTriangle(120, 61, accent, fill);

  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(accent);
  canvas.drawString(failed ? "CAL FAILED" : "CALIBRATION", 120, 96);

  canvas.setFont(&fonts::DejaVu12);
  canvas.setTextColor(kTextMuted);
  canvas.drawString(failed ? "Too much movement" : "Preparing gyro...", 120, 121);

  canvas.fillRoundRect(50, 140, 140, 24, 12, fill);
  canvas.drawRoundRect(50, 140, 140, 24, 12, accent);
  canvas.setTextColor(kTextPrimary);
  canvas.drawString(failed ? "Hold OK+NEXT" : "Hold Still", 120, 152);
}

static void drawSensitivityCard() {
  canvas.fillRoundRect(8, 38, 224, 140, 12, kCardBg);
  canvas.drawRoundRect(8, 38, 224, 140, 12, kCyan);

  canvas.setFont(&fonts::DejaVu12);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(kCyan);
  canvas.drawString("SENSITIVITY", 120, 52);

  char numBuf[4];
  snprintf(numBuf, sizeof(numBuf), "%u", controls.sensitivity);
  canvas.setFont(&fonts::FreeSansBold18pt7b);
  canvas.setTextDatum(middle_right);
  canvas.setTextColor(kTextPrimary);
  canvas.drawString(numBuf, 117, 83);

  canvas.setFont(&fonts::FreeSansBold9pt7b);
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(kTextMuted);
  canvas.drawString("/ 8", 122, 88);

  const char* speedDesc = "Normal";
  uint16_t speedCol = kEmerald;
  uint16_t speedFill = kEmeraldDim;
  if (controls.sensitivity <= 2) {
    speedDesc = "Slow";
    speedCol = kCyan;
    speedFill = kCyanDim;
  } else if (controls.sensitivity >= 6) {
    speedDesc = "Fast";
    speedCol = kAmber;
    speedFill = kAmberDim;
  }

  canvas.fillRoundRect(80, 102, 80, 20, 10, speedFill);
  canvas.drawRoundRect(80, 102, 80, 20, 10, speedCol);
  canvas.setFont(&fonts::DejaVu12);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(speedCol);
  canvas.drawString(speedDesc, 120, 112);

  // 8 bold ascending step bars spanning x = 26..213.
  for (uint8_t i = 0; i < air::kSensMax; ++i) {
    const int bx = 26 + i * 24;
    const int bh = 12 + i * 3;
    const int by = 168 - bh;
    const bool on = (i < controls.sensitivity);
    const bool isCurrent = (i + 1 == controls.sensitivity);
    if (on) {
      canvas.fillRoundRect(bx, by, 19, bh, 3, kCyan);
      if (isCurrent) {
        canvas.drawRoundRect(bx, by, 19, bh, 3, kTextPrimary);
      }
    } else {
      canvas.fillRoundRect(bx, by, 19, bh, 3, kCardBgDark);
      canvas.drawRoundRect(bx, by, 19, bh, 3, kBorder);
    }
  }
}

static void drawKeycap(int cx, int y, int w, int h, const char* label) {
  const int x = cx - w / 2;
  canvas.fillRoundRect(x, y, w, h, 4, kKeycapBg);
  canvas.drawRoundRect(x, y, w, h, 4, kKeycapBdr);
  canvas.setFont(&fonts::DejaVu9);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(kTextPrimary);
  canvas.drawString(label, cx, y + h / 2);
}

static void drawFooterBar() {
  canvas.fillRoundRect(8, 184, 224, 52, 10, kTopBarBg);
  canvas.drawRoundRect(8, 184, 224, 52, 10, kBorder);

  if (controls.adjusting) {
    canvas.setFont(&fonts::DejaVu12);
    canvas.setTextDatum(middle_center);

    // PREV -
    canvas.fillRoundRect(14, 194, 64, 32, 8, kKeycapBg);
    canvas.drawRoundRect(14, 194, 64, 32, 8, kKeycapBdr);
    canvas.setTextColor(kCyan);
    canvas.drawString("PREV -", 46, 210);

    // OK Save
    canvas.fillRoundRect(84, 194, 72, 32, 8, kEmeraldDim);
    canvas.drawRoundRect(84, 194, 72, 32, 8, kEmerald);
    canvas.setTextColor(kEmerald);
    canvas.drawString("OK Save", 120, 210);

    // NEXT +
    canvas.fillRoundRect(162, 194, 64, 32, 8, kKeycapBg);
    canvas.drawRoundRect(162, 194, 64, 32, 8, kKeycapBdr);
    canvas.setTextColor(kCyan);
    canvas.drawString("NEXT +", 194, 210);
    return;
  }

  // Normal key hints: 3 rounded keycap columns + bottom combo line.
  drawKeycap(44, 188, 28, 13, "OK");
  drawKeycap(118, 188, 38, 13, "NEXT");
  drawKeycap(193, 188, 38, 13, "PREV");

  canvas.setFont(&fonts::DejaVu9);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(kTextMuted);
  canvas.drawString("Left/Drag", 44, 209);
  canvas.drawString("Right/Scroll", 118, 209);
  canvas.drawString("Freeze/Mid", 193, 209);

  canvas.drawFastHLine(16, 217, 208, kBorder);
  canvas.setTextColor(kTextDim);
  canvas.drawString("OK+NEXT Cal  PREV+NEXT Sens", 120, 227);
}

static void drawPowerOffCard() {
  canvas.fillSprite(kBg);
  canvas.fillRoundRect(16, 56, 208, 128, 16, kCardBg);
  canvas.drawRoundRect(16, 56, 208, 128, 16, kCoral);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(kCoral);
  canvas.drawString("POWER OFF", 120, 104);
  canvas.setFont(&fonts::DejaVu12);
  canvas.setTextColor(kTextMuted);
  canvas.drawString("Click PWR to turn on", 120, 140);
}

}  // namespace ui

static void logLine(const char* format, ...) {
  if (!Serial) return;
  char line[192];
  va_list args;
  va_start(args, format);
  const int size = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (size > 0 && size < (int)sizeof(line) && Serial.availableForWrite() >= size) {
    Serial.write(reinterpret_cast<const uint8_t*>(line), size);
  }
}

static const char* bleStatus() {
  if (mouse.isReady()) return "BLE ready";
  if (mouse.isConnected()) return "BLE pairing / waiting HID";
  return mouse.isAdvertising() ? "BLE advertising" : "BLE offline";
}

static bool ensureImuReady() {
  if (M5.Imu.isEnabled()) {
    return true;
  }
  for (int retry = 0; retry < 8; ++retry) {
    logLine("IMU begin retry %d\n", retry + 1);
    if (M5.Imu.begin(&M5.In_I2C, M5.getBoard())) {
      return true;
    }
    delay(200);
  }
  return false;
}

static bool raiseImuOdr() {
  auto* sensor = M5.Imu.getImuInstancePtr(0);
  if (sensor == nullptr) {
    return false;
  }
  // BMI270 ACC_CONF / GYR_CONF: 200 Hz, normal bandwidth, performance mode.
  // Keep +/-8 g and +/-2000 dps so M5Unified conversion factors stay valid.
  const bool accOk = sensor->writeRegister8(0x40, 0xA9);
  const bool gyrOk = sensor->writeRegister8(0x42, 0xA9);
  delay(5);
  const uint8_t acc = sensor->readRegister8(0x40);
  const uint8_t gyr = sensor->readRegister8(0x42);
  logLine("IMU ODR set acc=0x%02X gyr=0x%02X ok=%d/%d target=%uHz\n", acc, gyr,
          accOk ? 1 : 0, gyrOk ? 1 : 0, (unsigned)kImuTargetHz);
  return accOk && gyrOk;
}

static bool sampleImu(Vec3* accel, Vec3* gyro) {
  if (!(M5.Imu.update() & m5::IMU_Class::sensor_mask_gyro)) {
    return false;
  }
  const auto data = M5.Imu.getImuData();
  accel->x = data.accel.x;
  accel->y = data.accel.y;
  accel->z = data.accel.z;
  gyro->x = data.gyro.x;
  gyro->y = data.gyro.y;
  gyro->z = data.gyro.z;
  lastAccel = *accel;
  lastGyro = *gyro;
  return true;
}

static void drawUi() {
  const uint32_t now = millis();
  canvas.fillSprite(ui::kBg);
  ui::drawTopBar();
  if (calibrating) {
    ui::drawCalibrationCard();
  } else if (controls.adjusting) {
    ui::drawSensitivityCard();
  } else if (!imuReady || !calibrated) {
    ui::drawCalibrationCard();
  } else {
    const bool ready = mouse.isReady();
    ui::drawRadarCard(ready, controls.frozen, controls.scroll);
    ui::drawRightPanel(ready, controls.frozen, controls.scroll, now);
  }
  ui::drawFooterBar();
  canvas.pushSprite(0, 0);
}

static void serviceCalibration() {
  mouse.update();
  // A+B cancelled any drag before entering calibration. Keep retrying a
  // rejected release even if the normal loop is paused for several attempts.
  if (mouse.isReady() && controls.needsButtonReport(mouse.buttons())) {
    mouse.sendButtons(0);
  }
  M5.update();
  servicePowerKey();
}

static bool runCalibrationAttempt(uint8_t attempt) {
  calibrating = true;
  calAttempt = attempt;
  calPercent = 0;
  logLine("calibration start attempt %u, hold still\n", attempt);
  drawUi();

  Vec3 gyroSum = {0, 0, 0};
  Vec3 gyroSq = {0, 0, 0};
  float accNormSum = 0;
  float accNormSq = 0;
  uint32_t samples = 0;
  const uint32_t start = millis();
  uint32_t lastDraw = start;

  while (millis() - start < kCalDurationMs) {
    serviceCalibration();
    Vec3 acc, gyro;
    if (sampleImu(&acc, &gyro)) {
      gyroSum.x += gyro.x;
      gyroSum.y += gyro.y;
      gyroSum.z += gyro.z;
      gyroSq.x += gyro.x * gyro.x;
      gyroSq.y += gyro.y * gyro.y;
      gyroSq.z += gyro.z * gyro.z;
      const float n = air::length(acc);
      accNormSum += n;
      accNormSq += n * n;
      ++samples;
    }
    const uint32_t now = millis();
    calPercent = static_cast<uint8_t>(((now - start) * 100) / kCalDurationMs);
    if (now - lastDraw >= 80) {
      lastDraw = now;
      drawUi();
    }
    delay(1);
  }

  calibrating = false;
  if (samples < air::kCalMinSamples) {
    logLine("calibration attempt %u failed: samples=%lu\n", attempt, (unsigned long)samples);
    return false;
  }

  const float inv = 1.0f / static_cast<float>(samples);
  const Vec3 gyroMean = {gyroSum.x * inv, gyroSum.y * inv, gyroSum.z * inv};
  const Vec3 gyroVar = {fmaxf(0.0f, gyroSq.x * inv - gyroMean.x * gyroMean.x),
                        fmaxf(0.0f, gyroSq.y * inv - gyroMean.y * gyroMean.y),
                        fmaxf(0.0f, gyroSq.z * inv - gyroMean.z * gyroMean.z)};
  const float gyroStd = sqrtf(gyroVar.x + gyroVar.y + gyroVar.z);
  const float accMean = accNormSum * inv;
  const float accStd = sqrtf(fmaxf(0.0f, accNormSq * inv - accMean * accMean));
  logLine(
      "calibration attempt %u samples=%lu gyroStd=%.3f accStd=%.3f |g|=%.3f bias=%.3f,%.3f,%.3f\n",
      attempt, (unsigned long)samples, gyroStd, accStd, accMean, gyroMean.x, gyroMean.y,
      gyroMean.z);

  if (!air::validCalibration(samples, gyroMean, gyroStd, accMean, accStd)) {
    logLine("calibration motion too large\n");
    return false;
  }

  gyroBias = gyroMean;
  calibrated = true;
  logLine("calibration done bias gx=%.3f gy=%.3f gz=%.3f\n", gyroBias.x, gyroBias.y,
          gyroBias.z);
  return true;
}

static void calibrateGyro() {
  calibrated = false;
  motion = air::Motion{};
  imuSamples = imuHz = 0;

  for (uint8_t attempt = 1; attempt <= kCalMaxAttempts; ++attempt) {
    if (runCalibrationAttempt(attempt)) break;
    if (attempt < kCalMaxAttempts) {
      const uint32_t pause = millis();
      while (millis() - pause < 250) {
        serviceCalibration();
        delay(1);
      }
    }
  }

  if (!calibrated) logLine("calibration failed; motion disabled, hold A+B to retry\n");
  drawUi();
  lastImuUs = micros();
  imuHzWindowStart = millis();
}

static void emitHid() {
  const bool ready = mouse.isReady();
  if (!ready || !controls.canMove(calibrated)) motion.clear();
  if (!ready) return;
  const uint32_t now = millis();
  const uint8_t buttons = controls.buttons();
  const bool changed = controls.needsButtonReport(mouse.buttons());
  if (!changed && now - lastHidMs < kHidPeriodMs) return;
  lastHidMs = now;
  const int8_t dx = air::takeHid(motion.x);
  const int8_t dy = air::takeHid(motion.y);
  const int8_t wheel = air::takeHid(motion.wheel);
  if (changed || dx || dy || wheel) {
    mouse.send(buttons, dx, dy, wheel);
  }
}

static void updateBattery() {
  lastBatteryMs = millis();
  batteryPercent = M5.Power.getBatteryLevel();
  batteryCharging = (M5.Power.getChargeState() == m5::charge_state_t::charging);
  if (batteryPercent >= 0) {
    if (batteryPercent > 100) batteryPercent = 100;
    mouse.setBatteryLevel(static_cast<uint8_t>(batteryPercent));
  }
}

static bool readPm1(uint8_t reg, uint8_t* value) {
  return M5.In_I2C.readRegister(kPm1Addr, reg, value, 1, kPm1I2cHz);
}

static bool writePm1(uint8_t reg, uint8_t value) {
  return M5.In_I2C.writeRegister8(kPm1Addr, reg, value, kPm1I2cHz);
}

static void snapshotPm1Baseline(uint8_t cfg1, uint8_t cfg2) {
  // Firmware ownership bits are not factory defaults. A later boot must not
  // save an already-modified PM1 config and then restore that modified value.
  const bool leftover = (cfg1 & kPm1SingleResetDis) || (cfg2 & kPm1DoubleOffDis);
  pm1BtnCfg1 = static_cast<uint8_t>(cfg1 & ~kPm1SingleResetDis);
  pm1BtnCfg2 = static_cast<uint8_t>(cfg2 & ~kPm1DoubleOffDis);
  if (leftover && (pm1BtnCfg1 & kPm1DblMask) == kPm1Dbl500ms) {
    pm1BtnCfg1 = static_cast<uint8_t>((pm1BtnCfg1 & ~kPm1DblMask) | kPm1DblFactory);
  }
  if (pm1BtnCfg1 == 0 && pm1BtnCfg2 == 0) {
    pm1BtnCfg1 = kPm1FactoryCfg1;
    pm1BtnCfg2 = kPm1FactoryCfg2;
  }
  pm1BtnSaved = true;
}

static bool configurePm1PowerButton(bool firmwareOwns) {
  uint8_t cfg1 = 0;
  uint8_t cfg2 = 0;
  if (!readPm1(kPm1BtnCfg1, &cfg1) || !readPm1(kPm1BtnCfg2, &cfg2)) return false;
  if (firmwareOwns) {
    snapshotPm1Baseline(cfg1, cfg2);
    // Single-click must not reset, otherwise the second click never arrives.
    // 500 ms matches kPowerDoubleClickMs (PM1 DBL bits 10 = 500 ms).
    cfg1 = static_cast<uint8_t>((cfg1 | kPm1SingleResetDis) & ~kPm1DblMask | kPm1Dbl500ms);
    cfg2 = static_cast<uint8_t>(cfg2 | kPm1DoubleOffDis);
  } else if (pm1BtnSaved) {
    cfg1 = pm1BtnCfg1;
    cfg2 = pm1BtnCfg2;
  } else {
    cfg1 = kPm1FactoryCfg1;
    cfg2 = kPm1FactoryCfg2;
  }
  return writePm1(kPm1BtnCfg1, cfg1) && writePm1(kPm1BtnCfg2, cfg2);
}

static bool armPm1PowerIrq() {
  // Chain Captain routes PM1 G1 (IRQOUT) to ESP32 GPIO14. If no PM1 GPIO is
  // configured as IRQ, the chip auto-clears IRQ Status 3 and BtnPWR clicks vanish.
  auto& pm1 = M5.Power.M5pm1;
  bool ok = pm1.setGPIOMode(m5::M5PM1_Class::gpio1, m5::M5PM1_Class::output);
  ok = pm1.setGPIODrive(m5::M5PM1_Class::gpio1, m5::M5PM1_Class::push_pull) && ok;
  ok = pm1.setGPIOPull(m5::M5PM1_Class::gpio1, m5::M5PM1_Class::pull_up) && ok;
  ok = pm1.setGPIOOutput(m5::M5PM1_Class::gpio1, true) && ok;
  ok = pm1.setGPIOFunction(m5::M5PM1_Class::gpio1, m5::M5PM1_Class::irq) && ok;
  pinMode(kPm1IrqPin, INPUT_PULLUP);
  return ok;
}

static bool pollPm1PwrClicked() {
  uint8_t status = 0;
  if (!readPm1(kPm1BtnStatus, &status)) return false;
  const bool pressed = (status & 0x01) != 0;
  const uint32_t now = millis();
  bool clicked = false;
  if (pressed && !pm1PwrDown) {
    pm1PwrDownMs = now;
  } else if (!pressed && pm1PwrDown) {
    const uint32_t held = now - pm1PwrDownMs;
    clicked = held >= kPwrClickMinMs && held < kPwrClickMaxMs;
  }
  pm1PwrDown = pressed;
  return clicked;
}

static bool readPwrClicked() {
  const bool m5Clicked = M5.BtnPWR.wasClicked();
  const bool rawClicked = pollPm1PwrClicked();
  const uint32_t now = millis();
  bool clicked = m5Clicked;
  if (!clicked && rawClicked && (lastPwrClickMs == 0 || now - lastPwrClickMs > 40)) {
    clicked = true;
  }
  if (clicked) lastPwrClickMs = now;
  return clicked;
}

static void logPm1PowerState(const char* tag) {
  uint8_t cfg1 = 0;
  uint8_t cfg2 = 0;
  uint8_t irq3 = 0;
  uint8_t btn = 0;
  const bool cfgOk = readPm1(kPm1BtnCfg1, &cfg1) && readPm1(kPm1BtnCfg2, &cfg2);
  readPm1(kPm1IrqStatus3, &irq3);
  readPm1(kPm1BtnStatus, &btn);
  logLine("%s PM1 cfg1=0x%02X cfg2=0x%02X irq3=0x%02X btn=0x%02X wake=0x%02X saved=0x%02X/0x%02X ok=%d\n",
          tag, cfg1, cfg2, irq3, btn, M5.Power.M5pm1.getWakeSource(), pm1BtnCfg1, pm1BtnCfg2,
          cfgOk ? 1 : 0);
}

static void recoverFromUsbKeepAlive() {
  logLine("USB keep-alive: waiting for PWR to restart\n");
  M5.Display.sleep();

  // Drop the remainder of the shutdown gesture before watching for a new press.
  uint32_t releasedAt = 0;
  while (true) {
    uint8_t status = 0;
    const bool pressed = readPm1(kPm1BtnStatus, &status) && (status & 0x01);
    if (!pressed) {
      if (releasedAt == 0) releasedAt = millis();
      if (millis() - releasedAt >= 40) break;
    } else {
      releasedAt = 0;
    }
    delay(10);
  }

  bool down = false;
  uint32_t downMs = 0;
  uint8_t clicks = 0;
  uint32_t lastClickMs = 0;
  while (true) {
    uint8_t status = 0;
    if (readPm1(kPm1BtnStatus, &status)) {
      const bool pressed = (status & 0x01) != 0;
      const uint32_t now = millis();
      if (pressed && !down) {
        downMs = now;
      } else if (!pressed && down) {
        const uint32_t held = now - downMs;
        if (held >= kPwrClickMinMs && held < kPwrClickMaxMs) {
          if (clicks && now - lastClickMs <= air::kPowerDoubleClickMs) {
            logLine("USB keep-alive: PWR double-click, shutting down again\n");
            configurePm1PowerButton(false);
            M5.Power.M5pm1.powerOff();
            clicks = 0;
          } else {
            clicks = 1;
            lastClickMs = now;
          }
        }
      }
      down = pressed;
      if (clicks && !down && millis() - lastClickMs > air::kPowerDoubleClickMs) {
        logLine("USB keep-alive: PWR click, restarting\n");
        ESP.restart();
      }
    }
    delay(10);
  }
}

static void requestPowerOff() {
  if (poweringOff) return;
  poweringOff = true;
  logLine("power off: PWR double-click\n");
  if (mouse.isReady()) mouse.sendButtons(0);
  if (canvas.getBuffer()) {
    ui::drawPowerOffCard();
    canvas.pushSprite(0, 0);
  } else {
    M5.Display.fillScreen(TFT_BLACK);
    M5.Display.setTextDatum(middle_center);
    M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);
    M5.Display.drawString("POWER OFF", kScreenW / 2, kScreenH / 2);
  }
  delay(kPowerOffHoldMs);
  configurePm1PowerButton(false);
  // Use the PM1 shutdown command directly. M5.Power.powerOff() also enters
  // ESP deep sleep, which USB can leave stranded with no PWR wake source.
  for (int retry = 0; retry < 3; ++retry) {
    if (M5.Power.M5pm1.powerOff()) break;
    delay(10);
  }
  delay(200);
  recoverFromUsbKeepAlive();
}

static void servicePowerKey() {
  if (poweringOff) return;
  // M5.update() already consumed getPekPress(); the double-click flag remains.
  const bool hardwareDouble = M5.Power.M5pm1.wasPekDoubleClicked();
  if (powerClick.update(millis(), readPwrClicked(), hardwareDouble)) {
    requestPowerOff();
  }
}

static void rearmPm1PowerKey(uint32_t now) {
  if (now - lastPm1ArmMs < kPm1RearmPeriodMs) return;
  lastPm1ArmMs = now;
  armPm1PowerIrq();
  configurePm1PowerButton(true);
}

void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_MODE && ARDUINO_USB_CDC_ON_BOOT
  // HWCDC 3.3.10 can wait 20 x 100 ms when USB is plugged in but unread.
  // Zero means zero ticks for the TX mutex and each bounded ring-buffer try.
  Serial.setTxTimeoutMs(0);
#endif
  logLine("ChainCaptainAirMouse boot\n");

  auto cfg = M5.config();
  cfg.serial_baudrate = 0;
  cfg.fallback_board = m5::board_t::board_M5ChainCaptain;
  cfg.internal_spk = false;
  cfg.internal_mic = false;
  M5.begin(cfg);
  if (!armPm1PowerIrq()) {
    logLine("PM1 IRQ arm failed; PWR clicks will use button-status polling\n");
  }
  if (!configurePm1PowerButton(true)) {
    logLine("PM1 power-key config failed; hardware double-click may still power off\n");
  }
  lastPm1ArmMs = millis();
  logPm1PowerState("boot");

  logLine("board=%d display=%dx%d psram=%u\n", (int)M5.getBoard(), M5.Display.width(),
          M5.Display.height(), (unsigned)ESP.getPsramSize());

  if (M5.Display.getBoard() != m5::board_t::board_M5ChainCaptain) {
    M5.Display.init();
  }
  M5.Display.setRotation(0);
  M5.Display.setBrightness(140);

  canvas.setColorDepth(16);
  canvas.setPsram(true);
  if (!canvas.createSprite(kScreenW, kScreenH)) {
    logLine("sprite alloc failed\n");
    M5.Display.fillScreen(TFT_RED);
    configurePm1PowerButton(false);
    return;
  }

  imuReady = ensureImuReady();
  logLine("imu ready: %s type=%d\n", imuReady ? "yes" : "no", (int)M5.Imu.getType());
  if (imuReady) {
    M5.Imu.setCalibration(0, 0, 0);
    raiseImuOdr();
  }

  Preferences prefs;
  if (prefs.begin("airmouse", true)) {
    const uint8_t saved = prefs.getUChar("sens", air::kSensDefault);
    prefs.end();
    if (saved >= air::kSensMin && saved <= air::kSensMax) controls.sensitivity = saved;
  }

  updateBattery();
  drawUi();  // First frame before BLE so the panel DMA keeps internal RAM.

  mouse.begin(kDeviceName);

  if (imuReady) {
    calibrateGyro();
  } else {
    logLine("IMU init failure\n");
  }

  logLine("setup complete: %s\n", bleStatus());
  logPm1PowerState("setup");
}

void loop() {
  if (!canvas.getBuffer()) {
    delay(100);
    return;
  }
  // update() may immediately restore readiness with a neutral report.
  // Observe the not-ready state first so an old drag cannot cross sessions.
  const bool wasReady = mouse.isReady();
  mouse.update();
  M5.update();
  servicePowerKey();
  if (poweringOff) return;
  rearmPm1PowerKey(millis());
  const bool wasScrolling = controls.scroll;
  // Physical PREV is BtnB and NEXT is BtnC. Pass NEXT as the right/scroll
  // button and PREV as freeze, so the two side-key functions are swapped.
  const bool recalibrate = controls.update(millis(), M5.BtnA.isPressed(), M5.BtnC.isPressed(),
                                           M5.BtnB.isPressed(), wasReady && mouse.isReady());
  if (controls.sensDirty) {
    controls.sensDirty = false;
    Preferences prefs;
    if (prefs.begin("airmouse", false)) {
      prefs.putUChar("sens", controls.sensitivity);
      prefs.end();
    }
  }
  if (wasScrolling != controls.scroll) motion.clear();
  if (recalibrate && imuReady) {
    emitHid();
    calibrateGyro();
    return;
  }

  Vec3 acc, gyro;
  if (imuReady && sampleImu(&acc, &gyro)) {
    ++imuSamples;
    const uint32_t nowUs = micros();
    const Vec3 omega = {gyro.x - gyroBias.x, gyro.y - gyroBias.y, gyro.z - gyroBias.z};
    motion.sample(acc, omega, nowUs - lastImuUs, controls.canMove(calibrated), controls.scroll,
                  air::pixelsPerDegree(controls.sensitivity));
    lastImuUs = nowUs;
  }

  emitHid();

  const uint32_t now = millis();
  const uint8_t activeBtns = controls.buttons();
  static constexpr uint8_t kBtnMasks[3] = {air::kLeft, air::kMiddle, air::kRight};
  for (int i = 0; i < 3; ++i) {
    if (activeBtns & kBtnMasks[i]) {
      uiBtnSeen[i] = true;
      uiBtnLastMs[i] = now;
    } else if (uiBtnSeen[i] && now - uiBtnLastMs[i] >= kUiBtnHoldMs) {
      uiBtnSeen[i] = false;
    }
  }
  const uint32_t windowMs = now - imuHzWindowStart;
  if (windowMs >= 1000) {
    imuHz = (imuSamples * 1000 + windowMs / 2) / windowMs;
    imuSamples = 0;
    imuHzWindowStart = now;
  }
  if (now - lastBatteryMs >= 3000) {
    updateBattery();
  }
  if (now - lastUiMs >= kUiPeriodMs) {
    lastUiMs = now;
    drawUi();
  }
  static bool pm1Logged = false;
  if (!pm1Logged && Serial) {
    pm1Logged = true;
    logPm1PowerState("run");
  }
  if (now - lastSerialImuMs >= kSerialImuPeriodMs) {
    lastSerialImuMs = now;
    logLine(
        "imu acc=%+.3f,%+.3f,%+.3f gyro=%+.2f,%+.2f,%+.2f yaw=%.2f pitch=%.2f still=%d ble=\"%s\" hz=%lu\n",
        lastAccel.x, lastAccel.y, lastAccel.z, lastGyro.x, lastGyro.y, lastGyro.z, motion.yaw,
        motion.pitch, motion.still ? 1 : 0, bleStatus(), (unsigned long)imuHz);
  }
}
