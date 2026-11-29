#include "westgate/AtlasPlaces.hpp"
#include "westgate/GameSession.hpp"
#include "westgate/AtlasSymbols.hpp"

namespace westgate {
std::vector<AtlasPlace> atlasPlaces(const WorldData& world, const GameSession& s) {
  using S = PlaceSource;
  using G = PlaceGroup;
  std::vector<AtlasPlace> places;
  places.reserve(64);
  auto add = [&](S source, int i, G group, glm::vec3 pos, std::string_view name, std::string_view type,
                 const char* icon) { places.push_back({{source, i}, group, pos, name, type, icon}); };
  for (int i = 0; i < int(world.teleports.size()); ++i)
    if (world.teleports[i].id == "safehouse")
      add(S::Sector, i, G::Places, world.teleports[i].pos, "420 Crescent", "Home", glyph::home);
  add(S::Gym, 0, G::Activities, s.gymFloorCenter(), "Ironworks Athletic Club", "Gym", glyph::fitness_centre);
  add(S::Pit, 0, G::Activities, world.fightPitPos, "Iron Pit Arena", "Arena", glyph::stadium);
  for (int i = 0; i < int(s.storyChapters().size()); ++i) {
    const auto& ch = s.storyChapters()[i];
    if (s.isChapterUnlocked(ch.chapter))
      add(S::Chapter, i, G::Story, ch.beaconPos, ch.codename, ch.completed ? "Completed chapter" : "Story chapter",
          glyph::star);
  }
  for (int i = 0; i < int(s.apartments().size()); ++i) {
    const auto& a = s.apartments()[i];
    add(S::Apartment, i, G::Places, a.doorPos, a.name, a.owned ? "Home / owned" : "Apartment",
        a.owned ? glyph::home : glyph::building);
  }
  for (int i = 0; i < int(s.shops().size()); ++i) {
    const auto& shop = s.shops()[i];
    const char* icon = glyph::grocery;
    const char* type = "Store";
    if (shop.isGarage || shop.kind == ShopKind::Garage) {
      icon = glyph::car_repair;
      type = "Garage";
    } else if (shop.kind == ShopKind::Boutique) {
      icon = glyph::clothing_store;
      type = "Boutique";
    } else if (shop.kind == ShopKind::Armory) {
      icon = glyph::hardware;
      type = "Armory";
    }
    add(S::Shop, i, G::Places, shop.pos, shop.name, type, icon);
  }
  for (int i = 0; i < int(world.teleports.size()); ++i) {
    const auto& t = world.teleports[i];
    if (t.id == "safehouse" || t.id == "fight_pit") continue;  // represented above
    const char* icon = glyph::town;
    const char* type = "District";
    if (t.id == "south_airport") {
      icon = glyph::airport;
      type = "Airport";
    } else if (t.id == "medical_center") {
      icon = glyph::hospital;
      type = "Hospital";
    } else if (t.id == "university") {
      icon = glyph::college;
      type = "Campus";
    } else if (t.id == "parking_deck") {
      icon = glyph::police;
      type = "Police station";
    } else if (t.id == "city_hall") {
      icon = glyph::bank;
      type = "Civic building";
    } else if (t.id == "seaport_docks") {
      icon = glyph::harbor;
      type = "Harbor";
    } else if (t.id == "pelican_key") {
      icon = glyph::lighthouse;
      type = "Island";
    } else if (t.id == "observatory") {
      icon = glyph::observation_tower;
      type = "Observatory";
    } else if (t.id == "mirror_park") {
      icon = glyph::park;
      type = "Park";
    } else if (t.id == "del_sol_pier") {
      icon = glyph::amusement_park;
      type = "Pier";
    } else if (t.id == "midtown_mall") {
      icon = glyph::shop;
      type = "Shopping center";
    } else if (t.id == "sports_arena") {
      icon = glyph::stadium;
      type = "Stadium";
    } else if (t.id == "canyon_ridge") {
      icon = glyph::mountain;
      type = "Overlook";
    } else if (t.id.find("bridge") != std::string::npos || t.id == "north_canyon" || t.id == "east_industrial") {
      icon = glyph::bridge;
      type = "Bridge";
    }
    add(S::Sector, i, G::Places, t.pos, t.label, type, icon);
  }
  for (int i = 0; i < int(s.races().size()); ++i) {
    const auto& r = s.races()[i];
    add(S::Race, i, G::Activities, r.startPos, r.name, "Race start", glyph::racetrack);
  }
  for (int i = 0; i < int(s.businesses().size()); ++i) {
    const auto& b = s.businesses()[i];
    add(S::Business, i, G::Places, b.pos, b.name, b.owned ? "Business / owned" : "Business", glyph::suitcase);
  }
  for (int i = 0; i < int(s.speedTraps().size()); ++i) {
    const auto& t = s.speedTraps()[i];
    add(S::SpeedTrap, i, G::Activities, t.pos, t.name, "Speed trial", glyph::watch);
  }
  add(S::Runway, 0, G::Places, {-132.f, world.heightfield.sampleHeight(-132, 955), 955.f}, "South Airport Jet Runway",
      "Runway", glyph::airport);
  return places;
}
}  // namespace westgate
