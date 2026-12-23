#include "NavigationSystem.h"

#include "../EntityPosition.h"
#include "../PointText.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Transform.h"
#include "../components/WildAnimal.h"
#include "TimeSystem.h"

#include "nav/NavCoords.h"
#include "nav/NavInputBuilder.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallSides.h>

#include <core/IntegerDivision.h>
#include <nav/LimitPolygon.h>
#include <nav/PathQuery.h>
#include <predicates/Predicates.h>
#include <vision/SightHeight.h>

#include <cedar/utils/Log.h>

#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkManager.h>
#include <world/coordinates/WorldGrid.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <stop_token>
#include <thread>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		namespace gnav = geometry::nav;

		using Clock = std::chrono::steady_clock;

		constexpr std::size_t  kUnlimited = std::numeric_limits<std::size_t>::max();

		double msSince(Clock::time_point start) {
			return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
		}

		std::int64_t radiusMm(float meters) { return static_cast<std::int64_t>(std::llround(static_cast<double>(meters) * 1000.0)); }

		// Squared distance and closest-point-on-segment, in meters.
		float dist2(glm::vec2 a, glm::vec2 b) {
			const float dx = a.x - b.x;
			const float dy = a.y - b.y;
			return dx * dx + dy * dy;
		}
		glm::vec2 closestOnSegment(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
			const glm::vec2 ab	  = b - a;
			const float		denom = ab.x * ab.x + ab.y * ab.y;
			float			t	  = denom > 1e-9F ? ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / denom : 0.0F;
			t					  = t < 0.0F ? 0.0F : (t > 1.0F ? 1.0F : t);
			return glm::vec2{a.x + t * ab.x, a.y + t * ab.y};
		}

		// Closest point to `p` on the triangle (a,b,c) -- the nearer of its three edge projections --
		// with that squared distance. A point inside still resolves to its nearest edge, which is what
		// the callers want (they then bias toward the centroid for an unambiguous in-face locate).
		struct ClosestPoint {
			glm::vec2 point;
			float	  dist2;
		};
		ClosestPoint closestPointOnTriangle(glm::vec2 p, glm::vec2 a, glm::vec2 b, glm::vec2 c) {
			glm::vec2 cand = closestOnSegment(p, a, b);
			float	  cd2  = dist2(p, cand);
			if (const glm::vec2 p2 = closestOnSegment(p, b, c); dist2(p, p2) < cd2) {
				cand = p2;
				cd2	 = dist2(p, p2);
			}
			if (const glm::vec2 p3 = closestOnSegment(p, c, a); dist2(p, p3) < cd2) {
				cand = p3;
				cd2	 = dist2(p, p3);
			}
			return {cand, cd2};
		}

		// The point `meters` from `anchor`, in the mesh's millimetres: the start plus the rounded difference
		// (world-coordinates.md 4).
		geometry::Vec2i64 offsetMillimeters(const geometry::Vec2i64& anchor, glm::vec2 meters) {
			constexpr double kPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
			return geometry::offsetRounded(anchor, static_cast<double>(meters.x) * kPerMeter, static_cast<double>(meters.y) * kPerMeter);
		}

		// The mesh as a search reads it: metres from an anchor in its millimetres, so the floats keep their
		// precision near the anchor however far it is from the sheet's origin (world-coordinates.md 3.1).
		// Every metre value a search handles is in this frame, read the short way round from the anchor.
		struct Anchored {
			const gnav::PatchableMesh& mesh;
			geometry::Vec2i64		   anchor;

			[[nodiscard]] glm::vec2 meters(const geometry::Vec2i64& millimeters) const {
				return nav::offsetMeters(geometry::relative(millimeters, anchor, mesh.period()));
			}
			[[nodiscard]] geometry::Vec2i64 millimeters(glm::vec2 meters) const { return offsetMillimeters(anchor, meters); }
			[[nodiscard]] std::int32_t		locate(glm::vec2 meters) const { return mesh.locate(millimeters(meters)); }
		};

		// Where a search asked at a world point runs: anchored at its millimetres on its sheet, the point
		// itself a fraction of a millimetre from there. An answer goes back as the anchor's point plus the
		// answer's offset, to the nanometre, and is the asked point itself when the search kept it.
		struct AskedAt {
			geometry::Vec2i64 anchor;
			world::WorldPoint anchorPoint;
			glm::vec2		  asked;

			[[nodiscard]] std::optional<world::WorldPoint> answer(world::WorldPoint point, const std::optional<glm::vec2>& found) const {
				if (!found.has_value()) {
					return std::nullopt;
				}
				return *found == asked ? point : anchorPoint + glm::dvec2(*found);
			}
			// `point` in this frame.
			[[nodiscard]] glm::vec2 offsetTo(world::WorldPoint point) const {
				return nav::offsetMeters(geometry::relative(nav::sheetMillimeters(point), anchor, nav::sheetPeriodMillimeters(anchorPoint.sheet()))) +
					   world::offset(nav::sheetPoint(point.sheet(), nav::sheetMillimeters(point)), point);
			}
		};
		AskedAt askedAt(world::WorldPoint point) {
			const geometry::Vec2i64 anchor		= nav::sheetMillimeters(point);
			const world::WorldPoint anchorPoint = nav::sheetPoint(point.sheet(), anchor);
			return {anchor, anchorPoint, world::offset(anchorPoint, point)};
		}

		struct TriangleMeters {
			glm::vec2 a;
			glm::vec2 b;
			glm::vec2 c;
		};
		TriangleMeters trianglePoints(const Anchored& mesh, const gnav::NavTriangle& t) {
			const auto& vertices = mesh.mesh.vertices();
			return {mesh.meters(vertices[t.v[0]]), mesh.meters(vertices[t.v[1]]), mesh.meters(vertices[t.v[2]])};
		}

		// Squared distance from p to the triangle: 0 inside it.
		float triangleDist2(glm::vec2 p, const TriangleMeters& t) {
			const auto side = [](glm::vec2 a, glm::vec2 b, glm::vec2 q) { return (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x); };
			const float s0 = side(t.a, t.b, p);
			const float s1 = side(t.b, t.c, p);
			const float s2 = side(t.c, t.a, p);
			if ((s0 >= 0.0F && s1 >= 0.0F && s2 >= 0.0F) || (s0 <= 0.0F && s1 <= 0.0F && s2 <= 0.0F)) {
				return 0.0F;
			}
			return closestPointOnTriangle(p, t.a, t.b, t.c).dist2;
		}

		// Visits the triangles of `mesh` nearest `p` first, from the one holding it outward over
		// adjacency, so a search touches only the triangles nearer than its answer. `visit` takes the
		// triangle's id and corners and returns
		// the squared distance the search has settled for so far, and the walk stops once every
		// triangle left is farther. Off the mesh it visits nothing.
		template <typename Visit> void nearestFirst(const Anchored& mesh, glm::vec2 p, Visit visit) {
			const std::int32_t start = mesh.locate(p);
			if (start < 0) {
				return;
			}
			using Entry = std::pair<float, std::int32_t>;
			std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
			std::unordered_set<std::int32_t>								 seen{start};
			open.push({0.0F, start});
			float settled = std::numeric_limits<float>::infinity();
			while (!open.empty() && open.top().first <= settled) {
				const std::int32_t t = open.top().second;
				open.pop();
				const gnav::NavTriangle& tri = mesh.mesh.triangles()[static_cast<std::size_t>(t)];
				settled						 = std::min(settled, visit(t, trianglePoints(mesh, tri)));
				for (const std::int32_t n : tri.neighbor) {
					if (n >= 0 && seen.insert(n).second) {
						open.push({triangleDist2(p, trianglePoints(mesh, mesh.mesh.triangles()[static_cast<std::size_t>(n)])), n});
					}
				}
			}
		}

		// The first nudge from a face's edge toward its centroid that locates in the face, else the
		// centroid when it does: a long face is not walked a fixed share of its size away from where it
		// was asked. nullopt when neither locates there (a face under the nudge's size across).
		constexpr float			 kIntoFaceMeters = 0.01F;
		std::optional<glm::vec2> intoFace(const Anchored& mesh, std::int32_t t, glm::vec2 onEdge, glm::vec2 centroid) {
			const glm::vec2 inward = centroid - onEdge;
			const float		length = std::sqrt(inward.x * inward.x + inward.y * inward.y);
			for (float step = kIntoFaceMeters; step < length; step *= 2.0F) {
				const glm::vec2 p = onEdge + inward * (step / length);
				if (mesh.locate(p) == t) {
					return p;
				}
			}
			return mesh.locate(centroid) == t ? std::optional<glm::vec2>(centroid) : std::nullopt;
		}

		// Nearest point on `mesh` to `meters` whose face passes `faceOk` (given the triangle id), moved
		// just inside that face so it locates there, or nullopt when no face does. A face no point
		// locates in is passed over for the next.
		template <typename FaceOk>
		std::optional<glm::vec2> nearestFaceOnMesh(const Anchored& mesh, glm::vec2 meters, const FaceOk& faceOk) {
			std::optional<glm::vec2> best;
			float					 bestD2 = 0.0F;
			constexpr float			 kNone	= std::numeric_limits<float>::infinity();
			nearestFirst(mesh, meters, [&](std::int32_t t, const TriangleMeters& tri) {
				if (!faceOk(t)) {
					return best.has_value() ? bestD2 : kNone;
				}
				const ClosestPoint cp = closestPointOnTriangle(meters, tri.a, tri.b, tri.c);
				if (!best.has_value() || cp.dist2 < bestD2) {
					if (const std::optional<glm::vec2> in = intoFace(mesh, t, cp.point, (tri.a + tri.b + tri.c) / 3.0F)) {
						best   = in;
						bestD2 = cp.dist2;
					}
				}
				return best.has_value() ? bestD2 : kNone;
			});
			return best;
		}

		template <typename FaceOk> bool pointOnFace(const gnav::PatchableMesh& mesh, const geometry::Vec2i64& pointMm, const FaceOk& faceOk) {
			const std::int32_t tri = mesh.locate(pointMm);
			return tri >= 0 && faceOk(mesh.triangles()[static_cast<std::size_t>(tri)]);
		}

		// Walkable for the most optimistic belief: only common-knowledge terrain (water, placed obstacles) blocks.
		bool terrainWalkable(const Anchored& mesh, glm::vec2 meters) {
			return pointOnFace(mesh.mesh, mesh.millimeters(meters), [](const gnav::NavTriangle& t) { return gnav::terrainTraversable(t); });
		}

		// The tag a placed obstacle's ring carries. Its faces block routes.
		bool isDetailTag(std::int64_t tag) {
			return tag == nav::kProvenancePlaced;
		}

		// Ground a mover may stand on: terrain-walkable, or inside a placed obstacle, which the snap
		// moves it out of.
		bool moverFace(const gnav::NavTriangle& t) {
			return gnav::terrainTraversable(t) || isDetailTag(t.faceBlocker);
		}

		// Walkable in truth: a solid wall face blocks, a door's span passes.
		bool truthWalkable(const Anchored& mesh, glm::vec2 meters) {
			return pointOnFace(mesh.mesh, mesh.millimeters(meters), [](const gnav::NavTriangle& t) { return gnav::truthTraversable(t); });
		}

		// Triangle `tri`'s face with the placed obstacles over it taken away, classified from the rest
		// of its cover as the mesh classifies it: the ground beneath, which building and the landing
		// read (a placed obstacle is a clear task to them, not a blocker), water under it included.
		gnav::NavTriangle groundBeneath(const gnav::PatchableMesh& mesh, std::int32_t tri) {
			gnav::NavTriangle face = mesh.triangles()[static_cast<std::size_t>(tri)];
			if (!isDetailTag(face.faceBlocker)) {
				return face;
			}
			std::vector<const gnav::SampleRing*> containing;
			for (const gnav::RingId r : mesh.cover(tri)) {
				if (r == gnav::kGroundToken) {
					continue;
				}
				const gnav::RegisteredRing& ring = mesh.ring(r);
				if (!isDetailTag(ring.polygon.provenanceId)) {
					containing.push_back(&ring.sample);
				}
			}
			const gnav::FaceTags tags = gnav::classifyCover(containing);
			face.faceBlocker		  = tags.blocker;
			face.faceOpening		  = tags.opening;
			return face;
		}
		bool buildableOnceClearedFace(const gnav::PatchableMesh& mesh, std::int32_t tri) {
			return gnav::terrainTraversable(groundBeneath(mesh, tri)) && !nav::faceInFord(mesh, tri);
		}
		// Buildable with nothing to clear first: a placed obstacle blocks, as it does a mover.
		bool buildableNowFace(const gnav::PatchableMesh& mesh, std::int32_t tri) {
			return gnav::terrainTraversable(mesh.triangles()[static_cast<std::size_t>(tri)]) && !nav::faceInFord(mesh, tri);
		}
		bool landingFace(const gnav::PatchableMesh& mesh, std::int32_t tri) {
			return gnav::truthTraversable(groundBeneath(mesh, tri));
		}
		template <typename Face> bool pointOnGround(const gnav::PatchableMesh& mesh, const geometry::Vec2i64& pointMm, const Face& face) {
			const std::int32_t tri = mesh.locate(pointMm);
			return tri >= 0 && face(mesh, tri);
		}

		// --- Built-wall collision-band clearance (recovery-snap side) ----------------
		// The recovery snap must land OUTSIDE the band WallCollisionSystem pushes agents out of,
		// or the two oscillate. These take WallCollisionSystem's band (construction::wallBand: flat
		// at a free end, round at a joined one) with its pathable door-gap spans exempt.

		constexpr float kClearMarginMeters = NavigationSystem::kStandMarginMeters; // so a re-locate isn't borderline
		// How far past the margin a band pushes a disc: nav's lattice unit, so a point a search settled stays
		// outside the margin when it is asked about again from another anchor, where it reads a few ulps off.
		constexpr float kSettleMeters = 0.001F;

		struct BuiltBand {
			// Its ends in a search's frame once read into it (bandsIn); as resolved, in the frame at its first end.
			construction::WallBand				 shape;
			// Its ends in sheet millimetres, exact: what a search's frame reads them from.
			geometry::Vec2i64					 startMillimeters;
			geometry::Vec2i64					 endMillimeters;
			// Centreline [t0,t1] of pathable openings, shared so a band read into a search's frame copies none.
			std::shared_ptr<const std::vector<std::pair<float, float>>> doorSpans;
		};

		float closestParam(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
			const glm::vec2 ab	  = b - a;
			const float		denom = ab.x * ab.x + ab.y * ab.y;
			if (denom <= 1e-12F) {
				return 0.0F;
			}
			const float t = ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / denom;
			return t < 0.0F ? 0.0F : (t > 1.0F ? 1.0F : t);
		}

		std::vector<BuiltBand> resolveBuiltBands(const construction::ConstructionWorld* cw) {
			std::vector<BuiltBand> bands;
			if (cw == nullptr) {
				return bands;
			}
			namespace cons			 = construction;
			const auto&		registry = assets::ConstructionRegistry::Get();
			constexpr float kMmPerM	 = 1000.0F;
			bands.reserve(cw->segments().size());
			for (const cons::WallSegment& seg : cw->segments()) {
				if (seg.state != cons::FoundationState::Built) {
					continue;
				}
				const cons::Vertex* first = cw->getVertex(seg.v0);
				const cons::Vertex* second = cw->getVertex(seg.v1);
				if (first == nullptr || second == nullptr) {
					continue;
				}
				const std::optional<cons::WallBand> wallBand = cons::wallBand(*cw, world::Frame::at(first->point), seg);
				if (!wallBand.has_value()) {
					continue;
				}
				BuiltBand band{
					.shape			  = *wallBand,
					.startMillimeters = nav::sheetMillimeters(first->point),
					.endMillimeters	  = nav::sheetMillimeters(second->point),
					.doorSpans		  = nullptr,
				};
				std::vector<std::pair<float, float>> spans;

				const float dx			= (band.shape.end.x - band.shape.start.x) * kMmPerM;
				const float dy			= (band.shape.end.y - band.shape.start.y) * kMmPerM;
				const float segLengthMm = std::sqrt(dx * dx + dy * dy);
				if (segLengthMm > 0.0F) {
					for (const cons::Opening& op : cw->openings()) {
						if (op.segment != seg.id || op.state != cons::FoundationState::Built) {
							continue;
						}
						const auto* type = registry.getOpeningType(op.type);
						if (type == nullptr || !type->pathable) {
							continue;
						}
						const float halfExtent = (static_cast<float>(type->widthMm) * 0.5F) / segLengthMm;
						spans.emplace_back(std::clamp(op.t - halfExtent, 0.0F, 1.0F), std::clamp(op.t + halfExtent, 0.0F, 1.0F));
					}
				}
				if (!spans.empty()) {
					band.doorSpans = std::make_shared<const std::vector<std::pair<float, float>>>(std::move(spans));
				}
				bands.push_back(std::move(band));
			}
			return bands;
		}

		bool inDoorSpan(const BuiltBand& band, float t) {
			return band.doorSpans != nullptr && std::any_of(band.doorSpans->begin(), band.doorSpans->end(), [t](const std::pair<float, float>& span) {
					   return t >= span.first && t <= span.second;
				   });
		}

		// True when `p` is clear of every built band for an agent of radius r.
		bool clearOfBands(glm::vec2 p, float r, const std::vector<BuiltBand>& bands) {
			for (const BuiltBand& band : bands) {
				if (band.shape.overlaps(p, r) && !inDoorSpan(band, closestParam(p, band.shape.start, band.shape.end))) {
					return false;
				}
			}
			return true;
		}

		// Push `p` out of every band within r + margin of it, to r + margin + kSettleMeters, with the same 2-iteration
		// relaxation WallCollisionSystem uses so a corner settles against both walls.
		glm::vec2 ejectFromBands(glm::vec2 p, float r, const std::vector<BuiltBand>& bands) {
			for (int iter = 0; iter < 2; ++iter) {
				for (const BuiltBand& band : bands) {
					if (band.shape.overlaps(p, r + kClearMarginMeters) && !inDoorSpan(band, closestParam(p, band.shape.start, band.shape.end))) {
						p += band.shape.offsetClear(p, r + kClearMarginMeters + kSettleMeters);
					}
				}
			}
			return p;
		}

		bool crossableFace(const gnav::PatchableMesh& mesh, std::int32_t t) {
			return t >= 0 && gnav::terrainTraversable(mesh.triangles()[static_cast<std::size_t>(t)]);
		}

		// The nearest point closer than `r` to `p` on an edge between a face a route crosses (water and
		// placed obstacles block, walls read open) and one that blocks or no face at all (the mesh's
		// edge), walked to over crossable faces from p's; nullopt when there is none. `p` itself when it
		// stands on no crossable face.
		std::optional<glm::vec2> blockedWithin(const Anchored& mesh, glm::vec2 p, float r) {
			const std::int32_t start = mesh.locate(p);
			if (!crossableFace(mesh.mesh, start)) {
				return p;
			}
			std::vector<std::int32_t>		 open{start};
			std::unordered_set<std::int32_t> seen{start};
			std::optional<glm::vec2>		 nearest;
			float							 nearestD2 = r * r;
			while (!open.empty()) {
				const std::int32_t t = open.back();
				open.pop_back();
				const gnav::NavTriangle&	   tri = mesh.mesh.triangles()[static_cast<std::size_t>(t)];
				const TriangleMeters		   m   = trianglePoints(mesh, tri);
				const std::array<glm::vec2, 3> corner{m.a, m.b, m.c};
				for (std::size_t e = 0; e < 3; ++e) {
					const glm::vec2 q  = closestOnSegment(p, corner[e], corner[(e + 1) % 3]);
					const float		d2 = dist2(p, q);
					if (d2 >= r * r) {
						continue;
					}
					const std::int32_t across = tri.neighbor[e];
					if (!crossableFace(mesh.mesh, across)) {
						if (d2 < nearestD2) {
							nearest	  = q;
							nearestD2 = d2;
						}
					} else if (seen.insert(across).second) {
						open.push_back(across);
					}
				}
			}
			return nearest;
		}

		// `p` moved until a disc of `r` round it is clear of every blocked edge (blockedWithin) and every
		// built band, each push straight away from the nearest thing it overlaps; nullopt when a few
		// pushes don't clear it (a pocket narrower than the disc) or it leaves crossable ground.
		constexpr int			 kClearPushes = 4;
		std::optional<glm::vec2> pushedClear(const Anchored& mesh, glm::vec2 p, float r, const std::vector<BuiltBand>& bands) {
			for (int push = 0; push < kClearPushes; ++push) {
				p									 = ejectFromBands(p, r, bands);
				const std::optional<glm::vec2> block = blockedWithin(mesh, p, r);
				if (!block.has_value()) {
					return clearOfBands(p, r, bands) ? std::optional<glm::vec2>(p) : std::nullopt;
				}
				const glm::vec2 away = p - *block;
				const float		d	 = std::sqrt(dist2(p, *block));
				if (d <= 0.0F) {
					return std::nullopt;
				}
				p = *block + away * ((r + kClearMarginMeters) / d);
			}
			return std::nullopt;
		}

		// Nearest point to `meters` within sqrt(limitDistanceSquared) where a disc of `r` stands clear (pushedClear) and
		// `accept` takes: per crossable face, `meters` itself when it lies there, else its nearest point
		// nudged into the face, and the face's centroid, each pushed clear.
		template <typename Accept>
		std::optional<glm::vec2> nearestStandableWhere(const Anchored& mesh, glm::vec2 meters, float r, const std::vector<BuiltBand>& bands,
													   float limitDistanceSquared, Accept accept) {
			std::optional<glm::vec2> best;
			float					 bestD2	  = 0.0F;
			const auto				 consider = [&](std::optional<glm::vec2> p) {
				  if (!p.has_value()) {
					  return;
				  }
				  const std::optional<glm::vec2> clear = pushedClear(mesh, *p, r, bands);
				  if (clear.has_value() && dist2(meters, *clear) <= limitDistanceSquared && (!best.has_value() || dist2(meters, *clear) < bestD2) &&
					  accept(*clear)) {
					  best	 = clear;
					  bestD2 = dist2(meters, *clear);
				  }
			};
			nearestFirst(mesh, meters, [&](std::int32_t t, const TriangleMeters& tri) {
				if (crossableFace(mesh.mesh, t)) {
					const glm::vec2 centroid = (tri.a + tri.b + tri.c) / 3.0F;
					consider(mesh.locate(meters) == t
								 ? std::optional<glm::vec2>(meters)
								 : intoFace(mesh, t, closestPointOnTriangle(meters, tri.a, tri.b, tri.c).point, centroid));
					consider(intoFace(mesh, t, centroid, centroid));
				}
				return best.has_value() ? bestD2 : limitDistanceSquared;
			});
			return best;
		}

		std::optional<glm::vec2> nearestStandable(const Anchored& mesh, glm::vec2 meters, float r, const std::vector<BuiltBand>& bands) {
			return nearestStandableWhere(mesh, meters, r, bands, std::numeric_limits<float>::infinity(), [](glm::vec2) { return true; });
		}

		// Whether the straight line from `a` to `b` passes through a built band's solid body, the part
		// WallCollisionSystem holds a disc out of: within its half thickness of the centreline, square across at
		// the edges of its door spans (which stay open) and at its free ends, round past its joined ends. The body
		// is taken kSolidInsetMeters thin so a line that only touches its face does not count.
		constexpr float kSolidInsetMeters = 1e-4F;
		bool lineMeetsBand(glm::vec2 a, glm::vec2 b, const std::vector<BuiltBand>& bands) {
			for (const BuiltBand& band : bands) {
				const glm::vec2 along  = band.shape.end - band.shape.start;
				const float     length = std::sqrt(along.x * along.x + along.y * along.y);
				const float     half   = band.shape.halfThicknessMeters - kSolidInsetMeters;
				if (length <= 1e-6F || half <= 0.0F) {
					continue;
				}
				const glm::vec2 axis = along / length;
				const glm::vec2 normal{-axis.y, axis.x};
				// The line in the wall's frame: s along the centreline from v0, d across it.
				const float alongA  = glm::dot(a - band.shape.start, axis);
				const float acrossA = glm::dot(a - band.shape.start, normal);
				const float alongB  = glm::dot(b - band.shape.start, axis);
				const float acrossB = glm::dot(b - band.shape.start, normal);
				// The stretches of centreline with no door span, in metres along it.
				std::vector<std::pair<float, float>> spans = band.doorSpans != nullptr ? *band.doorSpans : std::vector<std::pair<float, float>>{};
				std::sort(spans.begin(), spans.end());
				std::vector<std::pair<float, float>> solid;
				float                                reached = 0.0F;
				for (const auto& [first, second] : spans) {
					if (first * length > reached) {
						solid.emplace_back(reached, first * length);
					}
					reached = std::max(reached, second * length);
				}
				if (reached < length) {
					solid.emplace_back(reached, length);
				}
				for (const auto& [from, to] : solid) {
					// Liang-Barsky: the part of the line inside from <= s <= to and |d| <= half.
					float      enter = 0.0F;
					float      leave = 1.0F;
					const auto clip  = [&](float start, float delta, float low, float high) {
						if (std::abs(delta) < 1e-12F) {
							return start >= low && start <= high;
						}
						float atLow  = (low - start) / delta;
						float atHigh = (high - start) / delta;
						if (atLow > atHigh) {
							std::swap(atLow, atHigh);
						}
						enter = std::max(enter, atLow);
						leave = std::min(leave, atHigh);
						return enter <= leave;
					};
					if (clip(alongA, alongB - alongA, from, to) && clip(acrossA, acrossB - acrossA, -half, half)) {
						return true;
					}
					// A joined end of the wall is round: its cap is the disc of the half thickness there.
					for (const auto& [cap, atEnd] :
						 {std::pair{band.shape.start, from <= 0.0F && !band.shape.freeStart}, std::pair{band.shape.end, to >= length && !band.shape.freeEnd}}) {
						if (atEnd && dist2(cap, closestOnSegment(cap, a, b)) < half * half) {
							return true;
						}
					}
				}
			}
			return false;
		}

		// The built bands in `mesh`'s frame.
		std::vector<BuiltBand> bandsIn(const Anchored& mesh, const std::vector<BuiltBand>& bands) {
			std::vector<BuiltBand> moved = bands;
			for (BuiltBand& band : moved) {
				band.shape.start = mesh.meters(band.startMillimeters);
				band.shape.end	 = mesh.meters(band.endMillimeters);
			}
			return moved;
		}

		// The built bands in `mesh`'s frame whose solid part comes within `reachMeters` of `point` (bandsNear), `point`
		// in that frame.
		std::vector<BuiltBand> bandsNearIn(const Anchored& mesh, const std::vector<BuiltBand>& bands, glm::vec2 point, float reachMeters) {
			std::vector<BuiltBand>	near;
			const geometry::Vec2i64 pointMillimeters = mesh.millimeters(point);
			for (const BuiltBand& band : bands) {
				// Only a band whose box, grown by the reach and its half thickness, holds the point is read into the frame.
				const float		   growMeters = reachMeters + band.shape.halfThicknessMeters;
				const std::int64_t grow = static_cast<std::int64_t>(std::ceil(growMeters * static_cast<float>(geometry::kMillimetersPerMeter))) + 1;
				// The band's ends as copies nearest the point, so a band across the seam meridian is not read the long way round.
				const geometry::Vec2i64 start = geometry::lift(band.startMillimeters, pointMillimeters, mesh.mesh.period());
				const geometry::Vec2i64 end	  = geometry::lift(band.endMillimeters, pointMillimeters, mesh.mesh.period());
				if (pointMillimeters.x < std::min(start.x, end.x) - grow || pointMillimeters.x > std::max(start.x, end.x) + grow ||
					pointMillimeters.y < std::min(start.y, end.y) - grow || pointMillimeters.y > std::max(start.y, end.y) + grow) {
					continue;
				}
				BuiltBand moved = band;
				moved.shape.start = mesh.meters(band.startMillimeters);
				moved.shape.end	  = mesh.meters(band.endMillimeters);
				const glm::vec2 centre = moved.shape.closestPoint(point);
				const float		within = reachMeters + moved.shape.halfThicknessMeters;
				if (dist2(point, centre) <= within * within) {
					near.push_back(std::move(moved));
				}
			}
			return near;
		}

		// The bands whose solid part comes within `reachMeters` of `point`: all a disc or a straight line kept within
		// reachMeters - r - kClearMarginMeters of `point` can meet.
		std::vector<BuiltBand> bandsNear(const std::vector<BuiltBand>& bands, glm::vec2 point, float reachMeters) {
			std::vector<BuiltBand> near;
			for (const BuiltBand& band : bands) {
				const glm::vec2 centre = band.shape.closestPoint(point);
				const float		within = reachMeters + band.shape.halfThicknessMeters;
				if (dist2(point, centre) <= within * within) {
					near.push_back(band);
				}
			}
			return near;
		}

		// The built band whose solid part holds `point`; null when none does.
		const BuiltBand* bandHolding(glm::vec2 point, const std::vector<BuiltBand>& bands) {
			for (const BuiltBand& band : bands) {
				if (band.shape.overlaps(point, kClearMarginMeters) && !inDoorSpan(band, closestParam(point, band.shape.start, band.shape.end))) {
					return &band;
				}
			}
			return nullptr;
		}

		// A stand point on each side of `band` for a target inside it: straight out from the target's
		// place on the centreline to where a disc of `radius` clears the band, then pushed clear of every band
		// and blocked edge (pushedClear). A side whose push leaves it a disc's width from where it began
		// (a pocket, a corner too tight for him) or off ground walkable in truth has none.
		BasicStandPoints<glm::vec2> besideBand(const Anchored& mesh, const BuiltBand& band, glm::vec2 target, float radius,
											   const std::vector<BuiltBand>& bands) {
			BasicStandPoints<glm::vec2> stands;
			const glm::vec2 direction = band.shape.end - band.shape.start;
			const float		length	  = std::sqrt(direction.x * direction.x + direction.y * direction.y);
			if (length <= 1e-6F) {
				return stands;
			}
			const glm::vec2 centre = band.shape.closestPoint(target);
			const glm::vec2 normal{-direction.y / length, direction.x / length};
			const float		out = band.shape.halfThicknessMeters + radius + kClearMarginMeters;
			for (const float side : {1.0F, -1.0F}) {
				const glm::vec2				   spot	 = centre + normal * (side * out);
				const std::optional<glm::vec2> clear = pushedClear(mesh, spot, radius, bands);
				if (clear.has_value() && dist2(*clear, spot) <= 4.0F * radius * radius && truthWalkable(mesh, *clear)) {
					stands.push(*clear);
				}
			}
			return stands;
		}

		// Whether segment (a, b) and the closed polygon share a point.
		bool segmentMeetsPolygon(const geometry::Vec2i64& a, const geometry::Vec2i64& b, const std::vector<geometry::Vec2i64>& polygon) {
			// With `a` outside, `b` inside means the segment crosses an edge, so the edges settle it.
			if (geometry::pointInPolygon(a, polygon) != geometry::PointInPolygon::Outside) {
				return true;
			}
			for (std::size_t i = 0; i < polygon.size(); ++i) {
				if (geometry::intersectSegments(a, b, polygon[i], polygon[(i + 1) % polygon.size()]).relation != geometry::SegmentRelation::Disjoint) {
					return true;
				}
			}
			return false;
		}

		// A triangle's corners read as one piece near `reference`: its first corner's copy nearest the reference, the
		// others read from that one, so a triangle astride the seam meridian is not torn across it.
		std::array<geometry::Vec2i64, 3> triangleCorners(const gnav::PatchableMesh& mesh, std::int32_t tri, const geometry::Vec2i64& reference) {
			const gnav::NavTriangle& t		= mesh.triangles()[static_cast<std::size_t>(tri)];
			const std::int64_t		 period = mesh.period();
			const geometry::Vec2i64	 first	= geometry::lift(mesh.vertices()[t.v[0]], reference, period);
			return {first, geometry::lift(mesh.vertices()[t.v[1]], first, period), geometry::lift(mesh.vertices()[t.v[2]], first, period)};
		}

		// Whether the closed triangle (counter-clockwise, as the mesh holds them) and the closed
		// polygon share a point.
		bool triangleMeetsPolygon(const std::array<geometry::Vec2i64, 3>& corners, const std::vector<geometry::Vec2i64>& polygon) {
			for (std::size_t e = 0; e < 3; ++e) {
				if (segmentMeetsPolygon(corners[e], corners[(e + 1) % 3], polygon)) {
					return true;
				}
			}
			// No side of the triangle touches the polygon, so the polygon is wholly inside the triangle
			// or wholly outside it, and one of its points tells which.
			for (std::size_t e = 0; e < 3; ++e) {
				if (geometry::orientation(corners[e], corners[(e + 1) % 3], polygon.front()) == geometry::Orientation::Clockwise) {
					return false;
				}
			}
			return true;
		}

		// Whether the closed triangle and segment (p, q) share a point.
		bool triangleMeetsSegment(const std::array<geometry::Vec2i64, 3>& corners, const geometry::Vec2i64& p, const geometry::Vec2i64& q) {
			for (std::size_t e = 0; e < 3; ++e) {
				if (geometry::intersectSegments(corners[e], corners[(e + 1) % 3], p, q).relation != geometry::SegmentRelation::Disjoint) {
					return true;
				}
			}
			// No side of the triangle touches the segment, so it is wholly inside or wholly outside.
			for (std::size_t e = 0; e < 3; ++e) {
				if (geometry::orientation(corners[e], corners[(e + 1) % 3], p) == geometry::Orientation::Clockwise) {
					return false;
				}
			}
			return true;
		}

		// Whether a shape lies wholly on the mesh and `face` accepts every triangle it meets, a triangle
		// it only touches included, read exactly from the mesh. The triangles are found by walking out
		// from the one under `start`, a point of the shape, so nothing narrower than a sampling pitch can
		// pass between probes. A shape that reaches the mesh's edge is off it. `meetsSegment` and
		// `meetsTriangle` say whether the shape shares a point with a mesh edge or triangle.
		template <typename MeetsSegment, typename MeetsTriangle, typename Face>
		bool shapeOnFaces(const gnav::PatchableMesh& mesh, const geometry::Vec2i64& start, const MeetsSegment& meetsSegment, const MeetsTriangle& meetsTriangle,
						  const Face& face) {
			const std::int32_t first = mesh.locate(start);
			if (first < 0) {
				return false;
			}
			std::vector<std::int32_t>		 pending{first};
			std::unordered_set<std::int32_t> reached{first};
			while (!pending.empty()) {
				const std::int32_t tri = pending.back();
				pending.pop_back();
				if (!face(mesh, tri)) {
					return false;
				}
				const gnav::NavTriangle&			   triangle = mesh.triangles()[static_cast<std::size_t>(tri)];
				const std::array<geometry::Vec2i64, 3> corners	= triangleCorners(mesh, tri, start);
				for (std::size_t e = 0; e < 3; ++e) {
					const std::int32_t across = triangle.neighbor[e];
					if (across < 0) {
						if (meetsSegment(corners[e], corners[(e + 1) % 3])) {
							return false;
						}
					} else if (reached.insert(across).second && meetsTriangle(triangleCorners(mesh, across, start))) {
						pending.push_back(across);
					}
				}
			}
			return true;
		}

		// Whole-line validity: every point of the open polyline, its vertices and every segment between
		// them, on triangles `face` accepts (shapeOnFaces per segment). One point validates just it;
		// empty is trivially true. The points are one piece, each read near the one before (the shape's own copy).
		template <typename Face> bool lineOnFaces(const gnav::PatchableMesh& mesh, const std::vector<geometry::Vec2i64>& pointsMm, const Face& face) {
			if (pointsMm.size() == 1) {
				return pointOnGround(mesh, pointsMm.front(), face);
			}
			for (std::size_t i = 0; i + 1 < pointsMm.size(); ++i) {
				const geometry::Vec2i64 p = pointsMm[i];
				const geometry::Vec2i64 q = pointsMm[i + 1];
				if (p == q) {
					if (!pointOnGround(mesh, p, face)) {
						return false;
					}
					continue;
				}
				const auto meetsSegment = [&](const geometry::Vec2i64& a, const geometry::Vec2i64& b) {
					return geometry::intersectSegments(a, b, p, q).relation != geometry::SegmentRelation::Disjoint;
				};
				const auto meetsTriangle = [&](const std::array<geometry::Vec2i64, 3>& corners) { return triangleMeetsSegment(corners, p, q); };
				if (!shapeOnFaces(mesh, p, meetsSegment, meetsTriangle, face)) {
					return false;
				}
			}
			return true;
		}

		// Whole-footprint validity: the closed polygon, its interior included, on triangles `face`
		// accepts (shapeOnFaces). A ring of fewer than 3 points validates it as a line.
		template <typename Face> bool areaOnFaces(const gnav::PatchableMesh& mesh, const std::vector<geometry::Vec2i64>& footprint, const Face& face) {
			if (footprint.size() < 3) {
				return lineOnFaces(mesh, footprint, face);
			}
			const auto meetsSegment = [&](const geometry::Vec2i64& a, const geometry::Vec2i64& b) { return segmentMeetsPolygon(a, b, footprint); };
			const auto meetsTriangle = [&](const std::array<geometry::Vec2i64, 3>& corners) { return triangleMeetsPolygon(corners, footprint); };
			return shapeOnFaces(mesh, footprint.front(), meetsSegment, meetsTriangle, face);
		}

		using PolygonKey = std::tuple<std::int64_t, std::int64_t, bool, std::vector<geometry::Vec2i64>, std::vector<std::int64_t>>;
		PolygonKey polygonKey(const gnav::NavInputPolygon& p) { return {p.provenanceId, p.openingId, p.holeCapable, p.ring, p.blockerGroup}; }

		bool samePortal(const gnav::DoorPortal& a, const gnav::DoorPortal& b) {
			return a.openingId == b.openingId && a.a == b.a && a.b == b.b && a.clearWidthMm == b.clearWidthMm;
		}

		// A door edit retags the triangles on its edge (a, b) where that is a mesh edge, and makes no
		// PatchReport of its own: this is one for them. The edge's midpoint locates to the lower id of
		// the two, which has the edge; its neighbour across it is the other.
		gnav::PatchReport doorEdgeReport(const gnav::PatchableMesh& mesh, const std::vector<gnav::DoorPortal>& portals) {
			gnav::PatchReport  report;
			bool			   boxed  = false;
			const std::int64_t period = mesh.period();
			// The box is read from its first corner, each triangle from its own first corner.
			const auto take = [&](std::int32_t t) {
				report.changes.push_back({.id = t, .why = gnav::kTriangleBorder});
				const std::array<geometry::Vec2i64, 3> corners = triangleCorners(mesh, t, boxed ? report.lo : mesh.vertices()[mesh.triangles()[static_cast<std::size_t>(t)].v[0]]);
				for (const geometry::Vec2i64& p : corners) {
					report.lo = boxed ? geometry::Vec2i64{std::min(report.lo.x, p.x), std::min(report.lo.y, p.y)} : p;
					report.hi = boxed ? geometry::Vec2i64{std::max(report.hi.x, p.x), std::max(report.hi.y, p.y)} : p;
					boxed	  = true;
				}
			};
			for (const gnav::DoorPortal& portal : portals) {
				const geometry::Vec2i64 other = geometry::lift(portal.b, portal.a, period);
				const std::int32_t		t = mesh.locate({(portal.a.x + other.x) / 2, (portal.a.y + other.y) / 2});
				if (t < 0) {
					continue;
				}
				const gnav::NavTriangle& tri = mesh.triangles()[static_cast<std::size_t>(t)];
				for (std::size_t e = 0; e < 3; ++e) {
					const geometry::Vec2i64 p = geometry::lift(mesh.vertices()[tri.v[e]], portal.a, period);
					const geometry::Vec2i64 q = geometry::lift(mesh.vertices()[tri.v[(e + 1) % 3]], portal.a, period);
					if ((p == portal.a && q == other) || (p == other && q == portal.a)) {
						take(t);
						if (tri.neighbor[e] >= 0) {
							take(tri.neighbor[e]);
						}
						break;
					}
				}
			}
			std::sort(report.changes.begin(), report.changes.end(), [](const gnav::ChangedTriangle& x, const gnav::ChangedTriangle& y) { return x.id < y.id; });
			report.changes.erase(std::unique(report.changes.begin(), report.changes.end()), report.changes.end());
			return report;
		}

	} // namespace

	// A thread that runs one job at a time, handed over by start() and waited for by wait().
	class NavigationSystem::Worker {
	  public:
		Worker()
			: thread([this](const std::stop_token& stop) { loop(stop); }) {}

		void start(std::function<void()> work) {
			{
				const std::lock_guard lock(mutex);
				job	 = std::move(work);
				busy = true;
			}
			changed.notify_all();
		}

		void wait() {
			std::unique_lock lock(mutex);
			changed.wait(lock, [this] { return !busy; });
		}

	  private:
		void loop(const std::stop_token& stop) {
			while (true) {
				std::function<void()> work;
				{
					std::unique_lock lock(mutex);
					if (!changed.wait(lock, stop, [this] { return job != nullptr; })) {
						return;
					}
					work = std::move(job);
					job	 = nullptr;
				}
				// An exception here ends the program, so its reason goes to the log first.
				try {
					work();
				} catch (const std::exception& error) {
					LOG_ERROR(Engine, "[Nav] worker job threw: %s", error.what());
					throw;
				}
				{
					const std::lock_guard lock(mutex);
					busy = false;
				}
				changed.notify_all();
			}
		}

		std::mutex					mutex;
		std::condition_variable_any changed;
		std::function<void()>		job;
		bool						busy = false;
		std::jthread				thread; // last: it starts running the loop over the members above
	};

	// A tick's patch job, on the patch worker.
	void NavigationSystem::runJob(gnav::PatchableMesh& mesh, MeshJob& job) {
		const Clock::time_point start = Clock::now();
		for (const gnav::PatchEdits& edits : job.patches) {
			const Clock::time_point patchStart = Clock::now();
			job.reports.push_back(mesh.applyPatch(edits));
			job.patchMs.push_back(msSince(patchStart));
		}
		for (const gnav::DoorId door : job.doorRemoves) {
			mesh.removeDoor(door);
		}
		for (const gnav::DoorPortal& portal : job.doorAdds) {
			job.doorsAdded.push_back(mesh.addDoor(portal));
		}
		if (!job.doorEdges.empty()) {
			job.reports.push_back(doorEdgeReport(mesh, job.doorEdges));
		}
		const Clock::time_point widthsStart = Clock::now();
		job.reports.push_back(mesh.refreshWidths());
		job.widthsMs = msSince(widthsStart);
		job.ms		 = msSince(start);
	}

	// Chunk first, then the point inside the chunk, which is exact.
	bool NavigationSystem::ObstacleKey::operator<(const ObstacleKey& o) const {
		if (chunk != o.chunk) {
			return ChunkLess{}(chunk, o.chunk);
		}
		const glm::dvec2 here  = point.metersInChunk();
		const glm::dvec2 there = o.point.metersInChunk();
		return std::tie(here.x, here.y, defName, entity, ring) < std::tie(there.x, there.y, o.defName, o.entity, o.ring);
	}

	bool NavigationSystem::ObstacleKey::sameObstacle(const ObstacleKey& other) const {
		return chunk == other.chunk && point == other.point && defName == other.defName && entity == other.entity;
	}

	NavigationSystem::ObstacleKey NavigationSystem::colliderEntityKey(const ColliderEntityIndex::Entry& entry, std::uint32_t ring) {
		const world::WorldPoint at = entry.point;
		return {at.chunk(), at, entry.placed.defName, entry.entity, ring};
	}

	std::map<NavigationSystem::ObstacleKey, NavigationSystem::RingId>::const_iterator
	NavigationSystem::firstColliderEntityKey(const ColliderEntityIndex::Entry& entry) const {
		return obstacleInMesh.lower_bound(colliderEntityKey(entry, 0));
	}

	NavigationSystem::NavigationSystem()
		: detailMesh(geometry::nav::PatchableMeshArgs{.periodMm = nav::sheetPeriodMillimeters(world::Sheet::Main)}),
		  patchWorker(std::make_unique<Worker>()),
		  routes(nav::sheetPeriodMillimeters(world::Sheet::Main)),
		  routeWorker(std::make_unique<Worker>()) {}

	NavigationSystem::~NavigationSystem() {
		join();
		routeWorker->wait();
	}

	void NavigationSystem::setChunkManager(world::ChunkManager* manager) {
		chunkManager = manager;
		chunkChanges = manager != nullptr ? manager->subscribe() : nullptr;
		// The movers' holds go to the manager nav asks heldBy of.
		if (world != nullptr) {
			world->chunkHolds().attach(manager);
		}
	}

	void NavigationSystem::setPlacementData(assets::PlacementExecutor* executor) {
		placement = executor;
		removalCursor = executor != nullptr ? executor->followRemovals() : assets::RemovalCursor{};
	}

	void NavigationSystem::setConstructionWorld(const construction::ConstructionWorld* world) {
		constructionWorld = world;
		wallsVersion	  = UINT64_MAX;
	}

	float NavigationSystem::footprintReachMeters() {
		return nav::placedObstacleReachMeters(assets::AssetRegistry::Get());
	}

	float NavigationSystem::holdRangeMeters(float rangeMeters) {
		const float circumradius = static_cast<float>(gnav::limitCircumradius(radiusMm(rangeMeters))) / static_cast<float>(geometry::kMillimetersPerMeter);
		return circumradius + footprintReachMeters() + static_cast<float>(kLimitRetakeStepMm) / static_cast<float>(geometry::kMillimetersPerMeter);
	}

	// Read as offsets from the served limit's centre.
	world::WorldPoint NavigationSystem::stepWithinSight(EntityID mover, world::WorldPoint from, world::WorldPoint to) const {
		const auto disc = moverDiscs.find(mover);
		if (disc == moverDiscs.end() && world != nullptr && world->hasComponent<WildAnimal>(mover)) {
			// A wild animal has no disc of its own: it steps only inside another mover's served limit.
			const bool held = std::ranges::any_of(moverDiscs, [to](const auto& entry) {
				if (!entry.second.served.has_value()) {
					return false;
				}
				const glm::vec2 out = world::offset(entry.second.served->centre, to);
				const float reach = static_cast<float>(entry.second.served->rangeMm) / static_cast<float>(geometry::kMillimetersPerMeter);
				return glm::dot(out, out) <= reach * reach;
			});
			return held ? to : from;
		}
		if (disc == moverDiscs.end() || !disc->second.served.has_value()) {
			return from;
		}
		const world::WorldPoint& centre = disc->second.served->centre;
		const float reach = static_cast<float>(std::max<std::int64_t>(0, disc->second.served->rangeMm - disc->second.sightMm)) /
							static_cast<float>(geometry::kMillimetersPerMeter);
		const glm::vec2 out	 = world::offset(centre, to);
		const float		outD = glm::dot(out, out);
		if (outD <= reach * reach) {
			return to;
		}
		const glm::vec2 in	= world::offset(centre, from);
		const float		inD = glm::dot(in, in);
		if (inD >= reach * reach) {
			return outD <= inD ? to : from;
		}
		// Where from + t (to - from) meets the circle, t in (0, 1).
		const glm::vec2 d	 = world::offset(from, to);
		const float		a	 = glm::dot(d, d);
		const float		half = glm::dot(in, d);
		const float		t	 = (-half + std::sqrt(half * half - a * (inD - reach * reach))) / a;
		return from + d * t;
	}

	float NavigationSystem::meshingRange(EntityID mover) const {
		const Memory* memory = world->getComponent<Memory>(mover);
		return (memory != nullptr ? memory->sightRadius : kDefaultSightRadius) + kSightBufferMeters;
	}

	namespace {
		// Calls `visit` for each chunk the box meets, edges included, row by row, as the grid numbers them
		// (WorldGrid::neighbor from the low corner's chunk): the column wrapped, as the chunk manager holds them. The low
		// corner is on the sheet: the rows are counted from its chunk. False as soon as `visit` is.
		template <typename Visit> bool everyChunkIn(const nav::SheetBox& box, const Visit& visit) {
			const world::WorldGrid&		 grid = world::WorldGrid::active();
			const world::ChunkCoordinate first = nav::sheetPoint(world::Sheet::Main, box.low).chunk();
			const std::int64_t			 lastColumn = geometry::floorDiv(box.low.x - geometry::floorDiv(box.low.x, world::kChunkMillimeters) * world::kChunkMillimeters + box.size.x, world::kChunkMillimeters);
			const std::int64_t			 lastRow = geometry::floorDiv(box.low.y - geometry::floorDiv(box.low.y, world::kChunkMillimeters) * world::kChunkMillimeters + box.size.y, world::kChunkMillimeters);
			for (std::int64_t row = 0; row <= lastRow; ++row) {
				for (std::int64_t column = 0; column <= lastColumn; ++column) {
					const std::optional<world::ChunkCoordinate> chunk =
						grid.neighbor(first, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row));
					if (chunk.has_value() && !visit(*chunk)) {
						return false;
					}
				}
			}
			return true;
		}
	} // namespace

	void NavigationSystem::trackMovers() {
		if (world == nullptr) {
			return;
		}
		++moverPass;
		const std::int64_t periodMm = detailMesh.period();
		// Whether an offset reaches `reach`: the box test first, so a teleport thousands of kilometres
		// away never squares past int64.
		const auto reaches = [](const geometry::Vec2i64& offset, std::int64_t reach) {
			if (reach <= 0 || std::abs(offset.x) >= reach || std::abs(offset.y) >= reach) {
				return true;
			}
			return offset.x * offset.x + offset.y * offset.y >= reach * reach;
		};
		// Offsets between points, in sheet millimetres the short way round.
		const auto offsetMm = [periodMm](const world::WorldPoint& from, const geometry::Vec2i64& toMm) {
			return geometry::relative(toMm, nav::sheetMillimeters(from), periodMm);
		};
		for (auto [entity, location, agent] : world->view<Location, AgentRadius>()) {
			(void)agent;
			// A wild animal brings no ground of its own in and holds none: each newly loaded chunk places herds, so
			// animals holding theirs would load the world chunk by chunk. It walks only where the others' limits hold
			// (stepWithinSight).
			if (world->hasComponent<WildAnimal>(entity)) {
				continue;
			}
			const geometry::Vec2i64 hereMm = nav::sheetMillimeters(location.point);
			const float				range  = meshingRange(entity);
			auto [it, fresh]			   = moverDiscs.try_emplace(entity);
			MoverDisc& disc				   = it->second;
			disc.seen					   = moverPass;
			disc.sightMm				   = radiusMm(range - kSightBufferMeters);
			const geometry::Vec2i64 moved  = offsetMm(disc.at, hereMm);
			const bool				ranged = fresh || disc.rangeMeters != range;
			if (ranged) {
				world->chunkHolds().holdAsMover(entity, location.point, holdRangeMeters(range));
			}
			if (ranged || reaches(moved, kLimitRetakeStepMm)) {
				disc.at			 = location.point;
				disc.rangeMeters = range;
				MeshLimit limit	 = makeLimit(entity, location.point, range);
				limit.taken		 = ++disc.taken;
				if (detailMesh.groundCovers(limit.outline)) {
					noteServed(disc, limit);
				} else {
					limitQueue.push_back(std::move(limit));
				}
			}
			disc.urgent = true;
			if (disc.served.has_value()) {
				const std::int64_t margin = disc.served->rangeMm - disc.sightMm - kLimitRetakeStepMm;
				const geometry::Vec2i64 fromServed = offsetMm(disc.served->centre, hereMm);
				disc.urgent = reaches(fromServed, margin);
			}
		}
		std::erase_if(moverDiscs, [this](const auto& entry) {
			if (entry.second.seen == moverPass) {
				return false;
			}
			world->chunkHolds().release(entry.first);
			return true;
		});
	}

	void NavigationSystem::noteServed(MoverDisc& disc, const MeshLimit& limit) {
		if (!disc.served.has_value() || limit.taken > disc.served->taken) {
			disc.served = ServedLimit{.centre = limit.centre, .rangeMm = limit.rangeMm, .taken = limit.taken};
		}
	}

	void NavigationSystem::noteServed(const MeshLimit& limit) {
		if (const auto disc = moverDiscs.find(limit.mover); disc != moverDiscs.end()) {
			noteServed(disc->second, limit);
		}
	}

	NavigationSystem::MeshLimit NavigationSystem::makeLimit(EntityID mover, world::WorldPoint centre, float rangeMeters) const {
		MeshLimit limit{.mover			= mover,
						.centre			= centre,
						.rangeMm		= radiusMm(rangeMeters),
						.circumradiusMm = gnav::limitCircumradius(radiusMm(rangeMeters))};
		const geometry::Vec2i64 centreMm = nav::sheetMillimeters(centre);
		const nav::SheetRows	rows	 = nav::sheetRows(centre.sheet());
		limit.outline					 = nav::limitOnSheet(nav::meshLimit(centreMm, radiusMm(rangeMeters)).ring, rows);
		const std::int64_t reach		 = limit.circumradiusMm + radiusMm(footprintReachMeters());
		limit.query = nav::SheetBox::between({centreMm.x - reach, std::max(centreMm.y - reach, rows.lowMm)},
											 {centreMm.x + reach, std::min(centreMm.y + reach, rows.highMm)}, detailMesh.period());
		return limit;
	}

	bool NavigationSystem::limitServable(const MeshLimit& limit) const {
		return everyChunkIn(limit.query, [this, &limit](world::ChunkCoordinate coord) {
			return chunkManager->groundReady(coord) && placementReady(coord) && (limit.mover == kInvalidEntity || chunkManager->heldBy(coord, world::HoldKind::Mover));
		});
	}

	bool NavigationSystem::limitStranded(const MeshLimit& limit) const {
		return limit.mover != kInvalidEntity &&
			   !everyChunkIn(limit.query, [this](world::ChunkCoordinate coord) { return chunkManager->heldBy(coord, world::HoldKind::Mover); });
	}

	bool NavigationSystem::groundComing(geometry::Vec2i64 pointMm) const {
		const std::int64_t periodMm = detailMesh.period();
		// The point is read from the outline's first vertex.
		const auto holds = [&pointMm, periodMm](const std::vector<geometry::Vec2i64>& outline) {
			return geometry::pointInPolygon(geometry::lift(pointMm, outline.front(), periodMm), outline) != geometry::PointInPolygon::Outside;
		};
		const auto queuedHolds = [&](const MeshLimit& limit) { return limit.query.holds(pointMm, periodMm) && holds(limit.outline); };
		if (landingLimit.has_value() && queuedHolds(*landingLimit)) {
			return true;
		}
		if (std::any_of(limitQueue.begin(), limitQueue.end(), [&](const MeshLimit& limit) { return !limitStranded(limit) && queuedHolds(limit); })) {
			return true;
		}
		return std::any_of(gatheredJob.groundOutlines.begin(), gatheredJob.groundOutlines.end(), holds);
	}

	bool NavigationSystem::limitUrgent(const MeshLimit& limit) const {
		const auto disc = moverDiscs.find(limit.mover);
		return disc != moverDiscs.end() && disc->second.urgent && limit.taken == disc->second.taken;
	}

	bool NavigationSystem::limitHoldable(const MeshLimit& limit) const {
		const auto disc = moverDiscs.find(limit.mover);
		return disc != moverDiscs.end() && disc->second.served.has_value() && !limitUrgent(limit);
	}

	// --- Ticks, jobs and the join -------------------------------------------------

	void NavigationSystem::update(float /*deltaTime*/) {
		settle();
		startRouteSlice();
		markStrayedRoutes();
		snapMovers();
		if (chunkManager != nullptr) {
			gather(kDetailRingsPerTick, kDetailRemovalsPerTick, kLimitsPerTick, holdingLimits);
		}
	}

	void NavigationSystem::startRouteSlice() {
		// settle() waited for the nav mesh's job, which waited for the slice; with no job, the slice
		// may still run.
		routeWorker->wait();
		const bool sliceRan = sliceStarted;
		if (sliceStarted) {
			sliceStarted		= false;
			std::uint32_t spent = 0;
			for (const nav::RouteTurn& turn : routes.lastSlice()) {
				spent += turn.spent;
			}
			RouteStats& s = routeStatsTotal;
			++s.slices;
			s.sliceWork += spent;
			s.lastSliceWork = spent;
			s.maxSliceWork  = std::max(s.maxSliceWork, spent);
			s.lastSliceMs		  = sliceMs;
			s.maxSliceMs		  = std::max(s.maxSliceMs, sliceMs);
		}
		for (const gnav::PatchReport& report : routeReports) {
			routes.notePatches(report);
		}
		routeReports.clear();
		routes.admit();
		++routeTick;
		for (const nav::RouteTicket queued : routes.answeredTickets()) {
			const auto ours = byQueueTicket.find(queued);
			if (ours == byQueueTicket.end()) {
				continue;
			}
			QueuedRoute& route = queuedRoutes.at(ours->second);
			if (!route.takeable) {
				route.takeable = true;
				takeableSince.emplace_back(routeTick, ours->second);
			}
		}
		dropUntakenAnswers();

		// A search still waiting after a slice it had a turn in spans ticks: its window opens now,
		// once, and a restart leaves it where it is.
		if (sliceRan) {
			for (const nav::RouteTurn& turn : routes.lastSlice()) {
				const auto ours = byQueueTicket.find(turn.ticket);
				if (ours == byQueueTicket.end() || !routes.waiting(turn.ticket)) {
					continue;
				}
				QueuedRoute& route = queuedRoutes.at(ours->second);
				if (route.holdFrom == 0) {
					route.holdFrom = routeTick;
				}
			}
		}
		bool searching = false;
		holdingLimits  = false;
		for (const auto& [ticket, route] : queuedRoutes) {
			if (!routes.waiting(route.queued)) {
				continue;
			}
			searching	  = true;
			holdingLimits = holdingLimits || (route.holdFrom != 0 && routeTick - route.holdFrom < kMaxHeldAdditionTicks);
		}
		if (holdingLimits) {
			++heldInARow;
			++routeStatsTotal.ticksHeld;
			routeStatsTotal.longestHold = std::max(routeStatsTotal.longestHold, heldInARow);
		} else {
			heldInARow = 0;
		}
		if (!searching) {
			return;
		}
		const nav::RouteMeshEpochs epochs{.labels = detailMesh.components().epoch(), .patches = detailMesh.epoch()};
		sliceStarted = true;
		routeWorker->start([this, epochs] {
			const Clock::time_point start = Clock::now();
			routes.runSlice(detailMesh.view(), epochs);
			sliceMs = msSince(start);
		});
	}

	void NavigationSystem::dropUntakenAnswers() {
		while (!takeableSince.empty()) {
			const auto [tick, ticket] = takeableSince.front();
			const bool untaken		  = answeredAtOnce.contains(ticket) || queuedRoutes.contains(ticket);
			if (untaken && routeTick - tick < kUntakenAnswerTicks) {
				return;
			}
			takeableSince.pop_front();
			if (untaken) {
				LOG_DEBUG(Engine, "[Nav] route %llu answered %llu ticks ago and never taken: dropped", static_cast<unsigned long long>(ticket),
						  static_cast<unsigned long long>(routeTick - tick));
				cancelRoute(ticket);
				++routeStatsTotal.dropped;
			}
		}
	}

	void NavigationSystem::countOutstandingRoutes() {
		routeStatsTotal.outstanding = queuedRoutes.size() + answeredAtOnce.size();
	}

	void NavigationSystem::endTick() {
		submit();
	}

	void NavigationSystem::finishPendingBuilds() {
		do {
			settle();
			if (chunkManager != nullptr) {
				gather(kUnlimited, kUnlimited, kUnlimited, false);
			}
			settle();
		} while (chunkManager != nullptr && isBuilding());
	}

	void NavigationSystem::gather(std::size_t addBudget, std::size_t removeBudget, std::size_t limitBudget, bool holdLimits) {
		assert(placement != nullptr);
		trackMovers();
		queueRemovedDetail();
		std::vector<ColliderEntityIndex::Entry> colliderEntitiesAdded = queueChangedColliderEntities();
		gatherWalls();
		rederiveChangedWater();
		gatherRemovals(removeBudget);
		gatherColliderEntities(std::move(colliderEntitiesAdded));
		gatherLimits(addBudget, limitBudget, holdLimits);
	}

	void NavigationSystem::submit() {
		if (gatheredJob.empty()) {
			return;
		}
		collect();
		runningJob	= std::move(gatheredJob);
		gatheredJob = {};
		running		= true;
		published	= false;
		collected	= false;
		// The slice reads the mesh: it ends before the job writes.
		patchWorker->start([this] {
			routeWorker->wait();
			runJob(detailMesh, runningJob);
		});
	}

	void NavigationSystem::join() const {
		double waitMs = 0.0;
		if (running) {
			const Clock::time_point start = Clock::now();
			patchWorker->wait();
			waitMs	= msSince(start);
			running = false;
		}
		if (published) {
			return;
		}
		published = true;
		navStats.navPatches += runningJob.patches.size();
		navStats.groundWaterWallPatches += runningJob.routePatches;
		// Routes are restamped here, not on the next tick, since a query may join mid-frame and the
		// AI reads them next.
		if (runningJob.movesRoutes()) {
			++routeGeneration;
			restampRoutes(runningJob.blockingBoxes);
		}
		// Permanent nav-mesh work diagnostic: one tick's job on the patch worker (of which the width
		// refresh), how long the main thread waited for it, the mesh's triangle slots then, and how
		// many patches the job ran. DEBUG, dev-tools log server.
		LOG_DEBUG(Engine, "[NavBuild] job %.3f ms (widths %.3f ms) wait %.3f ms slots %zu patches %zu%s", runningJob.ms, runningJob.widthsMs, waitMs,
				  detailMesh.triangles().size(), runningJob.patches.size(), runningJob.ms > kJobBudgetMs ? " over budget" : "");
		// Permanent diagnostic for a job over budget: what each of its patches was and took.
		if (runningJob.ms > kJobBudgetMs) {
			for (std::size_t i = 0; i < runningJob.patches.size(); ++i) {
				LOG_DEBUG(Engine, "[NavBuild] patch %zu adds %zu removes %zu %.3f ms", i, runningJob.patches[i].adds.size(), runningJob.patches[i].removes.size(),
						  runningJob.patchMs[i]);
			}
		}
	}

	void NavigationSystem::collect() {
		if (collected) {
			return;
		}
		join();
		collected = true;
		for (std::size_t i = 0; i < runningJob.onPatched.size(); ++i) {
			runningJob.onPatched[i](runningJob.reports[i], runningJob.patchMs[i]);
		}
		for (const gnav::PatchReport& report : runningJob.reports) {
			if (!report.changes.empty()) {
				landedPatchBoxes.push_back(nav::SheetBox::between(report.lo, report.hi, detailMesh.period()));
			}
		}
		// Untaken (no placed item system), they are kept as one box rather than without bound.
		if (landedPatchBoxes.size() > kMaxLandedPatchBoxes) {
			// Read from the first box's low corner.
			const geometry::Vec2i64 reference = landedPatchBoxes.front().low;
			geometry::Vec2i64		lower	  = reference;
			geometry::Vec2i64		upper	  = landedPatchBoxes.front().high();
			for (const nav::SheetBox& box : landedPatchBoxes) {
				const geometry::Vec2i64 low = geometry::lift(box.low, reference, detailMesh.period());
				lower						= {std::min(lower.x, low.x), std::min(lower.y, low.y)};
				upper						= {std::max(upper.x, low.x + box.size.x), std::max(upper.y, low.y + box.size.y)};
			}
			landedPatchBoxes.assign(1, nav::SheetBox::between(lower, upper, detailMesh.period()));
		}
		routeReports.insert(routeReports.end(), std::make_move_iterator(runningJob.reports.begin()), std::make_move_iterator(runningJob.reports.end()));
		runningJob.reports.clear();
		if (runningJob.onDoorsAdded) {
			runningJob.onDoorsAdded(runningJob.doorsAdded);
		}
	}

	void NavigationSystem::settle() {
		submit();
		collect();
	}

	namespace {
		// A ring is read from its first vertex.
		nav::SheetBox ringBox(const gnav::NavInputPolygon& polygon, std::int64_t periodMm) {
			const geometry::Vec2i64& first = polygon.ring.front();
			geometry::Vec2i64		 lo	   = first;
			geometry::Vec2i64		 hi	   = first;
			for (const geometry::Vec2i64& vertex : polygon.ring) {
				const geometry::Vec2i64 p = geometry::lift(vertex, first, periodMm);
				lo						  = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
				hi						  = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
			}
			return nav::SheetBox::between(lo, hi, periodMm);
		}

		nav::SheetBox portalBox(const gnav::DoorPortal& portal, std::int64_t periodMm) {
			const geometry::Vec2i64 b = geometry::lift(portal.b, portal.a, periodMm);
			return nav::SheetBox::between({std::min(portal.a.x, b.x), std::min(portal.a.y, b.y)}, {std::max(portal.a.x, b.x), std::max(portal.a.y, b.y)},
										  periodMm);
		}

		std::string millimetersName(geometry::Vec2i64 millimeters) {
			return "(" + std::to_string(millimeters.x) + " mm, " + std::to_string(millimeters.y) + " mm)";
		}

		std::string chunkName(world::ChunkCoordinate coord) {
			return "chunk (" + std::to_string(coord.column()) + ", " + std::to_string(coord.row()) + ")";
		}

		// A patch the mesh could not take as given (PatchReport::unreadCovers, coverConflicts, refusedRings) is unsupported
		// input, so the mesh may be wrong there: an error, logged once as its job is collected, naming the
		// patch (`what()`) and each refused add (`describe(k)`, k its index among the patch's adds).
		template <typename What, typename Describe> void logUnsupported(const gnav::PatchReport& report, const What& what, const Describe& describe) {
			if (report.unreadCovers == 0 && report.coverConflicts == 0 && report.refusedRings == 0) {
				return;
			}
			LOG_ERROR(Engine, "[Nav] patch of %s, changing %s to %s: %d covers read no sample, %d cover conflicts, %d rings refused", what().c_str(),
					  millimetersName(report.lo).c_str(), millimetersName(report.hi).c_str(), report.unreadCovers, report.coverConflicts, report.refusedRings);
			for (std::size_t k = 0; k < report.added.size(); ++k) {
				if (report.added[k] == gnav::kNoRing) {
					LOG_ERROR(Engine, "[Nav] refused: %s", describe(k).c_str());
				}
			}
		}
	} // namespace

	struct BuiltWallBands {
		const construction::ConstructionWorld* world   = nullptr;
		std::uint64_t						   version = 0;
		std::vector<BuiltBand>				   bands;
	};

	namespace {
		const std::vector<BuiltBand>& builtBands(std::unique_ptr<BuiltWallBands>& cache, const construction::ConstructionWorld* world) {
			const std::uint64_t version = world != nullptr ? world->version() : 0;
			if (cache == nullptr) {
				cache = std::make_unique<BuiltWallBands>();
			} else if (cache->world == world && cache->version == version) {
				return cache->bands;
			}
			cache->world   = world;
			cache->version = version;
			cache->bands   = resolveBuiltBands(world);
			return cache->bands;
		}
	} // namespace

	// --- Walls and doors -------------------------------------------------------

	void NavigationSystem::gatherWalls() {
		const std::uint64_t version = constructionWorld != nullptr ? constructionWorld->version() : 0;
		if (version == wallsVersion) {
			return;
		}
		wallsVersion = version;

		std::vector<gnav::NavInputPolygon> polys;
		std::vector<gnav::DoorPortal>	   portals;
		if (constructionWorld != nullptr) {
			// Each structure worked in its frame, then moved exactly into the sheet millimetres the mesh is in.
			for (const construction::StructureGroup& structure : constructionWorld->structures()) {
				const std::size_t firstPolygon = polys.size();
				const std::size_t firstDoor = portals.size();
				nav::extractWalls(*constructionWorld, structure, assets::ConstructionRegistry::Get(), polys, portals);
				nav::appendSeamClosures(*constructionWorld, structure, polys);
				nav::shiftWalls(
					polys, firstPolygon, portals, firstDoor, nav::sheetMillimeters(structure.frame.point(geometry::Vec2i64{0, 0}))
				);
			}
		}

		// Rings that are still there keep their ids; the rest come out, and new ones go in.
		std::map<PolygonKey, std::vector<std::size_t>> fresh;
		for (std::size_t i = polys.size(); i-- > 0;) {
			fresh[polygonKey(polys[i])].push_back(i);
		}
		gnav::PatchEdits	  edits;
		std::vector<WallRing> next;
		for (WallRing& wall : walls) {
			auto it = fresh.find(polygonKey(wall.polygon));
			if (it != fresh.end() && !it->second.empty()) {
				it->second.pop_back();
				next.push_back(std::move(wall));
				continue;
			}
			edits.removes.push_back(wall.ring);
		}
		const std::size_t firstAdded = next.size();
		for (std::size_t i = 0; i < polys.size(); ++i) {
			std::vector<std::size_t>& unused = fresh[polygonKey(polys[i])];
			if (unused.empty() || unused.back() != i) {
				continue;
			}
			unused.pop_back();
			edits.adds.push_back(polys[i]);
			next.push_back({std::move(polys[i]), gnav::kNoRing});
		}
		walls = std::move(next);

		for (std::size_t k = firstAdded; k < walls.size(); ++k) {
			gatheredJob.blockingBoxes.push_back(ringBox(walls[k].polygon, detailMesh.period()));
		}
		if (!edits.adds.empty() || !edits.removes.empty()) {
			gatheredJob.patches.push_back(std::move(edits));
			++gatheredJob.routePatches;
			gatheredJob.onPatched.emplace_back([this, firstAdded](const gnav::PatchReport& report, double) {
				for (std::size_t k = 0; k < report.added.size(); ++k) {
					walls[firstAdded + k].ring = report.added[k];
				}
				logUnsupported(
					report, [] { return std::string("walls"); },
					[this, firstAdded](std::size_t k) { return "wall ring at " + millimetersName(walls[firstAdded + k].polygon.ring.front()); });
			});
		}

		std::vector<WallDoor> nextDoors;
		std::vector<bool>	  portalKept(portals.size(), false);
		for (WallDoor& door : doors) {
			bool kept = false;
			for (std::size_t i = 0; i < portals.size() && !kept; ++i) {
				if (!portalKept[i] && samePortal(portals[i], door.portal)) {
					portalKept[i] = true;
					kept		  = true;
				}
			}
			if (kept) {
				nextDoors.push_back(door);
				continue;
			}
			gatheredJob.doorRemoves.push_back(door.door);
			gatheredJob.doorEdges.push_back(door.portal);
			gatheredJob.blockingBoxes.push_back(portalBox(door.portal, detailMesh.period()));
		}
		const std::size_t firstDoor = nextDoors.size();
		for (std::size_t i = 0; i < portals.size(); ++i) {
			if (portalKept[i]) {
				continue;
			}
			gatheredJob.doorAdds.push_back(portals[i]);
			gatheredJob.doorEdges.push_back(portals[i]);
			nextDoors.push_back({portals[i], -1});
		}
		doors = std::move(nextDoors);
		if (firstDoor < doors.size()) {
			gatheredJob.onDoorsAdded = [this, firstDoor](const std::vector<DoorId>& added) {
				for (std::size_t k = 0; k < added.size(); ++k) {
					doors[firstDoor + k].door = added[k];
				}
			};
		}
	}

	// --- Ground ------------------------------------------------------------------

	namespace {
		constexpr gnav::RingId kGatheredRing = -2; // in a gathered patch, its id not yet known


		nav::SheetBox chunkBox(world::ChunkCoordinate coord, std::int64_t periodMm) {
			const geometry::Vec2i64 lo = nav::sheetMillimeters(world::WorldPoint(coord, glm::dvec2(0.0)));
			// Just inside the far sides, so the box meets this chunk and not its neighbours.
			return nav::SheetBox::between(lo, {lo.x + world::kChunkMillimeters - 1, lo.y + world::kChunkMillimeters - 1}, periodMm);
		}

	} // namespace

	void NavigationSystem::rederiveChangedWater() {
		for (const world::ChunkChange& change : chunkChanges->take()) {
			const bool rebuilt = change.kind == world::ChunkChangeKind::GroundRebuilt;
			if (!rebuilt && change.kind != world::ChunkChangeKind::GroundReady) {
				continue;
			}
			++navStats.waterChunksVisited;
			const world::Chunk* chunk = chunkManager->getChunk(change.coordinate);
			const auto			found = water.find(change.coordinate);
			if (chunk == nullptr || found == water.end()) {
				continue;
			}
			const world::ChunkTerrainPolygons& polys = chunk->terrainPolygons();
			ChunkWater&						   chunkWater = found->second;
			if (!rebuilt) {
				chunkWater.terrainVersion = polys.version;
				continue;
			}
			if (chunkWater.terrainVersion == polys.version) {
				continue;
			}

			// Terrain changed under meshed water: its old water comes out and the new water goes in,
			// in one patch.
			gnav::PatchEdits edits;
			edits.removes = chunkWater.rings;
			nav::appendChunkWater(chunk->coordinate(), polys, edits.adds);
			chunkWater.rings.assign(edits.adds.size(), kGatheredRing);
			chunkWater.terrainVersion = polys.version;
			gatheredJob.blockingBoxes.push_back(chunkBox(chunk->coordinate(), detailMesh.period()));
			gatheredJob.patches.push_back(std::move(edits));
			++gatheredJob.routePatches;
			gatheredJob.onPatched.emplace_back([&chunkWater, coord = chunk->coordinate()](const gnav::PatchReport& report, double) {
				for (std::size_t k = 0; k < report.added.size(); ++k) {
					chunkWater.rings[k] = report.added[k];
				}
				const auto what = [coord] { return "water re-derived in " + chunkName(coord); };
				logUnsupported(report, what, [&what](std::size_t) { return what(); });
			});
		}
	}


	// --- Detail ---------------------------------------------------------------------

	bool NavigationSystem::placementReady(world::ChunkCoordinate coord) const {
		return chunkManager->placed(coord) && placement->getChunkIndex(coord) != nullptr;
	}

	std::int64_t NavigationSystem::clockMs() const {
		return std::llround(world->getSystem<TimeSystem>().walkingSeconds() * 1000.0);
	}

	void NavigationSystem::queueRemovedDetail() {
		if (placement == nullptr) {
			return;
		}
		placement->readRemovals(removalCursor, [this](const assets::PlacementExecutor::RemovedEntity& entry) {
			const world::WorldPoint at = entry.point;
			const ObstacleKey		key{at.chunk(), at, entry.defName};
			if (const auto it = obstacleInMesh.find(key); it != obstacleInMesh.end()) {
				// Removals are taken after the joined jobs are collected, so every gathered ring has its id.
				assert(it->second >= 0);
				detailRemovals.push_back(it->second);
				obstacleInMesh.erase(it);
				++obstacleKeysVersion;
			}
		});
	}

	namespace {
		// A placed obstacle over ground already meshed can land across a route: its box closes ground,
		// as a wall's does. `lo` and `hi` are the ring's box.
		bool ringOnMeshedGround(const gnav::PatchableMesh& mesh, const gnav::NavInputPolygon& ring, geometry::Vec2i64 lower, geometry::Vec2i64 upper) {
			const auto meshed = [&mesh](geometry::Vec2i64 point) { return mesh.locate(point) >= 0; };
			return meshed(lower) || meshed(upper) || meshed({lower.x, upper.y}) || meshed({upper.x, lower.y}) ||
				   std::any_of(ring.ring.begin(), ring.ring.end(), meshed);
		}
	} // namespace

	std::vector<ColliderEntityIndex::Entry> NavigationSystem::queueChangedColliderEntities() {
		if (world == nullptr) {
			return {};
		}
		ColliderEntityIndex::Changes changes = colliderEntityIndex.refresh(*world, assets::AssetRegistry::Get());
		for (const ColliderEntityIndex::Entry& entry : changes.removed) {
			const ObstacleKey first = colliderEntityKey(entry, 0);
			auto			  ringKey = firstColliderEntityKey(entry);
			while (ringKey != obstacleInMesh.end() && ringKey->first.sameObstacle(first)) {
				// As queueRemovedDetail: taken after the joined jobs are collected.
				assert(ringKey->second >= 0);
				colliderEntityRemovals.push_back(ringKey->second);
				ringKey = obstacleInMesh.erase(ringKey);
				++obstacleKeysVersion;
			}
		}
		return std::move(changes.added);
	}

	void NavigationSystem::gatherColliderEntities(std::vector<ColliderEntityIndex::Entry> added) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		gnav::PatchEdits			 edits;
		std::vector<ObstacleKey>	 keys;
		bool						 closesGround = false;
		geometry::Ring				 outline;
		for (const ColliderEntityIndex::Entry& entry : added) {
			const assets::AssetDefinition* def = registry.getDefinition(entry.placed.defName);
			if (def == nullptr) {
				continue;
			}
			const std::span<const assets::CollisionShape> colliders = nav::placedObstacleColliders(*def, entry.placed.traits.ageClass);
			for (std::uint32_t index = 0; index < colliders.size(); ++index) {
				if (!nav::placedObstacleOutline(entry.point, entry.placed, colliders[index], outline)) {
					continue;
				}
				gnav::NavInputPolygon ring{outline, true, nav::kProvenancePlaced};
				geometry::Vec2i64	  lower = ring.ring.front();
				geometry::Vec2i64	  upper = lower;
				for (const geometry::Vec2i64& point : ring.ring) {
					lower = {std::min(lower.x, point.x), std::min(lower.y, point.y)};
					upper = {std::max(upper.x, point.x), std::max(upper.y, point.y)};
				}
				if (ringOnMeshedGround(detailMesh, ring, lower, upper)) {
					gatheredJob.blockingBoxes.push_back(nav::SheetBox::between(lower, upper, detailMesh.period()));
					closesGround = true;
				}
				ObstacleKey key = colliderEntityKey(entry, index);
				obstacleInMesh.emplace(key, kGatheredRing);
				++obstacleKeysVersion;
				keys.push_back(std::move(key));
				edits.adds.push_back(std::move(ring));
			}
		}
		if (edits.adds.empty()) {
			return;
		}
		if (closesGround) {
			++gatheredJob.routePatches;
		}
		gatheredJob.patches.push_back(std::move(edits));
		gatheredJob.onPatched.emplace_back([this, keys = std::move(keys)](const gnav::PatchReport& report, double) {
			notePlacedObstaclesAdded(keys, report.added, clockMs());
			const auto what		= [count = keys.size()] { return std::to_string(count) + " placed entities with a collider"; };
			const auto describe = [&keys](std::size_t i) {
				return "entity " + std::to_string(static_cast<unsigned long long>(keys[i].entity)) + " " + keys[i].defName + " at " +
					   pointText(keys[i].point);
			};
			logUnsupported(report, what, describe);
		});
	}

	void NavigationSystem::notePlacedObstaclesAdded(const std::vector<ObstacleKey>& keys, const std::vector<RingId>& added, std::int64_t arrived) {
		++obstacleKeysVersion;
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		// An obstacle's rings are consecutive keys, and it is in nav, collision, and sight whole or not at all: one
		// refused ring takes the rest out (the patch never refuses a blocked ring, but the rule holds), and its rings
		// share one body and one kind (rotatable-placed-items 11.2).
		std::vector<vision::PlacedOccluderIndex::BodyRing> body;
		for (std::size_t first = 0; first < keys.size();) {
			std::size_t end = first + 1;
			while (end < keys.size() && keys[first].entity != kInvalidEntity && keys[end].sameObstacle(keys[first])) {
				++end;
			}
			const bool refused = std::any_of(added.begin() + static_cast<std::ptrdiff_t>(first), added.begin() + static_cast<std::ptrdiff_t>(end),
											 [](RingId ring) { return ring == gnav::kNoRing; });
			for (std::size_t k = first; k < end; ++k) {
				if (!refused) {
					obstacleInMesh.at(keys[k]) = added[k];
					continue;
				}
				// Refused: it never enters the index, so sight and nav agree it is not there.
				obstacleInMesh.erase(keys[k]);
				if (added[k] != gnav::kNoRing) {
					colliderEntityRemovals.push_back(added[k]);
				}
			}
			if (refused) {
				first = end;
				continue;
			}
			// A body lower than a colonist's eye stays out of the occluder index: it blocks walking, never
			// sight (sight-softening.md 2.2).
			const assets::AssetDefinition* def = registry.getDefinition(keys[first].defName);
			// The mesh holds each ring from its first vertex reduced, as sight reads it.
			body.clear();
			if (def == nullptr || !vision::reachesEyeHeight(*def)) {
				first = end;
				continue;
			}
			for (std::size_t k = first; k < end; ++k) {
				const gnav::NavInputPolygon& ring = detailMesh.ring(added[k]).polygon;
				if (ring.provenanceId != nav::kProvenancePlaced || !ring.blocked) {
					continue;
				}
				body.push_back({added[k], &ring.ring});
			}
			if (!body.empty()) {
				placedOccluderIndex.addBody(body, keys[first].defName, arrived);
			}
			first = end;
		}
	}

	void NavigationSystem::gatherRemovals(std::size_t removeBudget) {
		const std::size_t count = std::min(removeBudget, detailRemovals.size());
		if (count == 0 && colliderEntityRemovals.empty()) {
			return;
		}
		// The collider entities' first and outside the budget: they are few, and a moved one's new ring
		// goes in after this patch in the same job, so its old ring must leave in it.
		gnav::PatchEdits edits;
		edits.removes = std::move(colliderEntityRemovals);
		colliderEntityRemovals.clear();
		edits.removes.insert(edits.removes.end(), detailRemovals.begin(), detailRemovals.begin() + static_cast<std::ptrdiff_t>(count));
		// The ids it removes, for the placed occluder index: a count would not say which entries leave.
		std::vector<RingId> removed = edits.removes;
		gatheredJob.patches.push_back(std::move(edits));
		gatheredJob.onPatched.emplace_back([this, removed = std::move(removed)](const gnav::PatchReport& report, double) {
			for (const RingId ring : removed) {
				placedOccluderIndex.remove(ring);
			}
			const auto what = [count = removed.size()] { return std::to_string(count) + " placed obstacles removed"; };
			logUnsupported(report, what, [&what](std::size_t) { return what(); });
		});
		detailRemovals.erase(detailRemovals.begin(), detailRemovals.begin() + static_cast<std::ptrdiff_t>(count));
	}

	void NavigationSystem::gatherLimits(std::size_t addBudget, std::size_t limitBudget, bool holdLimits) {
		if (landingLimit.has_value() && limitServable(*landingLimit) && serveLimit(*landingLimit, addBudget)) {
			landingLimit.reset();
		}
		limitsPending = landingLimit.has_value() && limitServable(*landingLimit) ? 1 : 0;
		std::size_t served = 0;
		for (auto it = limitQueue.begin(); it != limitQueue.end();) {
			if (limitStranded(*it)) {
				++limitsDropped;
				it = limitQueue.erase(it);
				continue;
			}
			if (it->coverChecked != detailMesh.epoch()) {
				it->coverChecked = detailMesh.epoch();
				if (detailMesh.groundCovers(it->outline)) {
					noteServed(*it);
					it = limitQueue.erase(it);
					continue;
				}
			}
			if (!limitServable(*it)) {
				++it;
				continue;
			}
			if (limitUrgent(*it)) {
				std::size_t whole = kUnlimited;
				serveLimit(*it, whole);
				++navStats.urgentLimits;
				it = limitQueue.erase(it);
				continue;
			}
			if (served == limitBudget || addBudget == 0 || (holdLimits && limitHoldable(*it))) {
				++limitsPending;
				++it;
				continue;
			}
			if (!serveLimit(*it, addBudget)) {
				++limitsPending;
				++it;
				continue;
			}
			++served;
			it = limitQueue.erase(it);
		}
	}

	bool NavigationSystem::serveLimit(const MeshLimit& limit, std::size_t& budget) {
		struct Found {
			ObstacleKey			  key;
			gnav::NavInputPolygon ring;
			geometry::Vec2i64	  lo;
			geometry::Vec2i64	  hi;
		};
		std::vector<Found> found;
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const world::WorldPoint		 low	  = nav::sheetPoint(limit.centre.sheet(), limit.query.low);
		const glm::vec2				 size	  = nav::offsetMeters(limit.query.size);
		const geometry::Vec2i64		 centreMm = nav::sheetMillimeters(limit.centre);
		everyChunkIn(limit.query, [&](world::ChunkCoordinate coord) {
			const world::WorldGrid& grid = placement->placedGrid();
			for (const assets::PlacedEntity* e : placement->getChunkIndex(coord)->queryBox(assets::metersInChunk(grid, coord, low), size)) {
				const world::WorldPoint at = e->point(grid, coord);
				ObstacleKey				key{at.chunk(), at, e->defName};
				if (obstacleInMesh.contains(key)) {
					continue;
				}
				std::optional<gnav::NavInputPolygon> ring = nav::placedObstacleRing(at, *e, registry);
				if (!ring.has_value()) {
					continue;
				}
				// The footprint's box against the disc the limit circumscribes, the centre read from the box.
				geometry::Vec2i64 boxLo = ring->ring.front();
				geometry::Vec2i64 boxHi = boxLo;
				for (const geometry::Vec2i64& p : ring->ring) {
					boxLo = {std::min(boxLo.x, p.x), std::min(boxLo.y, p.y)};
					boxHi = {std::max(boxHi.x, p.x), std::max(boxHi.y, p.y)};
				}
				const geometry::Vec2i64 centre = geometry::lift(centreMm, boxLo, detailMesh.period());
				const std::int64_t		gx	   = std::max<std::int64_t>({0, boxLo.x - centre.x, centre.x - boxHi.x});
				const std::int64_t		gy	   = std::max<std::int64_t>({0, boxLo.y - centre.y, centre.y - boxHi.y});
				if (gx * gx + gy * gy <= limit.circumradiusMm * limit.circumradiusMm) {
					found.push_back({std::move(key), std::move(*ring), boxLo, boxHi});
				}
			}
			return true;
		});
		// Key order, so a limit's obstacles go in the same order however the index returns them.
		std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.key < b.key; });

		const std::size_t take = std::min(found.size(), budget);
		budget -= take;
		const bool		  withGround = take == found.size();
		gnav::PatchEdits  edits;
		std::vector<ObstacleKey> keys;
		bool closesGround = false;
		for (std::size_t k = 0; k < take; ++k) {
			if (ringOnMeshedGround(detailMesh, found[k].ring, found[k].lo, found[k].hi)) {
				gatheredJob.blockingBoxes.push_back(nav::SheetBox::between(found[k].lo, found[k].hi, detailMesh.period()));
				closesGround = true;
			}
			edits.adds.push_back(std::move(found[k].ring));
			obstacleInMesh.emplace(found[k].key, kGatheredRing);
			++obstacleKeysVersion;
			keys.push_back(std::move(found[k].key));
		}
		std::vector<world::ChunkCoordinate> waterChunks;
		std::vector<std::size_t>			waterRings; // per chunk in waterChunks, how many rings
		if (withGround) {
			everyChunkIn(limit.query, [&](world::ChunkCoordinate coord) {
				if (water.contains(coord)) {
					return true;
				}
				const world::Chunk*	   chunk = chunkManager->getChunk(coord);
				const std::size_t	   first = edits.adds.size();
				nav::appendChunkWater(coord, chunk->terrainPolygons(), edits.adds);
				ChunkWater& w	  = water[coord];
				w.terrainVersion = chunk->terrainPolygons().version;
				w.rings.assign(edits.adds.size() - first, kGatheredRing);
				waterChunks.push_back(coord);
				waterRings.push_back(edits.adds.size() - first);
				return true;
			});
			edits.adds.push_back({limit.outline, false, nav::kProvenanceBorder});
			gatheredJob.groundOutlines.push_back(limit.outline);
		}
		if (withGround || closesGround) {
			++gatheredJob.routePatches;
		}
		if (edits.adds.empty()) {
			return withGround;
		}
		const std::size_t rings = edits.adds.size();
		gatheredJob.patches.push_back(std::move(edits));
		// Its mover's served limit only once joined: until then what he sees is bounded by the last.
		std::optional<MeshLimit> ground;
		if (withGround) {
			ground = MeshLimit{.mover = limit.mover, .centre = limit.centre, .rangeMm = limit.rangeMm, .taken = limit.taken};
		}
		gatheredJob.onPatched.emplace_back([this, keys = std::move(keys), waterChunks = std::move(waterChunks), waterRings = std::move(waterRings),
											ground = std::move(ground), withGround, rings, mover = limit.mover, centre = limit.centre,
											rangeMm = limit.rangeMm](const gnav::PatchReport& report, double ms) {
			const std::vector<RingId>& added = report.added;
			if (ground.has_value()) {
				noteServed(*ground);
			}
			notePlacedObstaclesAdded(keys, added, clockMs());
			std::size_t k = keys.size();
			for (std::size_t c = 0; c < waterChunks.size(); ++c) {
				std::vector<RingId>& ids = water.at(waterChunks[c]).rings;
				for (std::size_t r = 0; r < waterRings[c]; ++r) {
					ids[r] = added[k++];
				}
			}
			const auto what = [&] {
				return std::string(withGround ? "the mesh limit" : "placed obstacles of the mesh limit") + " of mover " +
					   std::to_string(static_cast<unsigned long long>(mover)) + " round " + pointText(centre) + " R " + std::to_string(rangeMm) +
					   " mm";
			};
			const auto describe = [&](std::size_t i) {
				if (i < keys.size()) {
					const ObstacleKey& key = keys[i];
					return "placed obstacle " + key.defName + " at " +
						   pointText(key.point) + " in " + chunkName(key.chunk);
				}
				std::size_t at = keys.size();
				for (std::size_t c = 0; c < waterChunks.size(); ++c) {
					if (i < at + waterRings[c]) {
						return "water of " + chunkName(waterChunks[c]);
					}
					at += waterRings[c];
				}
				return what();
			};
			logUnsupported(report, what, describe);
			// Permanent nav-mesh work diagnostic: a limit's placed obstacles, and its water and ground
			// once they go. DEBUG, dev-tools log server.
			LOG_DEBUG(Engine, "[NavBuild] limit %s %.3f ms rings %zu obstacles %zu", withGround ? "ground" : "obstacles", ms, rings, keys.size());
		});
		return withGround;
	}

	// --- The forward snap -------------------------------------------------------------

	namespace {
		// The part of a..b inside lo..hi, as parameters along it, or nothing.
		std::optional<std::pair<float, float>> clipToRect(glm::vec2 a, glm::vec2 b, glm::vec2 lo, glm::vec2 hi) {
			float t0 = 0.0F;
			float t1 = 1.0F;
			for (int axis = 0; axis < 2; ++axis) {
				const float d = b[axis] - a[axis];
				if (d == 0.0F) {
					if (a[axis] < lo[axis] || a[axis] > hi[axis]) {
						return std::nullopt;
					}
					continue;
				}
				float enter = (lo[axis] - a[axis]) / d;
				float leave = (hi[axis] - a[axis]) / d;
				if (enter > leave) {
					std::swap(enter, leave);
				}
				t0 = std::max(t0, enter);
				t1 = std::min(t1, leave);
				if (t0 > t1) {
					return std::nullopt;
				}
			}
			return std::pair{t0, t1};
		}
	} // namespace

	void NavigationSystem::restampRoutes(const std::vector<nav::SheetBox>& closed) const {
		if (world == nullptr) {
			return;
		}
		const std::uint64_t previous = routeGeneration - 1;
		// A route current before the change stays current unless ground closed across its rest. Each
		// leg is read in metres from the box's low corner, the short way round.
		const std::int64_t period  = detailMesh.period();
		const auto		   fromBox = [period](const nav::SheetBox& box, world::WorldPoint point) {
			return nav::offsetMeters(geometry::relative(nav::sheetMillimeters(point), box.low, period));
		};
		for (auto [entity, location, path] : world->view<Location, NavPath>()) {
			if (!path.valid || path.builtNavVersion != previous) {
				continue;
			}
			const AgentRadius* agent   = world->getComponent<AgentRadius>(entity);
			const float		   radius  = agent != nullptr ? agent->radiusMeters : AgentRadius{}.radiusMeters;
			bool			   crossed = false;
			world::WorldPoint  from	   = location.point;
			for (std::size_t next = path.current; next < path.waypoints.size() && !crossed; ++next) {
				for (const nav::SheetBox& box : closed) {
					const glm::vec2 size = nav::offsetMeters(box.size);
					if (clipToRect(fromBox(box, from), fromBox(box, path.waypoints[next]), -glm::vec2{radius}, size + glm::vec2{radius}).has_value()) {
						crossed = true;
						break;
					}
				}
				from = path.waypoints[next];
			}
			if (!crossed) {
				path.builtNavVersion = routeGeneration;
			}
		}
	}

	void NavigationSystem::markStrayedRoutes() {
		if (world == nullptr) {
			return;
		}
		const float			kOff2	= static_cast<float>(kOffRouteMm * kOffRouteMm) / 1.0e6F;
		const std::uint64_t current = generation();
		for (auto [entity, location, path] : world->view<Location, NavPath>()) {
			(void)entity;
			if (path.done() || path.builtNavVersion != current) {
				continue;
			}
			// The leg it is on runs from the waypoint it last passed to the one it steers for, read
			// in metres from where it stands.
			const glm::vec2 to	 = world::offset(location.point, path.waypoints[path.current]);
			const glm::vec2 from = path.current > 0 ? world::offset(location.point, path.waypoints[path.current - 1]) : to;
			const glm::vec2 leg	 = to - from;
			const float		len2 = dist2(from, to);
			const float		t	 = len2 > 0.0F ? std::clamp(glm::dot(-from, leg) / len2, 0.0F, 1.0F) : 0.0F;
			if (glm::dot(from + leg * t, from + leg * t) > kOff2) {
				path.builtNavVersion = kStaleRoute;
			}
		}
	}

	bool NavigationSystem::placedObstacleInNavMesh(world::WorldPoint at, const assets::PlacedEntity& entity) const {
		const auto				it = obstacleInMesh.find(ObstacleKey{at.chunk(), at, entity.defName});
		return it != obstacleInMesh.end() && it->second >= 0;
	}

	bool NavigationSystem::placedObstacleInNavMesh(EntityID entity) const {
		const ColliderEntityIndex::Entry* entry = colliderEntityIndex.find(entity);
		if (entry == nullptr) {
			return false;
		}
		const ObstacleKey first = colliderEntityKey(*entry, 0);
		bool			  any	= false;
		for (auto ringKey = firstColliderEntityKey(*entry); ringKey != obstacleInMesh.end() && ringKey->first.sameObstacle(first); ++ringKey) {
			if (ringKey->second < 0) {
				return false;
			}
			any = true;
		}
		return any;
	}

	bool NavigationSystem::snapHolds(EntityID mover) const {
		return std::binary_search(snapHeld.begin(), snapHeld.end(), mover);
	}

	void NavigationSystem::snapMovers() {
		const std::vector<EntityID> heldBefore = std::move(snapHeld);
		snapHeld.clear();
		if (world == nullptr || detailMesh.liveTriangleCount() == 0) {
			return;
		}
		// A route is planned over what the mover remembers, so it can run through a wall it hasn't
		// seen: a candidate has to be walkable in truth, its disc clear on all sides, and the walk
		// stops at the first face that blocks in truth for a reason other than detail (a wall, water,
		// unmeshed ground). Nothing past that is a candidate. The disc is sampled out to its rim at
		// the snap step along 8 rays, so a wall band thinner than the radius can't fall between.
		const float step = static_cast<float>(kSnapStepMm) / static_cast<float>(geometry::kMillimetersPerMeter);

		const auto clearFor = [this, step](world::WorldPoint p, float radius) {
			const AskedAt at = askedAt(p);
			const Anchored around{detailMesh, at.anchor};
			if (!truthWalkable(around, at.asked)) {
				return false;
			}
			const int rings = std::max(1, static_cast<int>(std::ceil(radius / step)));
			for (int k = 0; k < 8; ++k) {
				const float	 angle = 6.2831853F * static_cast<float>(k) / 8.0F;
				const glm::vec2 ray{std::cos(angle), std::sin(angle)};
				for (int r = 1; r <= rings; ++r) {
					if (!truthWalkable(around, at.asked + ray * (radius * static_cast<float>(r) / static_cast<float>(rings)))) {
						return false;
					}
				}
			}
			return true;
		};
		const auto stopsTheWalk = [this](world::WorldPoint p) {
			const std::int32_t tri = detailMesh.locate(nav::sheetMillimeters(p));
			if (tri < 0) {
				return true;
			}
			const gnav::NavTriangle& t = detailMesh.triangles()[static_cast<std::size_t>(tri)];
			return !gnav::truthTraversable(t) && !isDetailTag(t.faceBlocker);
		};

		for (auto [entity, location, agent] : world->view<Location, AgentRadius>()) {
			// Walked in a frame anchored at the mover.
			const world::Frame frame = world::Frame::at(location.point);
			const glm::vec2	   standing = frame.meters(location.point);
			const std::int32_t tri = detailMesh.locate(nav::sheetMillimeters(location.point));
			if (tri < 0 || !isDetailTag(detailMesh.triangles()[static_cast<std::size_t>(tri)].faceBlocker)) {
				continue;
			}
			NavPath*	path   = world->getComponent<NavPath>(entity);
			const float radius = agent.radiusMeters;

			// With a route: forward along what remains of it only, from where it stands to the
			// waypoint it is steering for, then on through the rest. Points behind it are never
			// candidates; with none ahead it stays put and its route goes stale, so the AI replans
			// from where it stands. Held last tick and its route still stale (no new one came), it has
			// no route.
			const bool stuck  = path != nullptr && path->builtNavVersion == kStaleRoute && std::binary_search(heldBefore.begin(), heldBefore.end(), entity);
			const bool routed = path != nullptr && !path->done() && !stuck;
			if (!routed) {
				// Without a route: the nearest point, out in rings of the snap step, that the route case
				// would take: walkable in truth with its clearance, reached in a straight line that
				// crosses no wall or water, so it stays on its own side of a wall. Never behind its
				// heading: the leg of a stale route it steers along, else its velocity.
				glm::vec2 heading{0.0F, 0.0F};
				if (path != nullptr && !path->done()) {
					const world::WorldPoint here = location.point;
					heading = world::offset(path->current > 0 ? path->waypoints[path->current - 1] : here, path->waypoints[path->current]);
				} else if (const Velocity* velocity = world->getComponent<Velocity>(entity); velocity != nullptr) {
					heading = velocity->value;
				}
				const auto reachable = [&](glm::vec2 to) {
					if (glm::dot(to - standing, heading) < 0.0F) {
						return false;
					}
					const int steps = std::max(1, static_cast<int>(std::ceil(std::sqrt(dist2(standing, to)) / step)));
					for (int i = 1; i <= steps; ++i) {
						if (stopsTheWalk(frame.point(standing + (to - standing) * (static_cast<float>(i) / static_cast<float>(steps))))) {
							return false;
						}
					}
					return true;
				};
				constexpr int	kSpokes	  = 16;
				constexpr float kMaxReach = 4.0F;
				bool			snapped	  = false;
				for (float r = step; r <= kMaxReach && !snapped; r += step) {
					for (int k = 0; k < kSpokes && !snapped; ++k) {
						const float		angle = 6.2831853F * static_cast<float>(k) / static_cast<float>(kSpokes);
						const glm::vec2 spot  = standing + r * glm::vec2{std::cos(angle), std::sin(angle)};
						if (clearFor(frame.point(spot), radius) && reachable(spot)) {
							setPosition(*world, entity, frame.point(spot));
							snapped		   = true;
						}
					}
				}
				if (!snapped) {
					snapHeld.push_back(entity);
				}
				continue;
			}
			bool	  moved	  = false;
			bool	  stopped = false;
			glm::vec2 from	  = standing;
			for (std::size_t next = path->current; next < path->waypoints.size() && !moved && !stopped; ++next) {
				const glm::vec2 to	   = frame.meters(path->waypoints[next]);
				const float		length = std::sqrt(dist2(from, to));
				const int		steps  = std::max(1, static_cast<int>(std::ceil(length / step)));
				for (int i = 1; i <= steps && !moved && !stopped; ++i) {
					const glm::vec2 p = from + (to - from) * (static_cast<float>(i) / static_cast<float>(steps));
					if (stopsTheWalk(frame.point(p))) {
						stopped = true;
					} else if (clearFor(frame.point(p), radius)) {
						setPosition(*world, entity, frame.point(p));
						path->current  = next;
						moved		   = true;
					}
				}
				from = to;
			}
			if (!moved) {
				path->builtNavVersion = kStaleRoute;
				snapHeld.push_back(entity);
			}
		}
		std::sort(snapHeld.begin(), snapHeld.end());
	}

	// --- Landing -------------------------------------------------------------------

	NavigationSystem::GroupSpawn NavigationSystem::groupSpawnPoints(world::WorldPoint drop, std::size_t count, float ringRadiusMeters,
																	float minSeparationMeters, float clearanceMeters,
																	const std::function<void(const GroupSpawn&)>& clearLanding) {
		// Candidate search around a seed: the seed, then rings kSearchStepM apart, kSearchAngles
		// points each, out to kSearchRings -- nearest first, a fixed order so a landing is
		// deterministic.
		static constexpr float kSearchStepM	 = 0.5F;
		static constexpr int   kSearchRings	 = 40; // 20 m
		static constexpr int   kSearchAngles = 16;
		static constexpr float kTwoPi		 = 6.2831853F;
		const float			   reachM		 = kSearchStepM * static_cast<float>(kSearchRings);

		auto ringPoints = [count, ringRadiusMeters](glm::vec2 center) {
			std::vector<glm::vec2> pts;
			pts.reserve(count);
			for (std::size_t i = 0; i < count; ++i) {
				if (count == 1) {
					pts.push_back(center);
					break;
				}
				const float angle = kTwoPi * static_cast<float>(i) / static_cast<float>(count);
				pts.push_back(center + glm::vec2{std::cos(angle), std::sin(angle)} * ringRadiusMeters);
			}
			return pts;
		};

		// The search runs in metres in a frame anchored at the drop.
		const world::Frame frame = world::Frame::at(drop);
		const glm::vec2	   dropMeters = frame.meters(drop);
		const auto		   pointsOf = [&frame](const std::vector<glm::vec2>& meters) {
			std::vector<world::WorldPoint> points;
			points.reserve(meters.size());
			for (const glm::vec2 point : meters) {
				points.push_back(frame.point(point));
			}
			return points;
		};

		GroupSpawn out{drop, pointsOf(ringPoints(dropMeters))};
		if (chunkManager == nullptr || count == 0) {
			return out;
		}

		// The landing runs before the first update: bring in walls and the landing limit, and wait for
		// it. The searches below reach 2 x reachM + ringRadiusMeters + clearanceMeters from the drop,
		// well inside it.
		settle();
		gatherWalls();
		landingLimit = makeLimit(kInvalidEntity, drop, kLandingSightMeters);
		gatherLimits(kUnlimited, 0, false);
		settle();

		auto clear = [this, &frame, clearanceMeters](glm::vec2 p) {
			if (!pointOnGround(detailMesh, nav::sheetMillimeters(frame.point(p)), landingFace)) {
				return false;
			}
			for (int k = 0; k < 8; ++k) {
				const float angle = kTwoPi * static_cast<float>(k) / 8.0F;
				if (!pointOnGround(detailMesh, nav::sheetMillimeters(frame.point(p + glm::vec2{std::cos(angle), std::sin(angle)} * clearanceMeters)), landingFace)) {
					return false;
				}
			}
			return true;
		};
		auto firstAround = [&](glm::vec2 seed, const auto& accept) -> std::optional<glm::vec2> {
			if (accept(seed)) {
				return seed;
			}
			for (int ring = 1; ring <= kSearchRings; ++ring) {
				const float r = kSearchStepM * static_cast<float>(ring);
				for (int a = 0; a < kSearchAngles; ++a) {
					const float		angle = kTwoPi * static_cast<float>(a) / static_cast<float>(kSearchAngles);
					const glm::vec2 c	  = seed + glm::vec2{std::cos(angle), std::sin(angle)} * r;
					if (accept(c)) {
						return c;
					}
				}
			}
			return std::nullopt;
		};

		const auto terrainWalkableNear = [this, &frame](glm::vec2 meters) {
			const std::optional<world::WorldPoint> found = nearestTerrainWalkablePoint(frame.point(meters));
			return found.has_value() ? frame.meters(*found) : meters;
		};

		// Bias the center inland: the nearest spot whose whole ring stands on clear ground.
		const glm::vec2 snapped		   = terrainWalkableNear(dropMeters);
		const auto		wholeRingClear = [&](glm::vec2 c) {
			 const std::vector<glm::vec2> pts = ringPoints(c);
			 return std::all_of(pts.begin(), pts.end(), clear);
		};
		const glm::vec2 center = firstAround(snapped, wholeRingClear).value_or(snapped);

		const float			   minSep2 = minSeparationMeters * minSeparationMeters;
		std::vector<glm::vec2> placed;
		for (const glm::vec2& seed : ringPoints(center)) {
			const auto spaced = [&](glm::vec2 p) {
				for (const glm::vec2& q : placed) {
					if (dist2(p, q) < minSep2) {
						return false;
					}
				}
				return clear(p);
			};
			placed.push_back(firstAround(seed, spaced).value_or(terrainWalkableNear(seed)));
		}
		out.center = frame.point(center);
		out.points = pointsOf(placed);
		if (clearLanding) {
			clearLanding(out);
			queueRemovedDetail();
			gatherRemovals(kUnlimited);
			settle();
		}
		return out;
	}

	// --- State ---------------------------------------------------------------------

	bool NavigationSystem::hasMesh() const {
		join();
		return detailMesh.liveTriangleCount() > 0;
	}

	bool NavigationSystem::isBuilding() const {
		join();
		return limitsPending > 0 || !detailRemovals.empty() || !gatheredJob.empty();
	}

	std::uint64_t NavigationSystem::generation() const {
		join();
		return routeGeneration;
	}

	std::uint64_t NavigationSystem::awaitedGroundEpoch() const {
		join();
		return routeGeneration + limitsDropped;
	}

	const geometry::nav::PatchableMesh& NavigationSystem::navMesh() const {
		join();
		return detailMesh;
	}

	// --- Queries -------------------------------------------------------------------

	bool NavigationSystem::inSimArea(world::WorldPoint point) const {
		join();
		return detailMesh.locate(nav::sheetMillimeters(point)) >= 0;
	}

	nav::RouteTicket NavigationSystem::requestRoute(world::WorldPoint start, std::span<const world::WorldPoint> goals, float agentRadiusMeters,
												   const gnav::BeliefFilter& belief) {
		join();
		const nav::RouteTicket ticket = nextRouteTicket++;
		++routeStatsTotal.requests;
		const geometry::Vec2i64 startMm		= nav::sheetMillimeters(start);
		const bool				startOnMesh = detailMesh.locate(startMm) >= 0;
		nav::RouteRequestArgs	args{.start = start, .agentRadiusMm = radiusMm(agentRadiusMeters), .belief = belief};
		std::vector<std::int32_t> goalIndices;
		bool					  goalComing = false;
		const gnav::NavView		  view		 = detailMesh.view();
		const std::int32_t		  startTri	 = startOnMesh ? gnav::standingTriangle(view, startMm, belief) : -1;
		if (startTri >= 0) {
			const gnav::MeshComponents& labels = detailMesh.components();
			for (std::size_t i = 0; i < goals.size(); ++i) {
				const world::WorldPoint goal	= goals[i];
				const geometry::Vec2i64 goalMm	= nav::sheetMillimeters(goal);
				const std::int32_t		goalTri = gnav::standingTriangle(view, goalMm, belief);
				if (goalTri >= 0 && labels.sameComponent(startTri, goalTri)) {
					args.goals.push_back(goal);
					goalIndices.push_back(static_cast<std::int32_t>(i));
				} else if (!goalComing && detailMesh.locate(goalMm) < 0) {
					goalComing = groundComing(goalMm);
				}
			}
		}
		if (args.goals.empty()) {
			const bool waits = startOnMesh ? goalComing : groundComing(startMm);
			++routeStatsTotal.answeredAtOnce;
			answeredAtOnce.emplace(ticket, RouteAnswer{.outcome	   = waits ? nav::RouteOutcome::AwaitingMesh : nav::RouteOutcome::NoKnownWay,
													   .labelEpoch = detailMesh.components().epoch(),
													   .patchEpoch = detailMesh.epoch()});
			takeableSince.emplace_back(routeTick, ticket);
			countOutstandingRoutes();
			return ticket;
		}
		const nav::RouteTicket queued = routes.request(args);
		queuedRoutes.emplace(ticket, QueuedRoute{.queued = queued, .sheet = start.sheet(), .goalIndices = std::move(goalIndices), .goalComing = goalComing});
		byQueueTicket.emplace(queued, ticket);
		countOutstandingRoutes();
		return ticket;
	}

	std::optional<NavigationSystem::RouteAnswer> NavigationSystem::takeRouteAnswer(nav::RouteTicket ticket) {
		if (const auto at = answeredAtOnce.find(ticket); at != answeredAtOnce.end()) {
			RouteAnswer answer = std::move(at->second);
			answeredAtOnce.erase(at);
			++routeStatsTotal.answered;
			countOutstandingRoutes();
			return answer;
		}
		const auto queued = queuedRoutes.find(ticket);
		if (queued == queuedRoutes.end()) {
			return std::nullopt;
		}
		std::optional<nav::RouteAnswer> found = routes.takeAnswer(queued->second.queued);
		if (!found.has_value()) {
			return std::nullopt;
		}
		const bool	waits = found->outcome == nav::RouteOutcome::NoKnownWay && queued->second.goalComing;
		RouteAnswer answer{.outcome	   = waits ? nav::RouteOutcome::AwaitingMesh : found->outcome,
						   .labelEpoch = found->epochs.labels,
						   .patchEpoch = found->epochs.patches,
						   .restarts   = found->restarts,
						   .expansions = found->path.nodesExpanded};
		if (found->outcome == nav::RouteOutcome::Routed) {
			answer.goalIndex = queued->second.goalIndices[static_cast<std::size_t>(found->goalIndex)];
			answer.waypoints.reserve(found->path.points.size());
			double lengthMm = 0.0;
			for (std::size_t i = 0; i < found->path.points.size(); ++i) {
				answer.waypoints.push_back(nav::sheetPoint(queued->second.sheet, found->path.points[i]));
				if (i > 0) {
					const geometry::Vec2i64& a = found->path.points[i - 1];
					const geometry::Vec2i64& b = found->path.points[i];
					lengthMm += std::hypot(static_cast<double>(b.x - a.x), static_cast<double>(b.y - a.y));
				}
			}
			answer.lengthMeters = static_cast<float>(lengthMm / static_cast<double>(geometry::kMillimetersPerMeter));
		}
		byQueueTicket.erase(queued->second.queued);
		queuedRoutes.erase(queued);
		++routeStatsTotal.answered;
		routeStatsTotal.restarts += answer.restarts;
		countOutstandingRoutes();
		return answer;
	}

	bool NavigationSystem::routeTicketLive(nav::RouteTicket ticket) const {
		return answeredAtOnce.contains(ticket) || queuedRoutes.contains(ticket);
	}

	void NavigationSystem::cancelRoute(nav::RouteTicket ticket) {
		answeredAtOnce.erase(ticket);
		if (const auto queued = queuedRoutes.find(ticket); queued != queuedRoutes.end()) {
			routes.cancel(queued->second.queued);
			byQueueTicket.erase(queued->second.queued);
			queuedRoutes.erase(queued);
		}
		countOutstandingRoutes();
	}

	bool NavigationSystem::isOnMesh(world::WorldPoint point) const {
		join();
		return pointOnFace(detailMesh, nav::sheetMillimeters(point), moverFace);
	}

	bool NavigationSystem::isValidPosition(world::WorldPoint point) const {
		join();
		const AskedAt at = askedAt(point);
		return terrainWalkable(Anchored{detailMesh, at.anchor}, at.asked);
	}

	std::optional<NavigationSystem::PlacedObstacle> NavigationSystem::placedObstacleAt(world::WorldPoint key, const geometry::Vec2i64& anchor) const {
		const Anchored mesh{detailMesh, anchor};
		const auto	   obstacleOf = [this, &mesh](gnav::RingId id) {
			const std::vector<geometry::Vec2i64>& outline = detailMesh.ring(id).polygon.ring;
			glm::vec2							  centre{0.0F, 0.0F};
			for (const geometry::Vec2i64& v : outline) {
				centre += mesh.meters(v);
			}
			centre /= static_cast<float>(outline.size());
			float extent2 = 0.0F;
			for (const geometry::Vec2i64& v : outline) {
				extent2 = std::max(extent2, dist2(centre, mesh.meters(v)));
			}
			return PlacedObstacle{centre, std::sqrt(extent2)};
		};
		// The entity standing exactly here: its key sorts first among the keys of its position.
		const ObstacleKey at{key.chunk(), key, {}};
		if (const auto it = obstacleInMesh.lower_bound(at); it != obstacleInMesh.end() && it->first.chunk == at.chunk && it->first.point == at.point &&
															 it->second >= 0) {
			return obstacleOf(it->second);
		}
		const std::int32_t tri = detailMesh.locate(anchor);
		if (tri < 0) {
			return std::nullopt;
		}
		std::optional<PlacedObstacle> nearest;
		for (const gnav::RingId id : detailMesh.cover(tri)) {
			if (id == gnav::kGroundToken || !isDetailTag(detailMesh.ring(id).polygon.provenanceId)) {
				continue;
			}
			const PlacedObstacle obstacle = obstacleOf(id);
			if (!nearest.has_value() || dist2({0.0F, 0.0F}, obstacle.centre) < dist2({0.0F, 0.0F}, nearest->centre)) {
				nearest = obstacle;
			}
		}
		return nearest;
	}

	BasicStandPoints<glm::vec2> NavigationSystem::standPointsNear(const geometry::Vec2i64& anchor, glm::vec2 asked, world::WorldPoint key,
																   glm::vec2 from, float agentRadiusMeters,
																   std::optional<geometry::nav::ComponentLabel> on) const {
		join();
		const Anchored				mesh{detailMesh, anchor};
		const glm::vec2				target = asked;
		BasicStandPoints<glm::vec2> stands;
		if (mesh.locate(target) < 0) {
			return stands;
		}
		// Walkable in truth on the nav mesh, so in no placed obstacle it holds.
		const auto standable = [&](glm::vec2 p) { return truthWalkable(mesh, p); };
		const std::optional<PlacedObstacle> collider = placedObstacleAt(key, anchor);
		if (!collider.has_value()) {
			const std::vector<BuiltBand> bands = bandsIn(mesh, builtBands(builtWallBands, constructionWorld));
			if (standable(target)) {
				// Where his disc fits (nearestPathablePoint's clearance), so WallCollisionSystem never holds him short of
				// it: within a disc's width, on the target's side of every wall. Only walls that reach that far matter.
				const float					 reach = 2.0F * agentRadiusMeters;
				const std::vector<BuiltBand> near  = bandsNear(bands, target, reach + agentRadiusMeters + kClearMarginMeters);
				const std::optional<glm::vec2> clear =
					nearestStandableWhere(mesh, target, agentRadiusMeters, near, reach * reach,
										  [&](glm::vec2 point) { return !lineMeetsBand(target, point, near); });
				if (clear.has_value()) {
					stands.push(*clear);
				}
				return stands;
			}
			if (const BuiltBand* band = bandHolding(target, bands)) {
				stands = besideBand(mesh, *band, target, agentRadiusMeters, bands);
				if (stands.size() == BasicStandPoints<glm::vec2>::kCapacity && dist2(stands[1], from) < dist2(stands[0], from)) {
					std::swap(stands.points[0], stands.points[1]);
				}
				return stands;
			}
			const auto truthFace = [this](std::int32_t triangle) {
				return gnav::truthTraversable(detailMesh.triangles()[static_cast<std::size_t>(triangle)]);
			};
			if (const std::optional<glm::vec2> nearest = nearestFaceOnMesh(mesh, target, truthFace)) {
				stands.push(*nearest);
			}
			return stands;
		}
		// Round the collider at the disc's radius out from it, nearest the colonist first.
		const float								 standOff = collider->extent + agentRadiusMeters + 0.05F;
		constexpr int							 kSpots	  = 32;
		std::array<std::pair<float, glm::vec2>, kSpots> spots;
		for (int k = 0; k < kSpots; ++k) {
			const float		angle = 6.2831853F * static_cast<float>(k) / static_cast<float>(kSpots);
			const glm::vec2 spot  = collider->centre + standOff * glm::vec2{std::cos(angle), std::sin(angle)};
			spots[static_cast<std::size_t>(k)] = {dist2(spot, from), spot};
		}
		std::sort(spots.begin(), spots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		for (const auto& [d2, spot] : spots) {
			if (standable(spot) && (!on.has_value() || detailMesh.components().label(mesh.locate(spot)) == *on)) {
				stands.push(spot);
				return stands;
			}
		}
		return stands;
	}

	NavigationSystem::GroundNear
	NavigationSystem::groundNear(world::WorldPoint lower, world::WorldPoint upper, const std::vector<world::WorldPoint>& seeds,
								 const std::vector<EntityID>& openUnder) const {
		join();
		GroundNear				  found;
		const geometry::Vec2i64	  low = nav::sheetMillimeters(lower);
		const geometry::Vec2i64	  high = geometry::lift(nav::sheetMillimeters(upper), low, detailMesh.period());
		std::unordered_set<RingId> under;
		for (const EntityID entity : openUnder) {
			const ColliderEntityIndex::Entry* entry = entity != kInvalidEntity ? colliderEntityIndex.find(entity) : nullptr;
			if (entry == nullptr) {
				continue;
			}
			const ObstacleKey first = colliderEntityKey(*entry, 0);
			for (auto ringKey = firstColliderEntityKey(*entry); ringKey != obstacleInMesh.end() && ringKey->first.sameObstacle(first); ++ringKey) {
				if (ringKey->second >= 0) {
					under.insert(ringKey->second);
				}
			}
		}
		// Standable in truth; a face only `openUnder`'s rings block is read as the ground beneath them.
		const auto open = [&](std::int32_t triangle) {
			const gnav::NavTriangle& face = detailMesh.triangles()[static_cast<std::size_t>(triangle)];
			if (gnav::truthTraversable(face)) {
				return true;
			}
			if (under.empty() || !isDetailTag(face.faceBlocker)) {
				return false;
			}
			for (const gnav::RingId ring : detailMesh.cover(triangle)) {
				if (ring != gnav::kGroundToken && isDetailTag(detailMesh.ring(ring).polygon.provenanceId) && !under.contains(ring)) {
					return false;
				}
			}
			return gnav::truthTraversable(groundBeneath(detailMesh, triangle));
		};
		const auto meetsBox = [&](const std::array<geometry::Vec2i64, 3>& corners) {
			const auto [minX, maxX] = std::minmax({corners[0].x, corners[1].x, corners[2].x});
			const auto [minY, maxY] = std::minmax({corners[0].y, corners[1].y, corners[2].y});
			return maxX >= low.x && minX <= high.x && maxY >= low.y && minY <= high.y;
		};
		// The mesh's edge on a join line is the end of the world, with no ground past it to mesh.
		const nav::SheetRows rows = nav::sheetRows(lower.sheet());
		const auto			 onJoinLine = [&rows](const std::pair<geometry::Vec2i64, geometry::Vec2i64>& side) {
			return side.first.y == side.second.y && (side.first.y == rows.lowMm || side.first.y == rows.highMm);
		};
		std::vector<std::int32_t>		 pending;
		std::unordered_set<std::int32_t> reached;
		for (const world::WorldPoint seed : seeds) {
			const std::int32_t triangle = detailMesh.locate(nav::sheetMillimeters(seed));
			if (triangle < 0) {
				found.reachesUnmeshed = true;
			} else if (reached.insert(triangle).second) {
				pending.push_back(triangle);
			}
		}
		while (!pending.empty()) {
			const std::int32_t triangle = pending.back();
			pending.pop_back();
			const std::array<geometry::Vec2i64, 3> corners = triangleCorners(detailMesh, triangle, low);
			const gnav::NavTriangle&			   face = detailMesh.triangles()[static_cast<std::size_t>(triangle)];
			const bool							   standable = open(triangle);
			(standable ? found.open : found.blocked).push_back({corners[0], corners[1], corners[2]});
			for (std::size_t edge = 0; edge < 3; ++edge) {
				const std::int32_t across = face.neighbor[edge];
				const auto		   side = std::make_pair(corners[edge], corners[(edge + 1) % 3]);
				if (across < 0) {
					found.reachesUnmeshed = found.reachesUnmeshed || (!onJoinLine(side) && meetsBox({side.first, side.second, side.first}));
					if (standable) {
						found.meshEdges.push_back(side);
					}
				} else if (standable && !open(across)) {
					found.blockedEdges.push_back(side);
				}
				if (across >= 0 && !reached.contains(across) && meetsBox(triangleCorners(detailMesh, across, low))) {
					reached.insert(across);
					pending.push_back(across);
				}
			}
		}
		return found;
	}

	std::vector<std::pair<world::WorldPoint, world::WorldPoint>> NavigationSystem::takeLandedPatchBoxes() {
		std::vector<std::pair<world::WorldPoint, world::WorldPoint>> boxes;
		boxes.reserve(landedPatchBoxes.size());
		for (const nav::SheetBox& box : std::exchange(landedPatchBoxes, {})) {
			const world::WorldPoint low = nav::sheetPoint(world::Sheet::Main, box.low);
			boxes.emplace_back(low, low + glm::dvec2(nav::offsetMeters(box.size)));
		}
		return boxes;
	}

	namespace {
		// The points as one piece in the mesh's millimetres: each the copy nearest the first.
		std::vector<geometry::Vec2i64> millimetersOf(const std::vector<world::WorldPoint>& points, std::int64_t periodMm) {
			std::vector<geometry::Vec2i64> out;
			out.reserve(points.size());
			for (const world::WorldPoint p : points) {
				const geometry::Vec2i64 millimeters = nav::sheetMillimeters(p);
				out.push_back(out.empty() ? millimeters : geometry::lift(millimeters, out.front(), periodMm));
			}
			return out;
		}
	} // namespace

	bool NavigationSystem::isAreaBuildableNow(const std::vector<world::WorldPoint>& polygon) const {
		join();
		return areaOnFaces(detailMesh, millimetersOf(polygon, detailMesh.period()), buildableNowFace);
	}

	bool NavigationSystem::isAreaBuildableOnceCleared(const std::vector<world::WorldPoint>& polygon) const {
		join();
		return areaOnFaces(detailMesh, millimetersOf(polygon, detailMesh.period()), buildableOnceClearedFace);
	}

	bool NavigationSystem::isPointBuildableOnceCleared(world::WorldPoint point) const {
		join();
		return pointOnGround(detailMesh, nav::sheetMillimeters(point), buildableOnceClearedFace);
	}

	bool NavigationSystem::isLineBuildableOnceCleared(const std::vector<world::WorldPoint>& points) const {
		join();
		return lineOnFaces(detailMesh, millimetersOf(points, detailMesh.period()), buildableOnceClearedFace);
	}

	std::optional<world::WorldPoint> NavigationSystem::nearestTerrainWalkablePoint(world::WorldPoint point) const {
		join();
		const AskedAt at = askedAt(point);
		const Anchored	   mesh{detailMesh, at.anchor};
		if (pointOnGround(detailMesh, mesh.millimeters(at.asked), landingFace)) {
			return point;
		}
		return at.answer(point, nearestFaceOnMesh(mesh, at.asked, [this](std::int32_t t) { return landingFace(detailMesh, t); }));
	}

	std::optional<glm::vec2> NavigationSystem::nearestPathableNear(const geometry::Vec2i64& anchor, glm::vec2 asked) const {
		join();
		const Anchored mesh{detailMesh, anchor};
		if (terrainWalkable(mesh, asked)) {
			return asked;
		}
		return nearestFaceOnMesh(mesh, asked,
								 [this](std::int32_t t) { return gnav::terrainTraversable(detailMesh.triangles()[static_cast<std::size_t>(t)]); });
	}

	bool NavigationSystem::connected(world::WorldPoint first, world::WorldPoint second) const {
		join();
		const std::int32_t a = detailMesh.locate(nav::sheetMillimeters(first));
		return a >= 0 && detailMesh.components().sameComponent(a, detailMesh.locate(nav::sheetMillimeters(second)));
	}

	geometry::nav::ComponentLabel NavigationSystem::componentAt(world::WorldPoint point) const {
		join();
		return detailMesh.components().label(detailMesh.locate(nav::sheetMillimeters(point)));
	}

	std::uint64_t NavigationSystem::connectivityEpoch() const {
		join();
		return detailMesh.components().epoch();
	}

	std::optional<glm::vec2> NavigationSystem::nearestPathableNear(const geometry::Vec2i64& anchor, glm::vec2 asked, float agentRadiusMeters) const {
		join();
		const Anchored mesh{detailMesh, anchor};
		if (mesh.locate(asked) < 0) {
			return std::nullopt;
		}
		return nearestStandable(mesh, asked, agentRadiusMeters, bandsIn(mesh, builtBands(builtWallBands, constructionWorld)));
	}

	std::optional<world::WorldPoint> NavigationSystem::nearestPathablePoint(world::WorldPoint point) const {
		const AskedAt at = askedAt(point);
		return at.answer(point, nearestPathableNear(at.anchor, at.asked));
	}

	std::optional<world::WorldPoint> NavigationSystem::nearestPathablePoint(world::WorldPoint point, float agentRadiusMeters) const {
		const AskedAt at = askedAt(point);
		return at.answer(point, nearestPathableNear(at.anchor, at.asked, agentRadiusMeters));
	}

	WorldStandPoints NavigationSystem::standPointsBeside(world::WorldPoint target, world::WorldPoint from, float agentRadiusMeters) const {
		const AskedAt at = askedAt(target);
		const BasicStandPoints<glm::vec2> found = standPointsNear(at.anchor, at.asked, target, at.offsetTo(from), agentRadiusMeters);
		WorldStandPoints stands;
		for (std::size_t index = 0; index < found.size(); ++index) {
			stands.push(*at.answer(target, found[index]));
		}
		return stands;
	}

	std::size_t NavigationSystem::StandAskedHash::operator()(const StandAsked& asked) const noexcept {
		const std::size_t mover = std::hash<float>{}(asked.radiusMeters) ^ (static_cast<std::size_t>(asked.label) * 0x9e3779b97f4a7c15ULL);
		return std::hash<world::WorldPoint>{}(asked.target) ^ (mover * 0xbf58476d1ce4e5b9ULL);
	}

	bool NavigationSystem::hasStandPointOn(geometry::nav::ComponentLabel label, world::WorldPoint target, float agentRadiusMeters) const {
		if (label == geometry::nav::kNoComponent) {
			return false;
		}
		join();
		const StandsReadFrom readFrom{
			.meshEpoch = detailMesh.epoch(),
			.obstacleKeys = obstacleKeysVersion,
			.walls = constructionWorld,
			.wallsVersion = constructionWorld != nullptr ? constructionWorld->version() : 0,
		};
		if (keptStands.readFrom != readFrom) {
			keptStands.readFrom = readFrom;
			keptStands.answers.clear();
		}
		const StandAsked asked{.target = target, .label = label, .radiusMeters = agentRadiusMeters};
		if (const auto kept = keptStands.answers.find(asked); kept != keptStands.answers.end()) {
			return kept->second;
		}
		const geometry::nav::ComponentLabel ground = componentAt(target);
		bool								stands = false;
		if ((ground == geometry::nav::kNoComponent || ground == label) && isOnMesh(target)) {
			const AskedAt	at = askedAt(target);
			const Anchored	mesh{detailMesh, at.anchor};
			const BasicStandPoints<glm::vec2> spots = standPointsNear(at.anchor, at.asked, target, at.asked, agentRadiusMeters, label);
			for (std::size_t index = 0; index < spots.size(); ++index) {
				stands = stands || detailMesh.components().label(mesh.locate(spots[index])) == label;
			}
		}
		keptStands.answers.emplace(asked, stands);
		return stands;
	}

	bool NavigationSystem::discFitsNear(const geometry::Vec2i64& anchor, glm::vec2 asked, float agentRadiusMeters) const {
		join();
		const Anchored mesh{detailMesh, anchor};
		if (!crossableFace(detailMesh, mesh.locate(asked))) {
			return false;
		}
		// pushedClear leaves a point alone only when no band comes within its clearance and margin.
		const std::vector<BuiltBand> near =
			bandsNearIn(mesh, builtBands(builtWallBands, constructionWorld), asked, agentRadiusMeters + kClearMarginMeters);
		return pushedClear(mesh, asked, agentRadiusMeters, near) == std::optional<glm::vec2>(asked);
	}

	bool NavigationSystem::discFitsAt(world::WorldPoint point, float agentRadiusMeters) const {
		const AskedAt at = askedAt(point);
		return discFitsNear(at.anchor, at.asked, agentRadiusMeters);
	}

} // namespace ecs
