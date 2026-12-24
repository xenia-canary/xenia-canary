/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_KERNEL_HOST_TIME_ZONE_H_
#define XENIA_KERNEL_HOST_TIME_ZONE_H_

#include <chrono>
#include <functional>
#include <string>

#include "xenia/kernel/xconfig.h"

namespace xe {
namespace kernel {

struct LocalTimeInfo {
  // Local time minus UTC, including daylight saving time.
  std::chrono::minutes utc_offset;
  std::string abbreviation;
};

using LocalTimeLookup =
    std::function<LocalTimeInfo(std::chrono::sys_seconds time)>;

// Describes the time zone `lookup` implements the way the console stores it.
// The daylight saving time rule is taken from the transitions in the year of
// `now`. Without a pair of transitions, the offset at `now` is used all year.
TimeZone TimeZoneFromLookup(const LocalTimeLookup& lookup,
                            std::chrono::sys_seconds now);

// The time zone the host is currently set to.
TimeZone GetHostTimeZone();

}  // namespace kernel
}  // namespace xe

#endif  // XENIA_KERNEL_HOST_TIME_ZONE_H_
