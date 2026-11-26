#pragma once
// Flights from a Flighty calendar export (iCloud-published or Flighty's own feed).
//
// Event formats seen in a real export (2026-11):
//   SUMMARY "✈ BUF​→​EWR • UA 3715"                 my flight (zero-width spaces around →)
//   SUMMARY "Jordan: ✈ ORD​→​PHX • UA 455"         a friend's flight
//   SUMMARY "FLIGHT CANCELED: BUF​→​EWR • UA 4475"  canceled (replacement is its own event)
//   DESCRIPTION friend: "United 455\nChicago to Phoenix\n↗ 12:55 PM CST\n↘ 3:57 PM MST\n..."
//   DESCRIPTION mine:   "Booking Code: …\nSeat: 17A\n\nUnited 3715\nBuffalo to Newark\n..."
//   DTSTART/DTEND in the departure airport's TZID (VTIMEZONEs included).
#include <cstdint>
#include <string>
#include <vector>

#include "flights/ics.h"

namespace flights {

struct LocalTime {
  int minutes = -1;  // minutes after local midnight, -1 = unknown
  std::string zone;  // "EST", "GMT+5:30", ...
};

struct Flight {
  std::string uid;
  std::string who;               // "" = my flight; otherwise the friend's name as written ("Jordan")
  std::string from, to;          // IATA codes
  std::string number;            // "UA 3715"
  std::string airline;           // "United" (from the description; may be empty)
  std::string fromCity, toCity;  // "Buffalo", "Newark" (may be empty)
  std::string seat;              // "17A" (my flights only, when booked)
  LocalTime dep, arr;            // local times at each airport (arr only when the export gives it)
  int64_t depart = 0, arrive = 0;  // UTC epoch seconds
  int depOffsetS = 0;            // departure airport's UTC offset
  bool canceled = false;
};

// Returns false for events that aren't flights.
bool fromEvent(const ics::Event& e, Flight& out);
std::vector<Flight> fromEvents(const std::vector<ics::Event>& events);

// Flights to show: not canceled, not landed more than `landedGraceS` ago, friends'
// flights only if `includeFriends`; soonest departure first.
constexpr int64_t kLandedGraceS = 30 * 60;
std::vector<Flight> upcoming(const std::vector<Flight>& all, int64_t now, bool includeFriends);

// ---- presentation helpers (pure, shared by device + simulator) ----
std::string displayName(const std::string& who);           // "amaan" -> "Amaan"
std::string airlineCode(const Flight& f);                   // "UA 3715" -> "UA" ("" if none)
std::string dateLabel(const Flight& f);                     // "Sat, Nov 14" (departure local date)
std::string formatLocal(const LocalTime& t, bool clock24);  // "10:51 AM EST" / "10:51 EST"
enum class Phase { Upcoming, Airborne, Landed };
Phase phase(const Flight& f, int64_t now);
std::string statusText(const Flight& f, int64_t now);       // "Departs in 2h 15m", "Tomorrow", "Lands in 40m", ...
float progress(const Flight& f, int64_t now);               // 0..1 along the route

}  // namespace flights
