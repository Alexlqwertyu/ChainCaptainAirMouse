// From the sketch folder, in an x64 Visual Studio developer prompt:
// cl /nologo /std:c++17 /W4 /WX /EHsc tests\air_mouse_logic_test.cpp /Fo"%TEMP%\air_mouse_logic_test.obj" /Fe"%TEMP%\air_mouse_logic_test.exe" && "%TEMP%\air_mouse_logic_test.exe"
#include "../air_mouse_logic.h"
#include <assert.h>
#include <stdio.h>

using namespace air;

static void testChord() {
  // Short/long overlaps, both release orders, and an already-active drag
  // or scroll. Polling stops during calibration, so jump across that gap.
  for (int first = 0; first < 3; ++first) {
    for (int remaining = 0; remaining < 3; ++remaining) {
      for (int full = 0; full <= 1; ++full) {
        Controls c;
        c.update(0, false, false, false, true);
        c.update(10, first == 1, first == 2, false, true);
        c.update(410, first == 1, first == 2, false, true);
        assert(c.buttons() == (first == 1 ? kLeft : 0));
        assert(c.scroll == (first == 2));
        assert(!c.update(450, true, true, false, true));
        assert(!c.buttons() && !c.scroll && !c.canMove(true));
        assert(!c.update(1449, true, true, false, true));
        if (full) {
          assert(c.update(1450, true, true, false, true));
          assert(!c.update(6300, true, true, false, true));
        }
        const uint32_t t = full ? 6400 : 1450;
        assert(!c.update(t, remaining == 1, remaining == 2, false, true));
        assert(!c.buttons() && !c.scroll);
        c.update(t + 500, remaining == 1, remaining == 2, false, true);
        assert(!c.buttons() && !c.scroll);
        c.update(t + 510, false, false, false, true);
        assert(!c.buttons() && !c.scroll);
        c.update(t + 620, true, false, false, true);
        c.update(t + 660, false, false, false, true);
        assert(c.buttons() == kLeft);
      }
    }
  }
}

static void testSessionBoundary() {
  Controls c;
  c.update(0, false, false, false, true);
  c.update(90, false, false, false, true);
  assert(c.canMove(true) && !c.canMove(false));
  c.update(100, true, false, false, true);
  c.update(480, true, false, false, true);
  assert(c.buttons() == kLeft);
  c.update(490, true, false, false, false);
  assert(!c.buttons() && !c.canMove(true));
  c.update(800, true, false, false, true);
  c.update(1600, true, false, false, true);
  assert(!c.buttons() && !c.canMove(true));
  c.update(1610, false, false, false, true);
  assert(!c.buttons());
  c.update(1800, false, true, false, true);
  c.update(1820, false, false, false, true);
  assert(c.buttons() == kRight);
  c.update(1821, false, false, false, false);
  c.update(1822, false, false, false, true);
  assert(!c.buttons() && !c.canMove(true));

  c.update(1900, false, false, true, true);
  c.update(1930, false, false, false, true);
  c.update(1940, false, false, true, false);
  c.update(1950, false, false, true, true);
  c.update(2000, false, false, false, true);
  assert(!c.buttons());
  c.update(2300, false, false, false, true);
  assert(!c.frozen && c.canMove(true));
}

static void testReleaseRetry() {
  Controls c;
  c.update(0, false, false, false, true);
  c.update(20, false, true, false, true);
  c.update(70, false, false, false, true);
  assert(c.needsButtonReport(0) && c.buttons() == kRight);
  uint8_t queued = c.buttons();
  assert(!c.needsButtonReport(queued));
  // Simulate two rejected releases. No motion or new button edge is needed.
  for (uint32_t now = 82; now <= 84; ++now) {
    c.update(now, false, false, false, true);
    assert(!c.canMove(true) && c.needsButtonReport(queued) && !c.buttons());
  }
  queued = c.buttons();
  assert(!c.needsButtonReport(queued));

  c.update(200, true, false, false, true);
  c.update(580, true, false, false, true);
  queued = c.buttons();
  assert(queued == kLeft);
  c.update(600, true, true, false, true);
  assert(c.needsButtonReport(queued) && !c.buttons());
  assert(c.update(1600, true, true, false, true));
  assert(c.needsButtonReport(queued) && !c.canMove(false));
  c.update(2700, false, false, false, false);
  assert(!c.needsButtonReport(queued));
  c.update(2800, false, false, false, true);
  assert(!c.needsButtonReport(0));
}

static void testLocalAndClickTiming() {
  Controls c;
  c.update(0, false, false, true, false);
  c.update(30, false, false, false, false);
  c.update(311, false, false, false, false);
  assert(c.frozen && !c.buttons());
  c.update(400, true, true, false, false);
  assert(c.update(1400, true, true, false, false));
  c.update(2500, false, false, false, true);
  c.update(2600, true, true, false, true);
  assert(c.update(3600, true, true, false, true));
  c.update(4700, false, false, false, true);
  c.update(4800, false, false, true, true);
  c.update(4850, false, false, false, true);
  c.update(4950, false, false, true, true);
  c.update(5000, false, false, false, true);
  assert(c.buttons() == kMiddle && c.frozen);
  c.update(5012, false, false, false, true);
  assert(!c.buttons() && c.frozen);

  Controls wrapping;
  wrapping.update(UINT32_MAX - 120, false, false, false, true);
  wrapping.update(UINT32_MAX - 25, true, false, false, true);
  wrapping.update(UINT32_MAX - 5, false, false, false, true);
  wrapping.update(5, false, false, false, true);
  assert(wrapping.buttons() == kLeft);
  wrapping.update(6, false, false, false, true);
  assert(!wrapping.buttons() && !wrapping.canMove(true));
  wrapping.update(84, false, false, false, true);
  assert(wrapping.canMove(true));
}

static void testMotion() {
  const Vec3 up = {0, 0, 1};
  Motion m;
  m.sample(up, {20, 0, -20}, 5000, true, false);
  assert(m.x > 0 && m.y < 0 && !m.bodyAxes);
  m.clear();
  m.sample({1, 0, 0}, {-20, 0, -20}, 5000, true, false);
  assert(m.x > 0 && m.y < 0 && !m.bodyAxes);
  m.clear();
  m.sample({0, 0.6f, 0.8f}, {0, 50, 0}, 5000, true, false);
  assert(m.x == 0 && m.y == 0 && !m.bodyAxes);
  m.sample({0, 1, 0}, {-20, 0, 20}, 5000, true, false);
  assert(m.x < 0 && m.y > 0 && m.bodyAxes);
  m.sample(up, {50, 0, 30}, 5000, true, true);
  assert(m.x == 0 && m.y == 0 && m.wheel > 0);
  m.sample(up, {2, 0, 0}, 5000, true, true);
  assert(m.still && m.wheel == 0);
  for (int i = 0; i < 1000; ++i) {
    m.sample(up, {1.5f, 0, -1.5f}, 5000, true, false);
    assert(m.x == 0 && m.y == 0);
  }
  m.sample(up, {50, 0, -50}, 5000, true, false);
  m.sample(up, {50, 0, -50}, 5000, false, false);
  assert(m.x == 0 && m.y == 0);
  m.sample(up, {50, 0, -50}, 100000, true, false);
  assert(m.x == 0 && m.y == 0);
  m.sample(up, {50, 0, -50}, 48000, true, false);
  assert(m.x > 10 && m.x < 11 && m.y == -m.x);
  m.clear();
  m.sample(up, {50, 0, -50}, 48000, true, false, pixelsPerDegree(8));
  assert(m.x > 20);
  float value = -500.25f;
  assert(takeHid(value) == -127 && value == -0.25f);
  assert(takeHid(value) == 0);
  value += 1.5f;
  assert(takeHid(value) == 1 && value == 0.25f);
}

static void testPowerDoubleClick() {
  PowerDoubleClick pwr;
  assert(!pwr.update(0, false, false));
  assert(!pwr.update(10, true, false));
  assert(!pwr.update(200, false, false));
  assert(pwr.update(400, true, false));
  assert(!pwr.update(410, false, false));

  PowerDoubleClick slow;
  assert(!slow.update(0, true, false));
  assert(!slow.update(501, false, false));
  assert(!slow.update(502, true, false));
  assert(slow.update(900, true, false));

  PowerDoubleClick irq;
  assert(irq.update(0, false, true));
  assert(!irq.update(10, false, false));
}

static void testSensitivity() {
  Controls c;
  c.update(0, false, false, false, true);
  assert(c.sensitivity == kSensDefault && !c.adjusting);
  c.update(10, false, true, true, true);
  assert(!c.adjusting && !c.canMove(true));
  c.update(1009, false, true, true, true);
  assert(!c.adjusting);
  c.update(1010, false, true, true, true);
  assert(c.adjusting && !c.canMove(true));
  c.update(1100, false, false, false, true);
  assert(c.adjusting && !c.buttons());
  c.update(1200, false, true, false, true);
  assert(c.sensitivity == kSensDefault + 1 && c.sensDirty);
  c.update(1240, false, false, false, true);
  c.update(1300, false, false, true, true);
  assert(c.sensitivity == kSensDefault && !c.frozen);
  c.update(1340, false, false, false, true);
  c.update(1400, true, false, false, true);
  assert(!c.adjusting && !c.buttons());
  c.update(1440, false, false, false, true);
  assert(!c.adjusting && !c.buttons());
  c.update(1600, false, true, false, true);
  c.update(1640, false, false, false, true);
  assert(c.buttons() == kRight);
}

int main() {
  testChord();
  testSessionBoundary();
  testReleaseRetry();
  testLocalAndClickTiming();
  testMotion();
  testSensitivity();
  testPowerDoubleClick();
  assert(validCalibration(100, {0.1f, -0.2f, 0.3f}, 0.2f, 1, 0.01f));
  assert(!validCalibration(79, {}, 0, 1, 0));
  assert(!validCalibration(120, {0, 0, 4}, 0, 1, 0));
  assert(!validCalibration(120, {}, 2, 1, 0));
  assert(!validCalibration(120, {}, 0, 0, 0));
  assert(!validCalibration(120, {}, 0, 1, 0.1f));
  puts("PASS: chords, HID sessions, release retries, click timing, motion, calibration and power double-click");
}
