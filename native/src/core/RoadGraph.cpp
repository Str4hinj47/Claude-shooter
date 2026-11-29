#include "westgate/RoadGraph.hpp"
#include "westgate/WorldData.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <unordered_map>

namespace westgate {
namespace {
glm::vec2 xz(glm::vec3 p) { return {p.x, p.z}; }
float cross(glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; }
float fraction(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
  const auto d = b - a;
  return std::clamp(glm::dot(p - a, d) / std::max(1e-8f, glm::dot(d, d)), 0.f, 1.f);
}
constexpr float kGradeTolerance = 2.5f;
constexpr float kMaxJunctionGap = 8.f;
}  // namespace

void GpsRoute::append(glm::vec2 p, int street) {
  if (!points.empty()) {
    const float length = glm::distance(points.back(), p);
    if (length < 0.001f) return;
    streets.push_back(street);
    distanceM += length;
    onNetwork |= street >= 0;
  }
  points.push_back(p);
}
GpsRoute GpsRoute::direct(glm::vec2 from, glm::vec2 to) {
  GpsRoute r;
  r.append(from, -1);
  r.append(to, -1);
  return r;
}

void RoadGraph::build(const std::vector<RoadSegmentData>& roads) {
  nodes_.clear();
  links_.clear();
  struct Segment {
    int a, b, street;
    bool first, last;
    std::vector<std::pair<float, int>> cuts;
  };
  std::vector<Segment> segs;
  auto node = [&](glm::vec3 p) {
    nodes_.push_back({p, {}});
    return int(nodes_.size()) - 1;
  };
  auto connect = [&](int a, int b, int street) {
    if (a == b) return;
    const float len = glm::distance(xz(nodes_[a].p), xz(nodes_[b].p));
    bool oneWay = street >= 0 && roads[street].oneWay;
    nodes_[a].edges.push_back({b, street, len});
    if (!oneWay) nodes_[b].edges.push_back({a, street, len});
    if (street >= 0) links_.push_back({a, b, street, oneWay});
  };
  for (int r = 0; r < int(roads.size()); ++r) {
    const auto& samples = roads[r].samples;
    if (samples.size() < 2) continue;
    const size_t begin = segs.size();
    const int first = node(samples.front().pos);
    int a = first;
    for (size_t i = 1; i < samples.size(); ++i) {
      if (glm::distance(xz(nodes_[a].p), xz(samples[i].pos)) < .01f) continue;
      int b = i + 1 == samples.size() && glm::distance(samples[i].pos, nodes_[first].p) < .01f ? first
                                                                                               : node(samples[i].pos);
      segs.push_back({a, b, r, segs.size() == begin, false, {{0, a}, {1, b}}});
      a = b;
    }
    if (segs.size() > begin) segs.back().last = true;
  }
  auto cut = [&](Segment& s, float t) {
    for (auto [f, id] : s.cuts)
      if (std::abs(f - t) < .0001f) return id;
    int id = node(glm::mix(nodes_[s.a].p, nodes_[s.b].p, t));
    s.cuts.emplace_back(t, id);
    return id;
  };
  auto intersect = [&](Segment& s, Segment& other) {
    if (s.street == other.street) return;  // consecutive samples already share a node
    const auto a = nodes_[s.a].p, b = nodes_[s.b].p, c = nodes_[other.a].p, d = nodes_[other.b].p;
    const auto u = xz(b - a), v = xz(d - c);
    const float denom = cross(u, v);
    if (std::abs(denom) > 1e-6f) {
      float t = cross(xz(c - a), v) / denom, q = cross(xz(c - a), u) / denom;
      if (t >= 0 && t <= 1 && q >= 0 && q <= 1) {
        if (std::abs(glm::mix(a.y, b.y, t) - glm::mix(c.y, d.y, q)) <= kGradeTolerance)
          connect(cut(s, t), cut(other, q), -1);
        return;
      }
    }
    // Some authored road ends stop at a kerb, not the crossed centreline.
    auto meet = [&](int end, Segment& target, bool available) {
      if (!available) return;
      const auto p = nodes_[end].p, l = nodes_[target.a].p, r = nodes_[target.b].p;
      float t = fraction(xz(p), xz(l), xz(r));
      const auto q = glm::mix(l, r, t);
      const float gap = glm::distance(xz(p), xz(q));
      // Ring approaches were explicitly extended to the circulating lane.
      if ((roads[s.street].oneWay || roads[other.street].oneWay) && gap > .25f) return;
      const bool atTip = (t == 0 && target.first) || (t == 1 && target.last);
      // A near miss along a parallel carriageway isn't an intersection.
      if (gap > .3f &&
          ((!atTip && (t == 0 || t == 1)) || std::abs(glm::dot(glm::normalize(u), glm::normalize(v))) > .94f))
        return;
      if (gap <= std::min(kMaxJunctionGap, roads[target.street].width * .5f) && std::abs(p.y - q.y) <= kGradeTolerance)
        connect(end, cut(target, t), -1);
    };
    meet(s.a, other, s.first);
    meet(s.b, other, s.last);
    meet(other.a, s, other.first);
    meet(other.b, s, other.last);
  };
  std::unordered_map<uint64_t, std::vector<int>> grid;
  std::vector<int> seen(segs.size(), -1);
  for (int i = 0; i < int(segs.size()); ++i) {
    auto& s = segs[i];
    const auto a = xz(nodes_[s.a].p), b = xz(nodes_[s.b].p);
    const auto lo = glm::floor((glm::min(a, b) - kMaxJunctionGap) / 40.f),
               hi = glm::floor((glm::max(a, b) + kMaxJunctionGap) / 40.f);
    for (int x = int(lo.x); x <= int(hi.x); ++x)
      for (int z = int(lo.y); z <= int(hi.y); ++z) {
        auto& bin = grid[(uint64_t(uint32_t(x)) << 32) | uint32_t(z)];
        for (int j : bin)
          if (seen[j] != i) {
            seen[j] = i;
            intersect(s, segs[j]);
          }
        bin.push_back(i);
      }
  }
  for (auto& s : segs) {
    std::sort(s.cuts.begin(), s.cuts.end());
    for (size_t i = 1; i < s.cuts.size(); ++i) connect(s.cuts[i - 1].second, s.cuts[i].second, s.street);
  }
}

GpsRoute RoadGraph::route(glm::vec3 from, glm::vec3 to) const {
  auto direct = [&] { return GpsRoute::direct(xz(from), xz(to)); };
  if (links_.empty() || glm::distance(xz(from), xz(to)) < 12.f) return direct();
  struct Snap {
    const Link* link = nullptr;
    glm::vec2 p{};
    float t = 0;
    float score = 165.f * 165.f;
  };
  auto snap = [&](glm::vec3 p) {
    Snap best;
    for (const auto& l : links_) {
      auto a = nodes_[l.a].p, b = nodes_[l.b].p;
      float t = fraction(xz(p), xz(a), xz(b));
      auto q = glm::mix(a, b, t);
      const auto delta = p - q;
      const float score = glm::dot(delta, delta);  // pick the correct deck of an overpass
      if (score < best.score) best = {&l, xz(q), t, score};
    }
    return best;
  };
  const auto start = snap(from), end = snap(to);
  if (!start.link || !end.link) return direct();
  GpsRoute out;
  out.append(xz(from), -1);
  out.append(start.p, -1);
  if (start.link != end.link || (start.link->oneWay && start.t > end.t)) {
    // Virtual start/end vertices on link interiors. Seed both ends of the
    // start link; Euclidean A* remains admissible for every network edge.
    struct Step {
      int parent = -1, street = -1;
      float cost = std::numeric_limits<float>::infinity();
    };
    std::vector<Step> steps(nodes_.size());
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    auto lowerBound = [&](int n) { return glm::distance(xz(nodes_[n].p), end.p); };
    for (int n : {start.link->a, start.link->b}) {
      if (n == start.link->a && start.link->oneWay && start.t > 0) continue;
      steps[n] = {-1, start.link->street, glm::distance(start.p, xz(nodes_[n].p))};
      open.emplace(steps[n].cost + lowerBound(n), n);
    }
    int finish = -1;
    while (!open.empty()) {
      const auto [f, n] = open.top();
      open.pop();
      if (f > steps[n].cost + lowerBound(n)) continue;
      if (n == end.link->a || (n == end.link->b && (!end.link->oneWay || end.t == 1))) {
        finish = n;
        break;
      }
      for (auto e : nodes_[n].edges) {
        float cost = steps[n].cost + e.length;
        if (cost >= steps[e.to].cost) continue;
        steps[e.to] = {n, e.street, cost};
        open.emplace(cost + lowerBound(e.to), e.to);
      }
    }
    if (finish < 0) return direct();
    std::vector<int> back;
    for (int n = finish; n >= 0; n = steps[n].parent) back.push_back(n);
    for (auto i = back.rbegin(); i != back.rend(); ++i) out.append(xz(nodes_[*i].p), steps[*i].street);
  }
  out.append(end.p, end.link->street);
  out.append(xz(to), -1);
  return out;
}
}  // namespace westgate
