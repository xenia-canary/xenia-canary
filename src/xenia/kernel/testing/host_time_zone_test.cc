/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/kernel/host_time_zone.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "third_party/catch/include/catch.hpp"
#include "third_party/date/include/date/date.h"
#include "xenia/base/platform.h"

namespace xe {
namespace kernel {
namespace test {

using namespace std::chrono_literals;
using date::operator""_y;
using std::chrono::minutes;
using std::chrono::sys_seconds;
using SettingDate = std::array<uint8_t, 4>;

struct OffsetChange {
  sys_seconds time;
  minutes utc_offset;
};

sys_seconds Utc(unsigned month, unsigned day, minutes time_of_day = 0min) {
  return date::sys_days{2026_y / month / day} + time_of_day;
}

// A zone at `initial` until the first of `changes`.
LocalTimeLookup MakeZone(minutes initial, std::vector<OffsetChange> changes) {
  return [=](sys_seconds time) {
    minutes offset = initial;
    for (const auto& change : changes) {
      if (time >= change.time) {
        offset = change.utc_offset;
      }
    }
    return LocalTimeInfo{offset, "ZONE"};
  };
}

date::sys_days ResolveDate(const SettingDate& setting) {
  const auto month = 2026_y / date::month{setting[0]};
  const date::weekday weekday{setting[2]};
  return setting[1] == 5 ? date::sys_days{month / weekday[date::last]}
                         : date::sys_days{month / weekday[setting[1]]};
}

// Applies the settings like TIME_ZONE_INFORMATION: UTC = local time + bias, and
// each date is in the local time in effect before it.
minutes GuestUtcOffset(const TimeZone& tz, sys_seconds time) {
  const minutes standard{-(tz.timezone_bias + tz.tz_std_bias)};
  const minutes daylight{-(tz.timezone_bias + tz.tz_dlt_bias)};
  if (!tz.tz_std_date[0]) {
    return standard;
  }
  const sys_seconds daylight_begin = ResolveDate(tz.tz_dlt_date) +
                                     std::chrono::hours{tz.tz_dlt_date[3]} -
                                     standard;
  const sys_seconds standard_begin = ResolveDate(tz.tz_std_date) +
                                     std::chrono::hours{tz.tz_std_date[3]} -
                                     daylight;
  const bool is_daylight =
      daylight_begin < standard_begin
          ? time >= daylight_begin && time < standard_begin
          : time >= daylight_begin || time < standard_begin;
  return is_daylight ? daylight : standard;
}

void CheckWholeYear(const LocalTimeLookup& zone, const TimeZone& tz) {
  size_t mismatches = 0;
  for (auto time = Utc(1, 1); time <= Utc(12, 31, 23h); time += 30min) {
    mismatches += GuestUtcOffset(tz, time) != zone(time).utc_offset;
  }
  CHECK(mismatches == 0);
}

TEST_CASE("Zones without daylight saving time keep their offset",
          "[time_zone]") {
  const auto offset = GENERATE(0min, 60min, 330min, 840min, -180min, -210min);
  const auto zone = MakeZone(offset, {});
  const TimeZone tz = TimeZoneFromLookup(zone, Utc(7, 1));

  CHECK(tz.timezone_bias == -offset.count());
  CHECK(tz.tz_std_bias == 0);
  CHECK(tz.tz_dlt_bias == 0);
  CHECK(tz.tz_std_date == kNoDate);
  CHECK(tz.tz_dlt_date == kNoDate);
  CheckWholeYear(zone, tz);
}

TEST_CASE("Daylight saving time rules are taken from the transitions",
          "[time_zone]") {
  struct {
    const char* name;
    minutes standard;
    minutes daylight;
    sys_seconds first;
    sys_seconds second;
    bool is_southern;
    SettingDate std_date;
    SettingDate dlt_date;
  } const zones[] = {
      {"Prague", 60min, 120min, Utc(3, 29, 1h), Utc(10, 25, 1h), false,
       kEU_StdDate, kEU_DltDate},
      {"London",
       0min,
       60min,
       Utc(3, 29, 1h),
       Utc(10, 25, 1h),
       false,
       {10, 5, 0, 2},
       {3, 5, 0, 1}},
      {"New York",
       -300min,
       -240min,
       Utc(3, 8, 7h),
       Utc(11, 1, 6h),
       false,
       {11, 1, 0, 2},
       {3, 2, 0, 2}},
      {"St. John's",
       -210min,
       -150min,
       Utc(3, 8, 5h + 30min),
       Utc(11, 1, 4h + 30min),
       false,
       {11, 1, 0, 2},
       {3, 2, 0, 2}},
      // The transitions are on the previous day in UTC.
      {"Sydney",
       600min,
       660min,
       Utc(4, 4, 16h),
       Utc(10, 3, 16h),
       true,
       {4, 1, 0, 3},
       {10, 1, 0, 2}},
      {"Lord Howe",
       630min,
       660min,
       Utc(4, 4, 15h),
       Utc(10, 3, 15h + 30min),
       true,
       {4, 1, 0, 2},
       {10, 1, 0, 2}},
  };

  for (const auto& expected : zones) {
    INFO(expected.name);
    const auto first =
        expected.is_southern ? expected.standard : expected.daylight;
    const auto second =
        expected.is_southern ? expected.daylight : expected.standard;
    const auto zone =
        MakeZone(second, {{expected.first, first}, {expected.second, second}});

    // The result must not depend on whether it's currently in effect.
    for (const auto now : {Utc(1, 15), Utc(7, 15)}) {
      const TimeZone tz = TimeZoneFromLookup(zone, now);
      CHECK(tz.timezone_bias == -expected.standard.count());
      CHECK(tz.tz_std_bias == 0);
      CHECK(tz.tz_dlt_bias == (expected.standard - expected.daylight).count());
      CHECK(tz.tz_std_date == expected.std_date);
      CHECK(tz.tz_dlt_date == expected.dlt_date);
      CheckWholeYear(zone, tz);
    }
  }
}

TEST_CASE("A permanent offset change isn't daylight saving time",
          "[time_zone]") {
  const auto zone = MakeZone(180min, {{Utc(6, 1), 240min}});

  const TimeZone before = TimeZoneFromLookup(zone, Utc(5, 1));
  CHECK(before.timezone_bias == -180);
  CHECK(before.tz_std_date == kNoDate);
  const TimeZone after = TimeZoneFromLookup(zone, Utc(7, 1));
  CHECK(after.timezone_bias == -240);
  CHECK(after.tz_std_date == kNoDate);
}

TEST_CASE("XConfig defaults to the time zone of the host", "[time_zone]") {
  const auto path = std::filesystem::temp_directory_path() /
                    "xenia_host_time_zone_test.settings";
  std::filesystem::remove(path);
  {
    XConfig xconfig(path);
    CHECK(xconfig.GetXConfig()->user.GetTimeZone() == GetHostTimeZone());
  }
  std::filesystem::remove(path);
}

#if !XE_PLATFORM_WIN32
TEST_CASE("The host time zone follows TZ", "[time_zone]") {
  const char* old_tz = std::getenv("TZ");
  const std::string saved_tz = old_tz ? old_tz : "";

  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  CHECK(GetHostTimeZone() == TimeZone::WithDST(-60, "CET", "CEST", kEU_StdDate,
                                               kEU_DltDate, -60, ""));
  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
  CHECK(GetHostTimeZone() == TimeZone::WithDST(300, "EST", "EDT", {11, 1, 0, 2},
                                               {3, 2, 0, 2}, -60, ""));
  setenv("TZ", "IST-5:30", 1);
  CHECK(GetHostTimeZone() == TimeZone::NoDST(-330, "IST", ""));

  if (old_tz) {
    setenv("TZ", saved_tz.c_str(), 1);
  } else {
    unsetenv("TZ");
  }
  tzset();
}
#endif

}  // namespace test
}  // namespace kernel
}  // namespace xe
