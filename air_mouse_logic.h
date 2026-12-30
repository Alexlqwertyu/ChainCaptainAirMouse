#pragma once

#include <math.h>
#include <stdint.h>

namespace air {

constexpr uint8_t kLeft = 1, kRight = 2, kMiddle = 4;
constexpr uint32_t kClickMs = 12;
constexpr uint32_t kClickFreezeMs = 90;
constexpr uint32_t kDragHoldMs = 380;
constexpr uint32_t kScrollHoldMs = 320;
constexpr uint32_t kDoubleClickMs = 280;
constexpr uint32_t kPowerDoubleClickMs = 500;
constexpr uint32_t kRecalHoldMs = 1000;
constexpr uint32_t kSensHoldMs = 1000;
constexpr uint8_t kSensMin = 1, kSensMax = 8, kSensDefault = 5;

inline float pixelsPerDegree(uint8_t level) {
  static constexpr float kTable[] = {0, 4, 6, 8, 11, 14, 18, 23, 30};
  if (level < kSensMin) level = kSensMin;
  if (level > kSensMax) level = kSensMax;
  return kTable[level];
}

// Inputs are debounced button levels, not release events: a release is only
// meaningful if we saw its press in the same HID session.
class Controls {
 public:
  bool frozen = false;
  bool scroll = false;
  bool adjusting = false;
  bool sensDirty = false;
  uint8_t sensitivity = kSensDefault;

  uint8_t buttons() const { return (drag ? kLeft : 0) | click; }
  // Compare against the last *successfully queued* mask on every poll,
  // including when no movement is due. A failed release stays pending.
  bool needsButtonReport(uint8_t queued) const {
    return ready && buttons() != queued;
  }
  bool canMove(bool calibrated) const {
    return ready && calibrated && !frozen && !quiet && !suppressAB && !suppressBC &&
           !adjusting;
  }

  // Returns true once per continuous A+B hold, even without a host.
  bool update(uint32_t now, bool a, bool b, bool c, bool hidReady) {
    if (ready != hidReady) {
      ready = hidReady;
      cancelGestures(c);
      if (a || b) suppressAB = true;
      pauseMotion(now);
    }
    if (quiet && now - quietStart >= kClickFreezeMs) quiet = false;
    if (click && now - clickStart >= kClickMs) click = 0;

    if (a && b) {
      if (!comboHeld) {
        comboHeld = true;
        comboStart = now;
        suppressAB = true;
        cancelGestures(c);
      }
      if (!comboFired && now - comboStart >= kRecalHoldMs) {
        comboFired = true;
        return true;
      }
      return false;
    }
    comboHeld = false;
    if (suppressAB) {
      // Even an aborted chord consumes both releases in either order.
      if (!a && !b) {
        suppressAB = comboFired = false;
        pauseMotion(now);
      }
      cBlocked = c;
      return false;
    }

    // PREV+NEXT enters sensitivity adjust. Callers pass NEXT as b and PREV as c.
    if (b && c && !a) {
      if (!sensHeld) {
        sensHeld = true;
        sensStart = now;
        suppressBC = true;
        cancelGestures(c);
      }
      if (!adjusting && now - sensStart >= kSensHoldMs) {
        adjusting = true;
        pauseMotion(now);
      }
      return false;
    }
    sensHeld = false;
    if (suppressBC) {
      if (!b && !c) {
        suppressBC = false;
        aDown = bDown = cDown = false;
        pauseMotion(now);
      }
      return false;
    }
    if (ignoreOk) {
      if (!a) ignoreOk = false;
      aDown = a;
      bDown = b;
      cDown = c;
      return false;
    }
    if (adjusting) {
      if (a && !aDown) {
        adjusting = false;
        ignoreOk = true;
        pauseMotion(now);
      } else if (b && !bDown && sensitivity < kSensMax) {
        ++sensitivity;
        sensDirty = true;
      } else if (c && !cDown && sensitivity > kSensMin) {
        --sensitivity;
        sensDirty = true;
      }
      aDown = a;
      bDown = b;
      cDown = c;
      return false;
    }

    if (ready) {
      if (a != aDown) {
        pauseMotion(now);
        if (a) aStart = now;
        else if (!drag) startClick(kLeft, now);
        aDown = a;
      }
      drag = a && now - aStart >= kDragHoldMs;

      if (b != bDown) {
        pauseMotion(now);
        if (b) bStart = now;
        else if (!scroll) startClick(kRight, now);
        bDown = b;
      }
      scroll = b && now - bStart >= kScrollHoldMs;
    }

    // A local freeze still works offline; do not carry a double-click across
    // a disconnect or let a late second tap overwrite the first single tap.
    if (waitingC && now - cRelease > kDoubleClickMs) {
      waitingC = false;
      frozen = !frozen;
      pauseMotion(now);
    }
    if (!c) cBlocked = false;
    if (!c && cDown) {
      if (waitingC) {
        waitingC = false;
        if (ready) startClick(kMiddle, now);
      } else {
        waitingC = true;
        cRelease = now;
      }
    }
    cDown = c && !cBlocked;
    return false;
  }

 private:
  void cancelGestures(bool c) {
    click = 0;
    aDown = bDown = cDown = waitingC = drag = scroll = false;
    cBlocked = c;
  }
  void startClick(uint8_t mask, uint32_t now) {
    click |= mask;
    clickStart = now;
    pauseMotion(now);
  }
  void pauseMotion(uint32_t now) {
    quiet = true;
    quietStart = now;
  }

  bool ready = false, quiet = false, drag = false;
  bool aDown = false, bDown = false, cDown = false;
  bool waitingC = false, cBlocked = false;
  bool suppressAB = false, comboHeld = false, comboFired = false;
  bool suppressBC = false, sensHeld = false, ignoreOk = false;
  uint32_t sensStart = 0;
  uint8_t click = 0;
  uint32_t quietStart = 0, clickStart = 0, aStart = 0, bStart = 0;
  uint32_t comboStart = 0, cRelease = 0;
};

// Power-key double-click only. Mouse buttons never feed this detector.
class PowerDoubleClick {
 public:
  bool update(uint32_t now, bool clicked, bool hardwareDouble) {
    if (hardwareDouble) {
      waiting = false;
      return true;
    }
    if (waiting && now - firstMs > kPowerDoubleClickMs) waiting = false;
    if (!clicked) return false;
    if (waiting) {
      waiting = false;
      return true;
    }
    waiting = true;
    firstMs = now;
    return false;
  }

 private:
  bool waiting = false;
  uint32_t firstMs = 0;
};

// Screen up, +Y forward. Turning right is -gz; pitching up is +gx.
// HID +X points right, +Y points down and +wheel scrolls up.
constexpr int kCursorXSign = -1, kCursorYSign = -1, kScrollSign = 1;
constexpr float kPixelsPerDegree = 14.0f;
constexpr float kScrollPerDegree = 0.35f;
constexpr float kRateDeadzoneDps = 1.2f;
constexpr float kStillGyroDps = 2.5f;
constexpr float kStillAccelG = 0.08f;
constexpr uint32_t kCalMinSamples = 80;

struct Vec3 {
  float x, y, z;
};

inline float length(Vec3 v) {
  return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline bool validCalibration(uint32_t samples, Vec3 bias, float gyroStd,
                             float accMean, float accStd) {
  // A steady rotation has low variance too. Never accept a bias large
  // enough to drive a stationary pointer beyond the stillness threshold.
  return samples >= kCalMinSamples && length(bias) < kStillGyroDps &&
         gyroStd < 1.6f && fabsf(accMean - 1.0f) < 0.25f && accStd < 0.06f;
}

inline float deadzone(float rate) {
  return copysignf(fmaxf(0.0f, fabsf(rate) - kRateDeadzoneDps), rate);
}

inline int8_t takeHid(float& value) {
  // Do not replay saturated motion over subsequent reports. Keep subpixels.
  const float whole = truncf(value);
  value -= whole;
  return static_cast<int8_t>(fmaxf(-127.0f, fminf(127.0f, whole)));
}

struct Motion {
  float x = 0, y = 0, wheel = 0;
  float yaw = 0, pitch = 0;
  bool still = true, bodyAxes = false;

  void clear() { x = y = wheel = 0; }

  void sample(Vec3 acc, Vec3 omega, uint32_t elapsedUs, bool enabled, bool scroll,
              float pixels = kPixelsPerDegree) {
    const float g = length(acc);
    // Resolve up and right in the plane perpendicular to the pointing
    // direction (+Y). A pure roll about +Y must not yaw a pitched remote.
    const float h = sqrtf(acc.x * acc.x + acc.z * acc.z);
    bodyAxes = g < 0.35f || h < 0.18f * g;
    yaw = bodyAxes ? omega.z : (omega.x * acc.x + omega.z * acc.z) / h;
    pitch = bodyAxes ? omega.x : (omega.x * acc.z - omega.z * acc.x) / h;
    still = length(omega) < kStillGyroDps && fabsf(g - 1.0f) < kStillAccelG;
    if (!enabled || still || !elapsedUs || elapsedUs > 50000) {
      clear();
      return;
    }
    // A UI stall is not evidence that the latest rate held for the gap.
    const float dt = (elapsedUs > 16000 ? 16000 : elapsedUs) * 1e-6f;
    if (scroll) {
      x = y = 0;
      wheel += kScrollSign * kScrollPerDegree * (pixels / kPixelsPerDegree) * deadzone(pitch) * dt;
    } else {
      wheel = 0;
      x += kCursorXSign * pixels * deadzone(yaw) * dt;
      y += kCursorYSign * pixels * deadzone(pitch) * dt;
    }
  }
};

}  // namespace air
