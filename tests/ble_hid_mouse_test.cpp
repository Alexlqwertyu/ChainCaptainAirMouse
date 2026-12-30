// Compile-only regression tests against the board SDK (test_ble_hid_mouse.ps1).
#include "../ble_hid_mouse.h"

namespace {
using ble_mouse_detail::Link;
using ble_mouse_detail::Report;

// This map uses one-byte short items except for End Collection. Verify the
// bit count declared to the host, independent of the C++ packet layout.
constexpr bool reportLayout() {
  unsigned bits = 0, size = 0, count = 0, id = 0;
  for (size_t i = 0; i < sizeof(kMouseReportMap);) {
    const auto item = kMouseReportMap[i++];
    if (item == 0xc0) continue;
    if ((item & 3) != 1 || i == sizeof(kMouseReportMap)) return false;
    const auto value = kMouseReportMap[i++];
    if (item == 0x85) id = value;
    if (item == 0x75) size = value;
    if (item == 0x95) count = value;
    if (item == 0x81) {
      if (id != kMouseReportId) return false;
      bits += count * size;
    }
  }
  return bits == 8 * sizeof(Report);
}

constexpr bool handshake(bool subscribeFirst) {
  Link link;
  if (link.connected() || link.canNotify() || link.ready) return false;
  link.reset(0, 123);  // Zero is a valid connection handle.
  link.batterySubscribed = true;
  if (subscribeFirst) link.subscribe(true);
  else link.authenticate(true);
  link.queued(link.generation, kMouseBtnLeft);
  if (!link.connected() || link.canNotify() || link.ready || link.buttons) return false;

  if (subscribeFirst) link.authenticate(true);
  else link.subscribe(true);
  if (!link.canNotify() || link.ready) return false;
  link.queued(link.generation, 0);  // Initial release accepted by NimBLE.
  if (!link.ready || link.buttons) return false;
  link.queued(link.generation, kMouseBtnRight);
  return link.buttons == kMouseBtnRight && !link.shouldDisconnect(60000);
}

constexpr bool reconnect() {
  Link link;
  link.reset(1);
  link.authenticate(true);
  link.subscribe(true);
  link.queued(link.generation, 0);
  link.queued(link.generation, kMouseBtnLeft);
  const uint32_t beforeUnsubscribe = link.generation;
  link.subscribe(false);
  if (link.ready || link.buttons || link.canNotify()) return false;
  link.subscribe(true);
  link.queued(beforeUnsubscribe, kMouseBtnLeft);
  if (link.ready || link.buttons) return false;

  const uint32_t beforeDisconnect = link.generation;
  link.queued(beforeDisconnect, 0);
  link.queued(beforeDisconnect, kMouseBtnMiddle);
  link.batterySubscribed = true;
  link.reset();
  if (link.connected() || link.ready || link.buttons || link.batterySubscribed) return false;
  link.reset(1);  // Same handle, new link; no inherited security or CCCD.
  if (link.encrypted || link.subscribed || link.canNotify()) return false;
  link.subscribe(true);
  link.authenticate(true);
  link.queued(beforeDisconnect, kMouseBtnMiddle);
  return link.canNotify() && !link.ready && link.buttons == 0;
}

constexpr bool authenticationFailure() {
  Link link;
  constexpr uint32_t start = 0xfffffff0U;
  link.reset(0, start);
  if (link.shouldDisconnect(start + 29999U) || !link.shouldDisconnect(start + 30000U)) return false;
  link.subscribe(true);
  link.authenticate(true);
  link.queued(link.generation, 0);
  link.queued(link.generation, kMouseBtnLeft);
  link.authenticate(false);
  return link.shouldDisconnect(start + 1) && !link.ready && !link.canNotify() && !link.buttons;
}

static_assert(handshake(true) && handshake(false));
static_assert(reconnect());
static_assert(authenticationFailure());
static_assert(kMouseReportId == 1 && sizeof(Report) == 4 && reportLayout());
constexpr Report report(0xff, -128, 127, -1);
static_assert(report.data[0] == 7 && report.data[1] == 0x81 &&
              report.data[2] == 0x7f && report.data[3] == 0xff);
constexpr Report readback(kMouseBtnRight);
static_assert(readback.data[0] == 2 && !readback.data[1] && !readback.data[2] && !readback.data[3]);
}  // namespace
