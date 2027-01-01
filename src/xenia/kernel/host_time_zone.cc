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
#include <cstdint>
#include <vector>

#include "third_party/date/include/date/date.h"
#include "xenia/base/platform.h"

#if XE_PLATFORM_WIN32
#include "xenia/base/platform_win.h"
#else
#include <time.h>
#endif

namespace xe {
namespace kernel {

namespace {

constexpr char kHostTimeZoneName[] = "System";

struct Transition {
  std::chrono::sys_seconds time;
  LocalTimeInfo before;
  LocalTimeInfo after;
};

std::vector<Transition> FindTransitions(const LocalTimeLookup& lookup,
                                        date::year year) {
  const std::chrono::sys_seconds year_end =
      date::sys_days{(year + date::years{1}) / date::January / 1};

  std::vector<Transition> transitions;
  std::chrono::sys_seconds day = date::sys_days{year / date::January / 1};
  for (; day < year_end; day += date::days{1}) {
    auto low = day;
    auto high = day + date::days{1};
    const LocalTimeInfo before = lookup(low);
    if (lookup(high).utc_offset == before.utc_offset) {
      continue;
    }
    while (high - low > std::chrono::seconds{1}) {
      const auto middle = low + (high - low) / 2;
      if (lookup(middle).utc_offset == before.utc_offset) {
        low = middle;
      } else {
        high = middle;
      }
    }
    transitions.push_back({high, before, lookup(high)});
  }
  return transitions;
}

// Month, week of the month (5 is the last one), day of the week and hour, in
// the local time that was in effect until the transition.
std::array<uint8_t, 4> ToSettingDate(const Transition& transition) {
  const auto local_time = transition.time + transition.before.utc_offset;
  const auto local_day = date::floor<date::days>(local_time);
  const date::year_month_day ymd{local_day};
  const bool is_last_week =
      date::year_month_day{local_day + date::days{7}}.month() != ymd.month();
  const uint32_t week =
      is_last_week ? 5 : (static_cast<uint32_t>(ymd.day()) - 1) / 7 + 1;
  const auto hour = date::floor<std::chrono::hours>(local_time - local_day);
  return {static_cast<uint8_t>(static_cast<uint32_t>(ymd.month())),
          static_cast<uint8_t>(week),
          static_cast<uint8_t>(date::weekday{local_day}.c_encoding()),
          static_cast<uint8_t>(hour.count())};
}

#if XE_PLATFORM_WIN32
// Windows only has full names, so use the initials: "Eastern Standard Time" is
// "EST".
std::string Abbreviate(const wchar_t* name) {
  std::string initials;
  bool is_word_start = true;
  for (; *name; ++name) {
    const bool is_letter =
        (*name >= L'A' && *name <= L'Z') || (*name >= L'a' && *name <= L'z');
    if (is_letter && is_word_start) {
      initials += static_cast<char>(*name);
    }
    is_word_start = *name == L' ';
  }
  return initials;
}

LocalTimeInfo HostLocalTime(std::chrono::sys_seconds time) {
  constexpr int64_t kSeconds1601To1970 = 11644473600;
  constexpr int64_t kTicksPerSecond = 10000000;

  ULARGE_INTEGER utc_ticks;
  utc_ticks.QuadPart =
      (time.time_since_epoch().count() + kSeconds1601To1970) * kTicksPerSecond;
  const FILETIME utc_file_time = {utc_ticks.LowPart, utc_ticks.HighPart};
  SYSTEMTIME utc, local;
  FILETIME local_file_time;
  TIME_ZONE_INFORMATION tzi;
  if (!FileTimeToSystemTime(&utc_file_time, &utc) ||
      !SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &local) ||
      !SystemTimeToFileTime(&local, &local_file_time) ||
      GetTimeZoneInformation(&tzi) == TIME_ZONE_ID_INVALID) {
    return {};
  }
  ULARGE_INTEGER local_ticks;
  local_ticks.LowPart = local_file_time.dwLowDateTime;
  local_ticks.HighPart = local_file_time.dwHighDateTime;

  const std::chrono::seconds offset{
      static_cast<int64_t>(local_ticks.QuadPart - utc_ticks.QuadPart) /
      kTicksPerSecond};
  const auto utc_offset =
      std::chrono::duration_cast<std::chrono::minutes>(offset);
  const bool is_standard = utc_offset.count() == -(tzi.Bias + tzi.StandardBias);
  return {utc_offset,
          Abbreviate(is_standard ? tzi.StandardName : tzi.DaylightName)};
}
#else
LocalTimeInfo HostLocalTime(std::chrono::sys_seconds time) {
  const time_t host_time = std::chrono::system_clock::to_time_t(time);
  tm local = {};
  if (!localtime_r(&host_time, &local)) {
    return {};
  }
  return {std::chrono::duration_cast<std::chrono::minutes>(
              std::chrono::seconds{local.tm_gmtoff}),
          local.tm_zone ? local.tm_zone : ""};
}
#endif

}  // namespace

TimeZone TimeZoneFromLookup(const LocalTimeLookup& lookup,
                            std::chrono::sys_seconds now) {
  const auto year = date::year_month_day{date::floor<date::days>(now)}.year();
  const auto transitions = FindTransitions(lookup, year);

  // Anything else isn't a yearly rule, like a zone changing its base offset.
  if (transitions.size() != 2 ||
      transitions[0].before.utc_offset != transitions[1].after.utc_offset) {
    const LocalTimeInfo info = lookup(now);
    return TimeZone::NoDST(static_cast<int32_t>(-info.utc_offset.count()),
                           info.abbreviation, kHostTimeZoneName);
  }

  // Daylight saving time spans the new year in the southern hemisphere.
  const bool starts_first =
      transitions[0].after.utc_offset > transitions[0].before.utc_offset;
  const Transition& to_daylight = transitions[starts_first ? 0 : 1];
  const Transition& to_standard = transitions[starts_first ? 1 : 0];
  const LocalTimeInfo& standard = to_standard.after;
  const LocalTimeInfo& daylight = to_daylight.after;

  return TimeZone::WithDST(
      static_cast<int32_t>(-standard.utc_offset.count()), standard.abbreviation,
      daylight.abbreviation, ToSettingDate(to_standard),
      ToSettingDate(to_daylight),
      static_cast<int32_t>((standard.utc_offset - daylight.utc_offset).count()),
      kHostTimeZoneName);
}

TimeZone GetHostTimeZone() {
#if !XE_PLATFORM_WIN32
  // localtime_r isn't required to do this.
  tzset();
#endif
  return TimeZoneFromLookup(
      HostLocalTime,
      date::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
}

}  // namespace kernel
}  // namespace xe
