#pragma once
// Favorites and the favorite -> views mapping (CLAUDE.md "Core concept").
#include <string>
#include <vector>

namespace app {

enum class View { BigBullet, CountdownRing, DepartureBoard };

struct Favorite {
  std::string station;      // required, GTFS parent stop id ("M14")
  std::string route;        // "" = all lines
  char dir = 0;             // 0 = both, 'N' / 'S'
  int walkMin = 0;          // hide trains sooner than this
  std::string view;         // "big" / "ring" / "board" ("" = big): the view this favorite shows
};

// Views for a favorite, in tap-cycle order. Every favorite gets the same three
// (owner's call, 2026-11-05); each adapts to what the favorite covers:
//   Big Bullet      next train (any line if none chosen), then the next few the same way
//   Countdown Ring  one ring for one direction, two concentric rings for both
//   Departure Board next trains, grouped by direction when both are shown
std::vector<View> validViews(const Favorite& f);

const char* viewId(View v);    // "big", "ring", "board"
const char* viewName(View v);  // "Big Bullet", ...
bool viewFromId(const std::string& id, View& out);

// The view to show for `f`, honoring view when valid.
View initialView(const Favorite& f);

// Next view in the tap cycle.
View nextView(const Favorite& f, View current);

bool isValid(const Favorite& f);  // station exists, route served, dir valid

// "Hewes St · M · Manhattan" style one-liner for the settings page / menus.
std::string describe(const Favorite& f);

}  // namespace app
