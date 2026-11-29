#pragma once

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <vector>

namespace westgate {
struct RoadSegmentData;

struct GpsRoute {
  std::vector<glm::vec2> points;
  // One entry per leg: index into WorldData::surveyRoads, or -1 for a final approach / direct bearing.
  std::vector<int> streets;
  float distanceM = 0;
  bool onNetwork = false;
  void append(glm::vec2 p, int street);
  static GpsRoute direct(glm::vec2 from, glm::vec2 to);
};

// Immutable after world load. Exact polyline intersections and short, at-grade
// T-junctions only; no arbitrary proximity edges between parallel streets.
class RoadGraph {
 public:
  void build(const std::vector<RoadSegmentData>& roads);
  GpsRoute route(glm::vec3 from, glm::vec3 to) const;

 private:
  struct Edge {
    int to, street;
    float length;
  };
  struct Node {
    glm::vec3 p;
    std::vector<Edge> edges;
  };
  struct Link {
    int a, b, street;
    bool oneWay;
  };
  std::vector<Node> nodes_;
  std::vector<Link> links_;  // actual road segments, excluding junction transfers
};
}  // namespace westgate
