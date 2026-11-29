#include "westgate/AtlasPlaces.hpp"
#include "westgate/GameSession.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

using namespace westgate;
#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      std::fprintf(stderr, "Atlas check failed at %d: %s\n", __LINE__, #expr); \
      return 1;                                                                \
    }                                                                          \
  } while (0)

static RoadSegmentData street(std::initializer_list<glm::vec3> points) {
  RoadSegmentData road;
  for (auto p : points) road.samples.push_back({p});
  return road;
}
static bool valid(const GpsRoute& r, glm::vec2 start, glm::vec2 end) {
  if (r.points.size() < 2 || r.streets.size() + 1 != r.points.size() || glm::distance(r.points.front(), start) > .01f ||
      glm::distance(r.points.back(), end) > .01f)
    return false;
  float d = 0;
  for (size_t i = 1; i < r.points.size(); ++i) d += glm::distance(r.points[i - 1], r.points[i]);
  return std::abs(d - r.distanceM) < .05f;
}
int main() {
  // Picking in relief, heading-up radar and street plan; off-centre zoom anchor.
  for (float angle : {0.f, -.43f, 1.9f, 3.14f})
    for (float tilt : {0.f, .77f}) {
      AtlasProjection p({413, -72}, {320, 200}, .57f, angle, tilt);
      glm::vec2 click(256, 111), world = p.unproject(click);
      CHECK(glm::distance(p.project(world), click) < .001f);
      auto zoom = p;
      zoom.scale *= 1.7f;
      zoom.focus += world - zoom.unproject(click);
      CHECK(glm::distance(zoom.project(world), click) < .001f);
      CHECK(tilt == 0.f || p.project(world, 20).y < click.y - 1);
    }
  RoadGraph graph;
  auto main = street({{0, 0, 0}, {100, 0, 0}});
  auto crossing = street({{52, 0, -51}, {52, 0, 0}, {52, 0, 0}, {52, 0, 61}});
  graph.build({main, crossing});
  auto r = graph.route({25, 0, 3}, {55, 0, 43});
  CHECK(r.onNetwork && valid(r, {25, 3}, {55, 43}));
  CHECK(std::abs(r.distanceM - 76) < .05f);  // approach + along two streets + final 3m
  r = graph.route({10, 0, 0}, {32, 0, 0});
  CHECK(r.onNetwork && valid(r, {10, 0}, {32, 0}) && std::abs(r.distanceM - 22) < .01f);
  // T junction: a real kerb gap can connect. A parallel road or a bridge 9m
  // above the crossing must not. Disconnected points remain a direct bearing.
  graph.build({main, street({{50, 0, 3}, {50, 0, 40}})});
  CHECK(graph.route({4, 0, 0}, {50, 0, 35}).onNetwork);
  graph.build({main, street({{5, 0, 4}, {105, 0, 4}}), street({{50, 9, -40}, {50, 9, 40}})});
  CHECK(!graph.route({5, 0, 0}, {99, 0, 4}).onNetwork);
  CHECK(!graph.route({15, 0, 0}, {50, 9, 35}).onNetwork);
  auto ring = street({{0, 0, 0}, {100, 0, 0}, {100, 0, 100}, {0, 0, 100}, {0, 0, 0}});
  ring.oneWay = true;
  graph.build({ring});
  auto around = graph.route({75, 0, 0}, {25, 0, 0});
  CHECK(around.onNetwork && valid(around, {75, 0}, {25, 0}) && std::abs(around.distanceM - 350) < .01f);
  graph.build({});
  CHECK(!graph.route({0, 0, 0}, {1, 0, 50}).onNetwork);

  auto root = std::filesystem::path(WESTGATE_SOURCE_ROOT);
  WorldData w;
  std::string err;
  CHECK(w.loadFromDirectory((root / "native/assets/world").string(), &err));
  size_t fitted = 0, gables = 0;
  for (const auto& p : w.glbPlacements)
    if (p.file.starts_with("houses/") && p.hasFitFootprint) ++fitted;
  for (const auto& b : w.mapBuildings) {
    CHECK(b.height > 0 && std::isfinite(b.base));
    gables += b.roofRise > 0;
  }
  CHECK(gables == w.urbanStats.suburbanHouseCount);
  CHECK(w.mapBuildings.size() >= w.grammarBuildings.size() + fitted + 2 * gables);
  CHECK(w.surveyRoads.size() == w.roads.size() + 5);  // the five circulating lanes are map-only
  auto br = std::find_if(w.roads.begin(), w.roads.end(), [](auto& r) { return r.id == "pelican_bridge"; });
  CHECK(br != w.roads.end());
  auto deck = br->samples[br->samples.size() / 2].pos;
  int road = -1;
  auto onDeck = w.atlasGroundAt({deck.x, deck.z}, &road);
  CHECK(road >= 0 && std::abs(onDeck.y - deck.y) < .1f && onDeck.y > w.heightfield.sampleHeight(deck.x, deck.z) + 3);
  GameSession s;
  s.init(w, nullptr, nullptr);
  auto places = atlasPlaces(w, s);
  CHECK(places.size() > 30 && places[0].type == "Home" && places[1].type == "Gym");
  CHECK(places[0].symbol != places[1].symbol && places[0].position == w.spawnPos &&
        places[1].position == s.gymFloorCenter());
  CHECK(std::any_of(w.mapBuildings.begin(), w.mapBuildings.end(), [&](auto& b) {
    return b.center == glm::vec2(places[1].position.x, places[1].position.z) &&
           std::abs(b.height - IronworksPavilion::canopyY - IronworksPavilion::canopySize.y * .5f) < .01f;
  }));
  for (auto& place : places) {
    CHECK(!place.name.empty() && *place.symbol);
    CHECK(std::count_if(places.begin(), places.end(), [&](auto& p) { return p.id == place.id; }) == 1);
  }
  auto start = w.spawnPos;
  for (glm::vec3 to : {w.fightPitPos, s.gymFloorCenter()}) {
    s.placeMapPin(to, "Test pin");
    const auto& path = s.navigationRoute(w, start);
    CHECK(path.onNetwork && valid(path, {start.x, start.z}, {to.x, to.z}));
    auto moved = start + glm::vec3(1, 0, 1);
    CHECK(valid(s.navigationRoute(w, moved), {moved.x, moved.z}, {to.x, to.z}));
  }
  s.setGpsWaypoint(w.fightPitPos, "Updated objective");
  CHECK(s.hasMapPin() && s.gpsLabel() == "Test pin");  // gameplay updates cannot stomp a user pin
  auto save = std::filesystem::temp_directory_path() / "westgate-atlas-test-save.json";
  CHECK(s.saveToFile(save.string()));
  s.clearMapPin();
  CHECK(!s.hasMapPin() && s.gpsLabel() == "Updated objective");
  CHECK(s.loadFromFile(save.string()) && s.hasMapPin() && s.gpsWaypoint() == s.gymFloorCenter());
  s.clearMapPin();
  CHECK(s.navigationRoute(w, start).points.empty());
  CHECK(s.saveToFile(save.string()));
  s.init(w, nullptr, nullptr);
  CHECK(s.hasGpsWaypoint() && s.loadFromFile(save.string()) && !s.hasGpsWaypoint());
  std::filesystem::remove(save);
  std::printf("Atlas OK: %zu structure volumes (%zu fitted houses, %zu native gables), %zu destinations.\n",
              w.mapBuildings.size(), fitted, gables, places.size());
}
