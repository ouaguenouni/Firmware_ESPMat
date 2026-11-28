#pragma once
#include "stan_parser.h"
#include <strings.h>

namespace bus {
enum class Route { CorolC1, Line11 };
struct Stop {
  const char* code;
  const char* name;
  const char* line;
};
inline const Stop& stopFor(Route route) {
  static const Stop glaieuls = {"VAGLL0", "GLAIEULS", "COROL C1"};
  static const Stop acacias = {"VAFAS7", "ACACIAS", "LIGNE 11"};
  return route == Route::Line11 ? acacias : glaieuls;
}
inline Route other(Route route) {
  return route == Route::Line11 ? Route::CorolC1 : Route::Line11;
}
inline bool startsWithName(const char* text, const char* name) {
  const size_t n = strlen(name);
  return strncasecmp(text, name, n) == 0 && (text[n] == 0 || text[n] == ' ' || text[n] == '-');
}
inline bool follows(const stan::Row& row, Route route) {
  if (route == Route::CorolC1)
    return strcmp(row.line, "Corol") == 0 && startsWithName(row.direction, "C1");
  // Stan peut renvoyer les deux sens pour un même identifiant de quai.
  return strcmp(row.line, "11") == 0 &&
         (startsWithName(row.direction, "Tomblaine") || startsWithName(row.direction, "Saulxures") ||
          startsWithName(row.direction, "Jardins Fleuris") || startsWithName(row.direction, "Maria Deraismes"));
}
inline stan::Departures departuresFor(const stan::Parser& parser, Route route) {
  stan::Departures result;
  for (size_t i = 0; i < parser.count; ++i) {
    const stan::Row& row = parser.rows[i];
    if (!follows(row, route)) continue;
    result.noService |= row.noService;
    for (size_t j = 0; j < row.count; ++j) result.add(row.passages[j]);
  }
  return result;
}
}
