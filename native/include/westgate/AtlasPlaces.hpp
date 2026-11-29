#pragma once
#include <glm/vec3.hpp>
#include <string_view>
#include <vector>

namespace westgate {
class GameSession;
struct WorldData;
enum class PlaceSource { None, Sector, Gym, Pit, Apartment, Shop, Chapter, Business, Race, SpeedTrap, Runway };
enum class PlaceGroup { All, Places, Activities, Story };
struct PlaceId {
  PlaceSource source = PlaceSource::None;
  int index = 0;
  bool operator==(const PlaceId&) const = default;
};
struct AtlasPlace {
  PlaceId id;
  PlaceGroup group;
  glm::vec3 position;
  std::string_view name, type;
  const char* symbol;
};
// Ordered by display priority: the radar, chart, hit targets and directory use
// the same records. Strings borrow the session/world, and are valid this frame.
std::vector<AtlasPlace> atlasPlaces(const WorldData&, const GameSession&);
}  // namespace westgate
