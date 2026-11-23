// ============================================================
//  tzrule.h  -  time zones of the clock (pure: tested on the PC against tzdata)
//
//  Named zones keep the EU summer-time rule (Directive 2000/84/EC): from the last
//  Sunday of March 01:00 UTC to the last Sunday of October 01:00 UTC. Ukraine and
//  the UK follow it too (checked against tzdata 2024-2030, every 30 min + each switch).
//  ids: 0 Kyiv (UTC+2/+3), 1 London (UTC+0/+1), 2 Warsaw / Berlin (UTC+1/+2), 3 UTC,
//       100+h a fixed offset of h hours (h = -12..14, not 0: that is UTC; no summer time)
// ============================================================
#pragma once
#include <time.h>
#include <stdio.h>

namespace tzrule {

inline bool valid(int z) { return (z >= 0 && z <= 3) || (z >= 88 && z <= 114 && z != 100); }
inline bool hasSummer(int z) { return z >= 0 && z <= 2; }
inline int  base(int z) { return z == 0 ? 2 : z == 1 ? 0 : z == 2 ? 1 : z == 3 ? 0 : z - 100; }

inline time_t daysFrom1970(int y, int m, int d) {          // days since 1970-01-01 (proleptic Gregorian)
  y -= m <= 2; int era = (y >= 0 ? y : y - 399) / 400; int yoe = y - era * 400;
  int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (time_t)era * 146097 + doe - 719468;
}
inline time_t lastSunday0100(int year, int month) {       // 01:00 UTC, last Sunday of March / October (31 days)
  time_t days = daysFrom1970(year, month, 31);
  int wday = (int)((days % 7 + 11) % 7);                   // 1970-01-01 was a Thursday (4)
  return (days - wday) * 86400 + 3600;
}
inline bool summerAt(int z, time_t utc) {
  if (!hasSummer(z)) return false;
  int y = 1970 + (int)(utc / 31556952);                    // the year (+-1 near New Year is fine: no switch there)
  if (daysFrom1970(y, 1, 1) * 86400 > utc) y--; else if (daysFrom1970(y + 1, 1, 1) * 86400 <= utc) y++;
  return utc >= lastSunday0100(y, 3) && utc < lastSunday0100(y, 10);
}
inline long offsetAt(int z, time_t utc) { return (long)(base(z) + (summerAt(z, utc) ? 1 : 0)) * 3600; }

// the knob: Kyiv, London, Warsaw/Berlin, UTC, then UTC-12 ... UTC+14 (and round again)
inline int step(int z, int dir) {
  int list[30], n = 0;
  for (int k = 0; k <= 3; k++) list[n++] = k;
  for (int h = -12; h <= 14; h++) if (h) list[n++] = 100 + h;
  int i = 0; while (i < n && list[i] != z) i++;
  if (i == n) i = 0;
  return list[((i + dir) % n + n) % n];
}
inline void name(int z, bool ua, char* out, int n) {
  if (z == 0) snprintf(out, n, "%s", ua ? "Київ" : "Kyiv");
  else if (z == 1) snprintf(out, n, "%s", ua ? "Лондон" : "London");
  else if (z == 2) snprintf(out, n, "%s", ua ? "Варшава / Берлін" : "Warsaw / Berlin");
  else if (z == 3) snprintf(out, n, "UTC");
  else snprintf(out, n, "UTC%+d", z - 100);
}

}  // namespace tzrule
