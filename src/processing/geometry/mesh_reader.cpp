#include "mesh_reader.hpp"

#include <cmath>
#include <limits>
#include <utility>

#include "am/foundation/log.hpp"

namespace am::geometry::detail::mesh_reader {
namespace {
// Hypothesis: above this threshold avoid quadratic ear clipping.
constexpr std::size_t ear_limit = 512;

// Work in local double coordinates. Projection along the largest normal
// component preserves a simple planar contour's winding (including CW).
Point difference(const Point& a, const Point& b) {
  return {a[0]-b[0], a[1]-b[1], a[2]-b[2]};
}
Point cross(const Point& a, const Point& b) {
  return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
}  // namespace

bool Input::refill(std::size_t n) {
  if (eof_) return false;
  end_ -= at_;
  if (end_) std::memmove(block_.data(), block_.data() + at_, end_);
  at_ = 0;
  while (end_ < n) {
    errors_.check(stop_);
    auto dest = std::span(block_).subspan(end_);
    auto amount = read_(dest);
    errors_.check(stop_);
    if (!amount) {
      eof_ = true;
      return false;
    }
    if (amount > dest.size() || (size_ && amount > *size_ - received_)) errors_.invalid();
    if (amount > max_ - received_) errors_.limit();
    received_ += amount;
    end_ += amount;
  }
  return true;
}

void Builder::end_face(bool defer) {
  if (face_.size() > 1 && face_.front() == face_.back()) face_.pop_back();
  if (defer) {
    if (face_.size() > UINT32_MAX) budget_.errors.limit();
    deferred_.push_back(static_cast<Index>(face_.size()));
    for (auto id : face_) {
      budget_.errors.check(stop_);
      deferred_.push_back(id);
    }
  } else {
    face(face_);
  }
  face_.clear();
}

void Builder::face(Face ids) {
  for (const auto id : ids) {
    budget_.errors.check(stop_);
    if (id >= points.size()) budget_.errors.invalid();
  }
  if (ids.size() < 3) return;
  if (ids.size() == 3) return triangle(ids[0], ids[1], ids[2]);
  Point normal{};
  const auto& base = points[ids[0]];
  for (std::size_t i = 2; i < ids.size(); ++i) {
    budget_.errors.check(stop_);
    const auto n = cross(difference(points[ids[i-1]], base), difference(points[ids[i]], base));
    for (int j = 0; j < 3; ++j) normal[j] += n[j];
  }
  const auto major = std::max_element(normal.begin(), normal.end(),
      [](double a, double b) { return std::abs(a) < std::abs(b); });
  x_ = (major - normal.begin() + 1) % 3;
  y_ = (x_ + 1) % 3;
  sign_ = *major < 0 ? -1 : 1;
  if (*major == 0 || !convex(ids)) {
    const auto start = mesh_.indices.size();
    if (*major != 0 && ids.size() <= ear_limit && clip(ids)) return;
    mesh_.indices.resize(start);
    if (!std::exchange(warned_, true))
      AM_LOG(warning, "processing.geometry", budget_.errors.fan_event, budget_.errors.fan_message);
  }
  for (std::size_t i = 2; i < ids.size(); ++i) {
    budget_.errors.check(stop_);
    triangle(ids[0],ids[i-1],ids[i]);
  }
}

Mesh Builder::finish() {
  auto pending = Face(deferred_);
  while (!pending.empty()) {
    budget_.errors.check(stop_);
    const auto n = pending.front();
    face(pending.subspan(1,n));
    pending = pending.subspan(1ull+n);
  }
  if (mesh_.indices.empty())
    throw Error::make(Errc::unsupported, budget_.errors.no_surface).id("am.model.no_surface");
  std::pmr::vector<Index> mapping(&budget_);
  // Only actual vertices read from the stream determine this allocation.
  for (std::size_t i = 0; i < points.size(); ++i) {
    budget_.errors.check(stop_);
    mapping.push_back(UINT32_MAX);
  }
  auto& bounds = mesh_.bounds;
  bounds.min = bounds.max = points[mesh_.indices.front()];
  for (auto i : mesh_.indices) {
    budget_.errors.check(stop_);
    if (mapping[i] != UINT32_MAX) continue;
    mapping[i] = 0;
    for (int j = 0; j < 3; ++j) {
      bounds.min[j] = std::min(bounds.min[j],points[i][j]);
      bounds.max[j] = std::max(bounds.max[j],points[i][j]);
    }
  }
  const Point center{bounds.center(0),bounds.center(1),bounds.center(2)};
  for (std::size_t i = 0; i < points.size(); ++i) {
    budget_.errors.check(stop_);
    if (mapping[i] == UINT32_MAX) continue;
    Position point;
    for (int j = 0; j < 3; ++j) {
      const auto v = points[i][j] - center[j];
      if (std::abs(v) > std::numeric_limits<float>::max()) budget_.errors.invalid();
      point[j] = static_cast<float>(v);
    }
    if (sizeof(Position) * (mesh_.positions.size()+1) + sizeof(Index) * mesh_.indices.size() > buffers_) budget_.errors.limit();
    mapping[i] = static_cast<Index>(mesh_.positions.size());
    budget_.grow(mesh_.positions, 1);
    mesh_.positions.push_back(point);
  }
  for (auto& id : mesh_.indices) {
    budget_.errors.check(stop_);
    id = mapping[id];
  }
  return std::move(mesh_);
}

void Builder::triangle(Index a, Index b, Index c) {
  if (cross(difference(points[b],points[a]), difference(points[c],points[a])) == Point{}) return;
  if (mesh_.indices.size() > INT32_MAX - 3 || (mesh_.indices.size()+3)*sizeof(Index) > buffers_) budget_.errors.limit();
  budget_.grow(mesh_.indices, 3);
  mesh_.indices.push_back(a);
  mesh_.indices.push_back(b);
  mesh_.indices.push_back(c);
}

double Builder::turn(Index a, Index b, Index c) const {
  const auto& p = points[a];
  const auto& q = points[b];
  const auto& r = points[c];
  return sign_ * ((q[x_] - p[x_]) * (r[y_] - p[y_]) - (q[y_] - p[y_]) * (r[x_] - p[x_]));
}

bool Builder::convex(Face f) const {
  // Consistent local turns alone also admit stars. Edge directions must
  // make exactly one revolution, crossing the horizontal twice.
  int changes = 0;
  auto upper = [&](Index a, Index b) {
    return points[b][y_] == points[a][y_] ? points[b][x_] > points[a][x_] : points[b][y_] > points[a][y_];
  };
  auto a = f[f.size()-2], b = f.back();
  for (auto c : f) {
    budget_.errors.check(stop_);
    if (turn(a,b,c) < 0) return false;
    if (upper(a,b) != upper(b,c)) ++changes;
    a = b;
    b = c;
  }
  return changes == 2;
}

bool Builder::intersects(Index a, Index b, Index c, Index d) const {
  for (auto axis : {x_,y_}) {
    const auto [lo,hi] = std::minmax(points[a][axis],points[b][axis]);
    if (std::max(points[c][axis],points[d][axis]) < lo || std::min(points[c][axis],points[d][axis]) > hi)
      return false;
  }
  const auto same = [](double u, double v) { return (u > 0 && v > 0) || (u < 0 && v < 0); };
  return !same(turn(a,b,c),turn(a,b,d)) && !same(turn(c,d,a),turn(c,d,b));
}

// Only bounded, non-convex faces reach this path. Keep the number of
// blocking vertices for each ear so each cut costs linear time.
bool Builder::clip(Face f) {
  struct Node { std::size_t prev, next; int blockers; };
  std::pmr::vector<Node> ring(&budget_);
  const auto n = f.size();
  for (std::size_t i = 0; i < n; ++i) {
    budget_.errors.check(stop_);
    ring.push_back({(i+n-1)%n,(i+1)%n,0});
    for (auto j = i+2; j < n; ++j) {
      if ((j+1)%n == i) continue;
      if (intersects(f[i],f[(i+1)%n],f[j],f[(j+1)%n])) return false;
    }
  }
  auto inside = [&](std::size_t i, std::size_t k) {
    const auto a = f[ring[i].prev], b = f[i], c = f[ring[i].next], p = f[k];
    return turn(a,b,p) >= 0 && turn(b,c,p) >= 0 && turn(c,a,p) >= 0;
  };
  auto update = [&](std::size_t i) {
    auto& node = ring[i];
    node.blockers = -1;
    if (turn(f[node.prev],f[i],f[node.next]) <= 0) return;
    node.blockers = 0;
    for (auto j = ring[node.next].next; j != node.prev; j = ring[j].next) {
      budget_.errors.check(stop_);
      if (inside(i,j)) ++node.blockers;
    }
  };
  for (std::size_t i = 0; i < n; ++i) update(i);
  std::size_t ear = 0;
  for (auto left = n; left > 3; --left) {
    const auto start = ear;
    while (ring[ear].blockers != 0) {
      ear = ring[ear].next;
      if (ear == start) return false;
    }
    const auto a = ring[ear].prev, b = ring[ear].next;
    triangle(f[a],f[ear],f[b]);
    ring[a].next = b;
    ring[b].prev = a;
    for (auto i = ring[b].next; i != a; i = ring[i].next) {
      budget_.errors.check(stop_);
      if (ring[i].blockers > 0 && inside(i,ear)) --ring[i].blockers;
    }
    ear = b;
    if (left > 4) {
      update(a);
      update(b);
    }
  }
  triangle(f[ring[ear].prev],f[ear],f[ring[ear].next]);
  return true;
}
}  // namespace am::geometry::detail::mesh_reader
