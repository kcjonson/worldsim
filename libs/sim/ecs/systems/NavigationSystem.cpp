#include "NavigationSystem.h"
#include "WayLook.h"

#include "DoorSystem.h"
#include "Doorway.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Packaged.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../components/WildAnimal.h"

#include "nav/NavInputBuilder.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallSides.h>

#include <globe/Frame.h>
#include <globe/PathQuery.h>
#include <globe/StructureJoin.h>
#include <nav/globe/NavOutlines.h>
#include <nav/globe/StructureOutlines.h>
#include <polygon/RingEdges.h>
#include <predicates/Predicates.h>

#include <cedar/utils/Log.h>

#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundKeeper.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <queue>
#include <stop_token>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		namespace gnav = geometry::nav;

		using geometry::globe::PatchableMesh;
		using geometry::globe::Place;
		using nav::globe::NavFeed;
		using nav::globe::ObstacleKey;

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

		// The mesh as a search reads it: metres in the frame at the point it was asked about, which is zero there, so
		// the floats keep their precision wherever that is.
		struct Anchored {
			const PatchableMesh&   mesh;
			geometry::globe::Frame frame;

			Anchored(const PatchableMesh& mesh, const world::WorldPoint& asked)
				: mesh(mesh),
				  frame(mesh.globe(), asked.place()) {}

			[[nodiscard]] glm::vec2	   meters(const Place& place) const { return glm::vec2(frame.toMeters(place)); }
			[[nodiscard]] glm::vec2	   meters(const world::WorldPoint& point) const { return meters(point.place()); }
			[[nodiscard]] Place		   place(glm::vec2 meters) const { return frame.toPlace(glm::dvec2(meters)); }
			[[nodiscard]] std::int32_t locate(glm::vec2 meters) const { return mesh.locate(place(meters)); }

			// The asked point itself when the search kept it.
			[[nodiscard]] std::optional<world::WorldPoint> answer(const std::optional<glm::vec2>& found) const {
				return found.has_value() ? std::optional<world::WorldPoint>(place(*found)) : std::nullopt;
			}
		};
		constexpr glm::vec2 kAsked{0.0F, 0.0F};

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

		// Visits the triangles of `mesh` nearest `p` first, from the one holding it (`start`) outward over
		// adjacency, so a search touches only the triangles nearer than its answer. `visit` takes the
		// triangle's id and corners and returns
		// the squared distance the search has settled for so far, and the walk stops once every
		// triangle left is farther. Off the mesh it visits nothing.
		template <typename Visit> void nearestFirst(const Anchored& mesh, glm::vec2 p, std::int32_t start, Visit visit) {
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
			nearestFirst(mesh, meters, mesh.locate(meters), [&](std::int32_t t, const TriangleMeters& tri) {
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

		template <typename FaceOk> bool pointOnFace(const PatchableMesh& mesh, const Place& place, const FaceOk& faceOk) {
			const std::int32_t tri = mesh.locate(place);
			return tri >= 0 && faceOk(mesh.triangles()[static_cast<std::size_t>(tri)]);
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

		// Walkable in truth: a solid wall face blocks, and the span of a door passes unless it is one of `closed`.
		bool truthWalkable(const Anchored& mesh, glm::vec2 meters, const nav::ClosedDoorList& closed) {
			return pointOnFace(mesh.mesh, mesh.place(meters), [&closed](const gnav::NavTriangle& t) { return nav::isCrossed(t, closed); });
		}

		using nav::globe::groundBeneath;
		bool buildableOnceClearedFace(const PatchableMesh& mesh, std::int32_t tri) {
			return gnav::terrainTraversable(groundBeneath(mesh, tri)) && !nav::globe::isInFord(mesh, tri);
		}
		bool landingFace(const PatchableMesh& mesh, std::int32_t tri) {
			return gnav::truthTraversable(groundBeneath(mesh, tri));
		}
		template <typename Face> bool pointOnGround(const PatchableMesh& mesh, const Place& place, const Face& face) {
			const std::int32_t tri = mesh.locate(place);
			return tri >= 0 && face(mesh, tri);
		}

		// --- Built-wall collision-band clearance (recovery-snap side) ----------------
		// The recovery snap must land OUTSIDE the band WallCollisionSystem pushes agents out of,
		// or the two oscillate. These take WallCollisionSystem's band (construction::wallBand: flat
		// at a free end, round at a joined one) with its pathable door-gap spans exempt.

		constexpr float kClearMarginMeters = NavigationSystem::kStandMarginMeters; // so a re-locate isn't borderline
		// How far past the margin a band pushes a disc: more than rounding to a place moves it, so a point a search
		// settled stays outside the margin when it is asked about again.
		constexpr float kSettleMeters = 0.002F;

		struct BuiltBand {
			construction::SegmentId				 segment = construction::kInvalidSegment;
			// Its ends in a search's frame once read into it (bandsIn); as resolved, in the frame at its first end.
			construction::WallBand				 shape;
			world::WorldPoint					 start;
			world::WorldPoint					 end;
			// Centreline [t0,t1] of its built openings, shared so a band read into a search's frame copies none: those a
			// colonist walks through, and those an arm reaches through, a window's too. A locked door is in neither.
			using Spans = std::shared_ptr<const std::vector<std::pair<float, float>>>;
			Spans doorSpans;
			Spans reachSpans;
			// The door of each of doorSpans.
			std::shared_ptr<const std::vector<construction::OpeningId>> doors;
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

		std::vector<BuiltBand> resolveBuiltBands(const construction::ConstructionWorld* cw, const nav::ClosedDoorList& locked) {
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
					.segment		  = seg.id,
					.shape			  = *wallBand,
					.start			  = first->point,
					.end			  = second->point,
					.doorSpans		  = nullptr,
					.reachSpans		  = nullptr,
					.doors			  = nullptr,
				};
				std::vector<std::pair<float, float>> doors;
				std::vector<cons::OpeningId>		 doorIds;
				std::vector<std::pair<float, float>> reach;

				const float dx			= (band.shape.end.x - band.shape.start.x) * kMmPerM;
				const float dy			= (band.shape.end.y - band.shape.start.y) * kMmPerM;
				const float segLengthMm = std::sqrt(dx * dx + dy * dy);
				if (segLengthMm > 0.0F) {
					for (const cons::Opening& op : cw->openings()) {
						if (op.segment != seg.id || op.state != cons::FoundationState::Built) {
							continue;
						}
						const auto* type = registry.getOpeningType(op.type);
						if (type == nullptr) {
							continue;
						}
						const float					  halfExtent = (static_cast<float>(type->widthMm) * 0.5F) / segLengthMm;
						const std::pair<float, float> span{std::clamp(op.t - halfExtent, 0.0F, 1.0F), std::clamp(op.t + halfExtent, 0.0F, 1.0F)};
						const bool isWayThrough = type->pathable && !nav::holds(locked, op.id);
						if (isWayThrough) {
							doors.push_back(span);
							doorIds.push_back(op.id);
						}
						if (isWayThrough || (type->transparentToSight && !type->pathable)) {
							reach.push_back(span);
						}
					}
				}
				const auto shared = [](std::vector<std::pair<float, float>>& spans) {
					return spans.empty() ? nullptr : std::make_shared<const std::vector<std::pair<float, float>>>(std::move(spans));
				};
				band.doorSpans	= shared(doors);
				band.reachSpans = shared(reach);
				if (!doorIds.empty()) {
					band.doors = std::make_shared<const std::vector<cons::OpeningId>>(std::move(doorIds));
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

		bool crossableFace(const PatchableMesh& mesh, std::int32_t t) {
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

		constexpr float kRingMeters			 = 0.5F;
		constexpr float kSettledWithinMeters = 0.05F;

		// Nearest point to `meters` within sqrt(limitDistanceSquared) where a disc of `r` stands clear (pushedClear) and
		// `accept` takes: per crossable face `faceOk` passes, `meters` itself when it lies there, else its nearest point
		// nudged into the face, and the face's centroid, each pushed clear. Where `mayGo` refuses one of them, the nearest
		// it takes can be anywhere in the face: points kRingMeters apart on rings round `meters` are tried, and the best
		// point is then settled to kSettledWithinMeters.
		template <typename FaceOk, typename Accept>
		std::optional<glm::vec2> nearestStandableWhere(const Anchored& mesh, glm::vec2 meters, float r, const std::vector<BuiltBand>& bands,
													   float limitDistanceSquared, FaceOk faceOk, Accept accept,
													   const std::function<bool(glm::vec2)>& mayGo = {}) {
			std::optional<glm::vec2> best;
			float					 bestD2			  = 0.0F;
			bool					 isRefused		  = false; // by mayGo, in the face at hand
			bool					 isAnywhereRefused = false;
			const auto				 settled = [&] { return best.has_value() ? bestD2 : limitDistanceSquared; };
			const auto consider = [&](std::optional<glm::vec2> p) {
				const std::optional<glm::vec2> clear = p.has_value() ? pushedClear(mesh, *p, r, bands) : std::nullopt;
				const bool isNearer = clear.has_value() && (best.has_value() ? dist2(meters, *clear) < bestD2 : dist2(meters, *clear) <= limitDistanceSquared);
				if (!isNearer || !accept(*clear)) {
					return;
				}
				if (mayGo != nullptr && !mayGo(*clear)) {
					isRefused = true;
					return;
				}
				best   = clear;
				bestD2 = dist2(meters, *clear);
			};
			const auto considerRings = [&](const TriangleMeters& tri, glm::vec2 centroid, float nearestMeters) {
				// The face lies in a circle round its centroid, and so in that circle's angle as seen from `meters`.
				const float		across	 = std::sqrt(std::max({dist2(centroid, tri.a), dist2(centroid, tri.b), dist2(centroid, tri.c)}));
				const glm::vec2 toMiddle = centroid - meters;
				const float		farthest = glm::length(toMiddle) + across;
				const float		half	 = glm::length(toMiddle) > across ? std::asin(across / glm::length(toMiddle)) : std::numbers::pi_v<float>;
				const float		first	 = std::atan2(toMiddle.y, toMiddle.x) - half;
				for (float ring = nearestMeters + kRingMeters * 0.5F; ring < farthest && ring * ring < settled(); ring += kRingMeters) {
					for (float turned = 0.0F; turned <= 2.0F * half; turned += kRingMeters / ring) {
						const glm::vec2 point = meters + glm::vec2{std::cos(first + turned), std::sin(first + turned)} * ring;
						if (triangleDist2(point, tri) == 0.0F && mayGo(point)) {
							consider(point);
						}
					}
				}
			};
			const std::int32_t start = mesh.locate(meters);
			nearestFirst(mesh, meters, start, [&](std::int32_t t, const TriangleMeters& tri) {
				if (crossableFace(mesh.mesh, t) && faceOk(t)) {
					isRefused = false;
					const glm::vec2 centroid = (tri.a + tri.b + tri.c) / 3.0F;
					const glm::vec2 nearest = start == t ? meters : closestPointOnTriangle(meters, tri.a, tri.b, tri.c).point;
					consider(start == t ? std::optional<glm::vec2>(meters) : intoFace(mesh, t, nearest, centroid));
					if (!best.has_value() || bestD2 > 0.0F) { // nothing is nearer than where it was asked
						consider(intoFace(mesh, t, centroid, centroid));
					}
					if (isRefused) {
						isAnywhereRefused = true;
						considerRings(tri, centroid, glm::distance(meters, nearest));
					}
				}
				return settled();
			});
			for (float step = kRingMeters * 0.5F; isAnywhereRefused && best.has_value() && step > kSettledWithinMeters; step *= 0.5F) {
				// A push along a wall can go on winning a hair: that is as good as settled.
				for (float before = std::numeric_limits<float>::infinity(); std::sqrt(bestD2) < before - 0.1F * step;) {
					before			 = std::sqrt(bestD2);
					const float ring = before - step;
					if (ring <= 0.0F) {
						break;
					}
					// Round `meters`, `step` nearer, both ways from the best: as far as a straight edge of what he may go to, at
					// any slant, comes back within that ring.
					const glm::vec2 from   = (*best - meters) / before;
					const float		turns  = (std::sqrt(2.0F * before * step) + kRingMeters) / ring;
					for (float turned = 0.0F; turned <= std::min(turns, std::numbers::pi_v<float>); turned += step / ring) {
						const glm::vec2 along = from * std::cos(turned) * ring;
						const glm::vec2 aside = glm::vec2{-from.y, from.x} * std::sin(turned) * ring;
						consider(meters + along + aside);
						consider(meters + along - aside);
					}
				}
			}
			return best;
		}

		constexpr auto kAnyFace = [](std::int32_t) { return true; };

		std::optional<glm::vec2> nearestStandable(const Anchored& mesh, glm::vec2 meters, float r, const std::vector<BuiltBand>& bands) {
			return nearestStandableWhere(mesh, meters, r, bands, std::numeric_limits<float>::infinity(), kAnyFace, [](glm::vec2) { return true; });
		}

		// How far along the straight line from `a` to `b`, as a share of it, one may go and still be `clearance` short of the solid
		// body of `band` the line runs into: negative when `a` is nearer than that already, none when the line misses the body.
		// The body is within the band's half thickness of the centreline, square across at the edges of its `open` spans and at its
		// free ends, round past its joined ends. It is taken kSolidInsetMeters thin so a line that only touches its face does not count.
		constexpr float kSolidInsetMeters = 1e-4F;
		std::optional<float> shareClearOf(const BuiltBand& band, glm::vec2 a, glm::vec2 b, BuiltBand::Spans BuiltBand::*open, float clearance) {
			std::optional<float> nearest;
			const auto			 meets = [&nearest](float share) { nearest = std::min(share, nearest.value_or(share)); };
			const glm::vec2 along  = band.shape.end - band.shape.start;
			const float     length = std::sqrt(along.x * along.x + along.y * along.y);
			const float     half   = band.shape.halfThicknessMeters - kSolidInsetMeters;
			if (length <= 1e-6F || half <= 0.0F) {
				return std::nullopt;
			}
			const glm::vec2 axis = along / length;
			const glm::vec2 normal{-axis.y, axis.x};
			// The line in the wall's frame: s along the centreline from v0, d across it.
			const float alongA  = glm::dot(a - band.shape.start, axis);
			const float acrossA = glm::dot(a - band.shape.start, normal);
			const float alongB  = glm::dot(b - band.shape.start, axis);
			const float acrossB = glm::dot(b - band.shape.start, normal);
			// The stretches of centreline with no open span, in metres along it.
			std::vector<std::pair<float, float>> spans = band.*open != nullptr ? *(band.*open) : std::vector<std::pair<float, float>>{};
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
				float      clear = 0.0F;
				const auto clip  = [&](float start, float delta, float low, float high) {
					if (std::abs(delta) < 1e-12F) {
						return start >= low && start <= high;
					}
					float atLow  = (low - start) / delta;
					float atHigh = (high - start) / delta;
					if (atLow > atHigh) {
						std::swap(atLow, atHigh);
					}
					if (atLow > enter) {
						enter = atLow;
						clear = atLow - clearance / std::abs(delta);
					}
					leave = std::min(leave, atHigh);
					return enter <= leave;
				};
				if (clip(alongA, alongB - alongA, from, to) && clip(acrossA, acrossB - acrossA, -half, half)) {
					meets(clear);
				}
				// A joined end of the wall is round: its cap is the disc of the half thickness there.
				for (const auto& [cap, atEnd] :
					 {std::pair{band.shape.start, from <= 0.0F && !band.shape.freeStart}, std::pair{band.shape.end, to >= length && !band.shape.freeEnd}}) {
					if (atEnd && dist2(cap, closestOnSegment(cap, a, b)) < half * half) {
						const float     clearOfCap = half + clearance;
						const glm::vec2 line	   = b - a;
						const float     closest	   = glm::dot(cap - a, line) / glm::dot(line, line);
						meets(closest - std::sqrt(std::max(0.0F, clearOfCap * clearOfCap - dist2(cap, a + line * closest))) / glm::length(line));
					}
				}
			}
			return nearest;
		}

		// Whether the straight line from `a` to `b` passes through a built band's solid body (shareClearOf).
		bool lineMeetsBand(glm::vec2 a, glm::vec2 b, const std::vector<BuiltBand>& bands, BuiltBand::Spans BuiltBand::*open) {
			return std::ranges::any_of(bands, [&](const BuiltBand& band) { return shareClearOf(band, a, b, open, 0.0F).has_value(); });
		}

		// The built bands in `mesh`'s frame whose solid part comes within `reachMeters` of what was asked about: all a
		// disc or a straight line kept within reachMeters - r - kClearMarginMeters of it can meet.
		std::vector<BuiltBand> bandsNear(const Anchored& mesh, const std::vector<BuiltBand>& bands, float reachMeters) {
			std::vector<BuiltBand> near;
			for (const BuiltBand& band : bands) {
				const glm::vec2 start = mesh.meters(band.start);
				const glm::vec2 end	  = mesh.meters(band.end);
				const float		within = reachMeters + band.shape.halfThicknessMeters;
				// Also false for ends on the far half of the planet, which are infinitely far.
				if (!(dist2(kAsked, closestOnSegment(kAsked, start, end)) <= within * within)) {
					continue;
				}
				BuiltBand& moved  = near.emplace_back(band);
				moved.shape.start = start;
				moved.shape.end	  = end;
			}
			return near;
		}
		// Wider than any search from where it was asked.
		constexpr float kEveryBandMeters = static_cast<float>(geometry::globe::kStructureReachMeters);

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
											   const std::vector<BuiltBand>& bands, const nav::ClosedDoorList& locked) {
			BasicStandPoints<glm::vec2> stands;
			const glm::vec2 direction = band.shape.end - band.shape.start;
			const float		length	  = std::sqrt(direction.x * direction.x + direction.y * direction.y);
			if (length <= 1e-6F) {
				return stands;
			}
			const glm::vec2 centre = band.shape.closestPoint(target);
			const glm::vec2 normal{-direction.y / length, direction.x / length};
			const float		out = band.shape.halfThicknessMeters + radius + kClearMarginMeters + kSettleMeters;
			for (const float side : {1.0F, -1.0F}) {
				const glm::vec2				   spot	 = centre + normal * (side * out);
				const std::optional<glm::vec2> clear = pushedClear(mesh, spot, radius, bands);
				if (clear.has_value() && dist2(*clear, spot) <= 4.0F * radius * radius && truthWalkable(mesh, *clear, locked)) {
					stands.push(*clear);
				}
			}
			return stands;
		}

		// None once the door is gone.
		std::optional<Doorway> doorwayOf(const construction::ConstructionWorld& cw, construction::OpeningId door) {
			const construction::Opening* opening = cw.getOpening(door);
			return opening != nullptr ? Doorway::of(cw, *opening) : std::nullopt;
		}

		// Whether segment (a, b) and the closed polygon share a point.
		bool segmentMeetsPolygon(const geometry::Vec2i64& a, const geometry::Vec2i64& b, const geometry::RingEdges& polygon) {
			// With `a` outside, `b` inside means the segment crosses an edge, so the edges settle it.
			return polygon.locate(a) != geometry::PointInPolygon::Outside || polygon.touchedBy(a, b);
		}

		// A triangle's corners in a frame's whole millimetres, counter-clockwise by the flat tests as the mesh doesn't hold
		// them: y runs south there. Edge i, from corner i to the next, is the mesh's edge 2 - i.
		std::array<geometry::Vec2i64, 3> triangleCorners(const PatchableMesh& mesh, std::int32_t tri, const geometry::globe::Frame& frame) {
			const gnav::NavTriangle& t = mesh.triangles()[static_cast<std::size_t>(tri)];
			return {
				frame.toMillimeters(mesh.vertices()[t.v[0]]), frame.toMillimeters(mesh.vertices()[t.v[2]]), frame.toMillimeters(mesh.vertices()[t.v[1]])
			};
		}

		// Whether the closed triangle (counter-clockwise by the flat tests) and the closed
		// polygon share a point.
		bool triangleMeetsPolygon(const std::array<geometry::Vec2i64, 3>& corners, const geometry::RingEdges& polygon) {
			for (std::size_t e = 0; e < 3; ++e) {
				if (segmentMeetsPolygon(corners[e], corners[(e + 1) % 3], polygon)) {
					return true;
				}
			}
			// No side of the triangle touches the polygon, so the polygon is wholly inside the triangle
			// or wholly outside it, and one of its points tells which.
			for (std::size_t e = 0; e < 3; ++e) {
				if (geometry::orientation(corners[e], corners[(e + 1) % 3], polygon.corners().front()) == geometry::Orientation::Clockwise) {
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

		// Buildable when a shape lies wholly on the mesh and `face` accepts every triangle it meets, a triangle
		// it only touches included, read exactly from the mesh. The triangles are found by walking out
		// from `first`, one under a point of the shape, so nothing narrower than a sampling pitch can
		// pass between probes. A shape that reaches the mesh's edge is off it, and the walk goes on, since a face
		// refused farther along says more than ground nobody has read. `meetsSegment` and
		// `meetsTriangle` say whether the shape shares a point with a mesh edge or triangle.
		template <typename MeetsSegment, typename MeetsTriangle, typename Face>
		Buildability shapeOnFaces(const PatchableMesh& mesh, const geometry::globe::Frame& frame, std::int32_t first, const MeetsSegment& meetsSegment, const MeetsTriangle& meetsTriangle,
								  const Face& face) {
			if (first < 0) {
				return Buildability::NotMeshed;
			}
			Buildability					 found = Buildability::Buildable;
			std::vector<std::int32_t>		 pending{first};
			std::unordered_set<std::int32_t> reached{first};
			while (!pending.empty()) {
				const std::int32_t tri = pending.back();
				pending.pop_back();
				if (!face(mesh, tri)) {
					return Buildability::Unbuildable;
				}
				const gnav::NavTriangle&			   triangle = mesh.triangles()[static_cast<std::size_t>(tri)];
				const std::array<geometry::Vec2i64, 3> corners	= triangleCorners(mesh, tri, frame);
				for (std::size_t e = 0; e < 3; ++e) {
					const std::int32_t across = triangle.neighbor[2 - e];
					if (across < 0) {
						if (found == Buildability::Buildable && meetsSegment(corners[e], corners[(e + 1) % 3])) {
							found = Buildability::NotMeshed;
						}
					} else if (reached.insert(across).second && meetsTriangle(triangleCorners(mesh, across, frame))) {
						pending.push_back(across);
					}
				}
			}
			return found;
		}

		// Whole-line validity: every point of the open polyline, its vertices and every segment between
		// them, on triangles `face` accepts (shapeOnFaces per segment). One point validates just it;
		// empty is trivially true.
		template <typename Face> bool lineOnFaces(const PatchableMesh& mesh, const std::vector<world::WorldPoint>& points, const Face& face) {
			if (points.empty()) {
				return true;
			}
			if (points.size() == 1) {
				return pointOnGround(mesh, points.front().place(), face);
			}
			const world::Frame	 frame = world::Frame::at(points.front());
			const geometry::Ring pointsMm = frame.millimeters(points);
			for (std::size_t i = 0; i + 1 < pointsMm.size(); ++i) {
				const geometry::Vec2i64 p = pointsMm[i];
				const geometry::Vec2i64 q = pointsMm[i + 1];
				if (p == q) {
					if (!pointOnGround(mesh, points[i].place(), face)) {
						return false;
					}
					continue;
				}
				const auto meetsSegment = [&](const geometry::Vec2i64& a, const geometry::Vec2i64& b) {
					return geometry::intersectSegments(a, b, p, q).relation != geometry::SegmentRelation::Disjoint;
				};
				const auto meetsTriangle = [&](const std::array<geometry::Vec2i64, 3>& corners) { return triangleMeetsSegment(corners, p, q); };
				if (shapeOnFaces(mesh, frame.globe(), mesh.locate(points[i].place()), meetsSegment, meetsTriangle, face) != Buildability::Buildable) {
					return false;
				}
			}
			return true;
		}

		// Whole-footprint validity: the closed polygon, its interior included, on triangles `face`
		// accepts (shapeOnFaces), walked from the first corner that is on the mesh.
		template <typename Face> Buildability areaOnFaces(const PatchableMesh& mesh, const std::vector<world::WorldPoint>& polygon, const Face& face) {
			std::size_t	 corner = 0;
			std::int32_t first = mesh.locate(polygon.front().place());
			while (first < 0 && ++corner < polygon.size()) {
				first = mesh.locate(polygon[corner].place());
			}
			const world::Frame	 frame = world::Frame::at(polygon.front());
			const geometry::RingEdges footprint(frame.millimeters(polygon));
			const auto meetsSegment = [&](const geometry::Vec2i64& a, const geometry::Vec2i64& b) { return segmentMeetsPolygon(a, b, footprint); };
			const auto meetsTriangle = [&](const std::array<geometry::Vec2i64, 3>& corners) { return triangleMeetsPolygon(corners, footprint); };
			const Buildability found = shapeOnFaces(mesh, frame.globe(), first, meetsSegment, meetsTriangle, face);
			return found == Buildability::Buildable && corner > 0 ? Buildability::NotMeshed : found;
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

	NavigationSystem::NavigationSystem()
		: mesh(world::WorldGrid::active().planet()),
		  patchWorker(std::make_unique<Worker>()),
		  routeWorker(std::make_unique<Worker>()) {}

	NavigationSystem::~NavigationSystem() {
		join();
		routeWorker->wait();
	}

	namespace {
		double obstacleReachMeters() {
			// Rounding to places moves a corner a millimetre at most.
			constexpr double kPlaceSlackMeters = 0.002;
			return static_cast<double>(nav::placedObstacleReachMeters(assets::AssetRegistry::Get())) + kPlaceSlackMeters;
		}
	} // namespace

	double NavigationSystem::landingGroundMeters() {
		return nav::globe::reachOfGroundRound(static_cast<double>(kLandingSightMeters)) + obstacleReachMeters();
	}

	void NavigationSystem::setGround(world::globe::GroundKeeper* keeper) {
		settle();
		ground = keeper;
		groundChanges = keeper != nullptr ? keeper->subscribe(world::globe::GroundScope::Simulation) : nullptr;
		feed = nullptr;
		if (keeper != nullptr) {
			feed = std::make_unique<NavFeed>(nav::globe::NavFeedArgs{
				.loader = keeper->loader(),
				.obstaclesNear = [this](const Place& middle, double meters, std::vector<ObstacleKey>& out) { obstaclesNear(middle, meters, out); },
				.outlineOf = [this](const ObstacleKey& key) { return takeOutlineOf(key); },
				.isPlaced = [this](world::globe::ChunkName name) { return isPlaced(name); },
				.obstacleReachMeters = obstacleReachMeters,
			});
			wallsVersion = UINT64_MAX;
		}
		// The movers' holds go to the keeper the feed asks.
		if (world != nullptr) {
			world->chunkHolds().attach(keeper);
		}
	}

	void NavigationSystem::setPlacementData(assets::PlacementExecutor* executor) {
		placement = executor;
		removalCursor = executor != nullptr ? executor->followRemovals() : assets::RemovalCursor{};
	}

	void NavigationSystem::setConstructionWorld(const construction::ConstructionWorld* world) {
		constructionWorld = world;
		wallsVersion	  = UINT64_MAX;
		closedDoors.forgetWorld();
		leavers.clear();
	}

	world::WorldPoint NavigationSystem::stepWithinSight(EntityID mover, world::WorldPoint from, world::WorldPoint to) const {
		join();
		if (feed == nullptr) {
			return from;
		}
		if (world != nullptr && world->hasComponent<WildAnimal>(mover)) {
			return feed->isServed(to.place()) ? to : from;
		}
		const double share = feed->shareOfStep(mover, from.place(), to.place());
		return share >= 1.0 ? to : share <= 0.0 ? from : from + world::offsetExact(from, to) * share;
	}

	// --- What the feed is told -----------------------------------------------------

	void NavigationSystem::trackMovers() {
		if (world == nullptr) {
			return;
		}
		++moverPass;
		for (auto [entity, location, agent] : world->view<Location, AgentRadius>()) {
			(void)agent;
			// Each newly loaded chunk places herds, so animals holding ground of their own would load the world chunk by
			// chunk. They walk only where the others' ground is (stepWithinSight).
			if (world->hasComponent<WildAnimal>(entity)) {
				continue;
			}
			const Memory* memory = world->getComponent<Memory>(entity);
			const float	  sight	 = memory != nullptr ? memory->sightRadius : kDefaultSightRadius;
			const auto [found, isNew] = movers.try_emplace(entity);
			TrackedMover& mover = found->second;
			mover.seen = moverPass;
			if (isNew || mover.sightMeters != sight) {
				mover.sightMeters = sight;
				world->chunkHolds().holdAsMover(entity, location.point, static_cast<float>(feed->holdMeters(sight)));
			}
			feed->move(entity, location.point.place(), sight);
		}
		std::erase_if(movers, [this](const auto& entry) {
			if (entry.second.seen == moverPass) {
				return false;
			}
			feed->remove(entry.first);
			world->chunkHolds().release(entry.first);
			return true;
		});
	}

	bool NavigationSystem::isPlaced(world::ChunkCoordinate chunk) const {
		return ground->isPlaced(chunk, world::globe::GroundScope::Simulation) && placement->getChunkIndex(chunk) != nullptr;
	}

	void NavigationSystem::obstaclesNear(const Place& middle, double meters, std::vector<ObstacleKey>& out) const {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const assets::PlacementExecutor::PlacedHit& hit : placement->placedNear(middle, static_cast<float>(meters))) {
			const assets::AssetDefinition* def = registry.getDefinition(hit.entity->defName);
			if (def != nullptr && def->collisionFor(hit.entity->traits.ageClass).blocks()) {
				out.push_back({hit.point.place(), registry.getDefNameId(hit.entity->defName)});
			}
		}
	}

	namespace {
		constexpr float kSamePlaceMeters = 0.01F;
	}

	const assets::PlacedEntity* NavigationSystem::placedEntityOf(const ObstacleKey& key) const {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const assets::PlacementExecutor::PlacedHit& hit : placement->placedNear(key.place, kSamePlaceMeters)) {
			if (hit.point.place() == key.place && registry.getDefNameId(hit.entity->defName) == key.kind) {
				return hit.entity;
			}
		}
		return nullptr;
	}

	geometry::globe::NavOutline NavigationSystem::takeOutlineOf(const ObstacleKey& key) {
		const assets::PlacedEntity* entity = placedEntityOf(key);
		if (entity == nullptr) {
			assert(false && "asked for something obstaclesNear didn't give");
			return {};
		}
		const assets::CollisionShape& collider =
			assets::AssetRegistry::Get().getDefinition(entity->defName)->collisionFor(entity->traits.ageClass);
		noteSolid(key, *entity, std::span(&collider, 1));
		return nav::placedObstacleNavOutline(key.place, *entity, collider);
	}

	void NavigationSystem::noteSolid(
		const ObstacleKey& key, const assets::PlacedEntity& entity, std::span<const assets::CollisionShape> colliders
	) {
		SolidChange solid{.key = key, .isIn = true, .defName = entity.defName};
		for (const assets::CollisionShape& collider : colliders) {
			if (geometry::Ring outline; nav::placedObstacleOutline(entity, collider, outline)) {
				solid.outlines.push_back(std::move(outline));
			}
		}
		comingSolids.insert_or_assign(key, std::move(solid));
	}

	std::vector<NavigationSystem::SolidChange> NavigationSystem::takeSolidChanges() {
		std::vector<SolidChange> changes;
		if (feed == nullptr) {
			return changes;
		}
		for (const auto& [key, isIn] : feed->takeObstacleChanges()) {
			auto solid = comingSolids.extract(key);
			if (!isIn) {
				changes.push_back({.key = key});
			} else if (!solid.empty()) {
				changes.push_back(std::move(solid.mapped()));
			}
		}
		return changes;
	}

	void NavigationSystem::gatherRemovedObstacles() {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		placement->readRemovals(removalCursor, [&](const assets::PlacementExecutor::RemovedEntity& entry) {
			feed->take({entry.point.place(), registry.getDefNameId(entry.defName)});
		});
	}

	void NavigationSystem::gatherColliderEntities() {
		if (world == nullptr) {
			return;
		}
		const assets::AssetRegistry&		 registry = assets::AssetRegistry::Get();
		const ColliderEntityIndex::Changes changes = colliderEntityIndex.refresh(*world, registry);
		for (const ColliderEntityIndex::Entry& entry : changes.removed) {
			if (const auto keys = colliderKeys.extract(entry.entity)) {
				for (const ObstacleKey& key : keys.mapped()) {
					feed->takeAtOnce(key);
				}
			}
		}
		for (const ColliderEntityIndex::Entry& entry : changes.added) {
			const assets::AssetDefinition* def = registry.getDefinition(entry.placed.defName);
			if (def == nullptr) {
				continue;
			}
			const auto colliders = nav::placedObstacleColliders(*def, entry.placed.traits.ageClass);
			for (const assets::CollisionShape& collider : colliders) {
				geometry::globe::NavOutline outline = nav::placedObstacleNavOutline(entry.point, entry.placed, collider);
				if (outline.ring.empty()) {
					continue;
				}
				const ObstacleKey key{entry.point.place(), nextColliderKind--};
				colliderKeys[entry.entity].push_back(key);
				feed->put({key, std::move(outline)});
			}
			if (const auto keys = colliderKeys.find(entry.entity); keys != colliderKeys.end()) {
				noteSolid(keys->second.front(), entry.placed, colliders);
			}
		}
	}

	void NavigationSystem::gatherWalls() {
		const std::uint64_t version = constructionWorld != nullptr ? constructionWorld->version() : 0;
		if (version == wallsVersion) {
			return;
		}
		wallsVersion = version;
		// A structure is known by its place in the list: the feed keeps what is as it was, whichever structure it is in.
		std::size_t count = 0;
		if (constructionWorld != nullptr) {
			for (const construction::StructureGroup& structure : constructionWorld->structures()) {
				std::vector<gnav::NavInputPolygon> polygons;
				std::vector<gnav::DoorPortal>	   portals;
				nav::extractWalls(*constructionWorld, structure, assets::ConstructionRegistry::Get(), polygons, portals);
				nav::appendSeamClosures(*constructionWorld, structure, polygons);
				feed->putStructure(count++, nav::globe::outlinesOf(structure.frame.globe(), polygons, portals));
			}
		}
		for (std::size_t gone = count; gone < structuresInFeed; ++gone) {
			feed->takeStructure(gone);
		}
		structuresInFeed = count;
	}

	void NavigationSystem::gatherChangedWater() {
		for (const world::globe::GroundChange& change : groundChanges->take()) {
			if (change.kind == world::globe::GroundChangeKind::Remade) {
				feed->renewWater(change.name);
			}
		}
	}

	// --- Ticks, jobs and the join -------------------------------------------------

	void NavigationSystem::update(float /*deltaTime*/) {
		settle();
		startRouteSlice();
		markStrayedRoutes();
		snapMovers();
		gather({.holdGrounds = routes.holdsGrounds()});
	}

	void NavigationSystem::startRouteSlice() {
		// settle() waited for the mesh's job, which waited for the slice; with no job, the slice may still run.
		routeWorker->wait();
		for (const geometry::globe::PatchReport& report : routeReports) {
			routes.note(report);
		}
		routeReports.clear();
		takeUpDoorSettings();
		if (routes.admit()) {
			routeWorker->start([this] { routes.runSlice(mesh.view()); });
		}
	}

	// --- Doors ---------------------------------------------------------------------

	void NavigationSystem::takeUpDoorSettings() {
		const DoorSystem*			   doors = world != nullptr ? world->tryGetSystem<DoorSystem>() : nullptr;
		const nav::ClosedDoors::Held held = doors != nullptr ? nav::ClosedDoors::Held(doors->heldByThings()) : nav::ClosedDoors::Held{};
		if (!closedDoors.isCurrent(constructionWorld, held)) {
			const nav::ClosedDoors::Changes changes = closedDoors.takeUp(constructionWorld, held);
			bool							isMoved = false;
			bool							isOpened = false;
			for (const nav::RouteMover mover : nav::kRouteMovers) {
				const nav::ClosedDoors::Change& change = changes[static_cast<std::size_t>(mover)];
				if (change.isListNew) {
					routes.dropFor(mover);
				}
				isMoved	 = isMoved || !change.closed.empty() || !change.opened.empty();
				isOpened = isOpened || !change.opened.empty();
			}
			if (isOpened) {
				doorsOpenedEpoch = gnav::nextMeshGeneration();
			}
			if (isMoved) {
				++doorChanges;
				restampForDoors(changes);
			}
		}
		dropLeavers();
		// Whoever is shoved into a locked doorway while another still holds it open.
		const nav::ClosedDoorList& locked = closedDoors.closedTo(nav::RouteMover::Person);
		if (doors == nullptr || locked == nullptr) {
			return;
		}
		for (const std::uint64_t door : *locked) {
			if (const auto state = doors->stateOf(door); state.has_value() && state->isOpen) {
				addLeavers(door, nav::RouteMover::Person);
			}
		}
	}

	void NavigationSystem::restampForDoors(const nav::ClosedDoors::Changes& changes) {
		const auto changeFor = [&changes](nav::RouteMover mover) -> const nav::ClosedDoors::Change& { return changes[static_cast<std::size_t>(mover)]; };

		const nav::ClosedDoors::Change& people = changeFor(nav::RouteMover::Person);
		for (const std::vector<construction::OpeningId>* doors : {&people.closed, &people.opened}) {
			for (const construction::OpeningId door : *doors) {
				if (const std::optional<Doorway> doorway = doorwayOf(*constructionWorld, door)) {
					std::vector<Place> corners;
					std::ranges::transform(doorway->corners, std::back_inserter(corners), [](const world::WorldPoint& corner) { return corner.place(); });
					changedDoorways.push_back(geometry::globe::boxRound(mesh.globe(), corners));
				}
			}
		}
		if (world == nullptr || feed == nullptr) {
			return;
		}

		for (const nav::RouteMover kind : nav::kRouteMovers) {
			for (const construction::OpeningId door : changeFor(kind).closed) {
				addLeavers(door, kind);
			}
		}

		const std::uint64_t current = generation();
		for (auto [entity, path] : world->view<NavPath>()) {
			if (!path.valid) {
				continue;
			}
			switch (closedDoorAhead(entity, changeFor(kindOf(entity)).closed)) {
				case DoorAhead::Closed:
					stopRoute(entity);
					break;
				case DoorAhead::None:
					path.builtNavVersion = path.builtNavVersion == current - 1 ? current : path.builtNavVersion;
					break;
				case DoorAhead::Unknown:
					break; // stale, so he asks again as he walks
			}
		}
	}

	void NavigationSystem::addLeavers(construction::OpeningId door, nav::RouteMover kind) {
		const std::optional<Doorway> doorway = doorwayOf(*constructionWorld, door);
		if (!doorway.has_value()) {
			return;
		}
		for (auto [entity, location, agent] : world->view<Location, AgentRadius>()) {
			if (kindOf(entity) == kind && doorway->holdsPartOf(location.point, static_cast<double>(agent.radiusMeters)) &&
				std::ranges::none_of(leavers, [&](const Leaver& leaver) { return leaver.mover == entity && leaver.door == door; })) {
				leavers.push_back({.mover = entity, .door = door});
			}
		}
	}

	std::optional<world::WorldPoint> NavigationSystem::stepOutOfLockedDoorway(EntityID mover) const {
		const auto leaver = std::ranges::find(leavers, mover, &Leaver::mover);
		if (leaver == leavers.end() || kindOf(mover) != nav::RouteMover::Person || constructionWorld == nullptr) {
			return std::nullopt;
		}
		const std::optional<Doorway> doorway = doorwayOf(*constructionWorld, leaver->door);
		const Location*				 location = world->getComponent<Location>(mover);
		const AgentRadius*			 agent = world->getComponent<AgentRadius>(mover);
		if (!doorway.has_value() || location == nullptr || agent == nullptr ||
			!doorway->holdsPartOf(location->point, static_cast<double>(agent->radiusMeters))) {
			return std::nullopt;
		}
		// Past the margin discFitsAt asks for, so rounding never fails a free place. He stops once he is out, short of it.
		constexpr float kPastTheWall = 2.0F * kStandMarginMeters;
		const auto [nearer, farther] = doorway->placesBeside(location->point, static_cast<double>(agent->radiusMeters), kPastTheWall);
		return !discFitsAt(nearer, agent->radiusMeters) && discFitsAt(farther, agent->radiusMeters) ? farther : nearer;
	}

	void NavigationSystem::dropLeavers() {
		std::vector<Leaver> out;
		std::erase_if(leavers, [this, &out](const Leaver& leaver) {
			if (!nav::holds(closedDoors.closedTo(kindOf(leaver.mover)), leaver.door)) {
				return true;
			}
			const Location*				 location = world->getComponent<Location>(leaver.mover);
			const AgentRadius*			 agent	  = world->getComponent<AgentRadius>(leaver.mover);
			const std::optional<Doorway> doorway  = doorwayOf(*constructionWorld, leaver.door);
			if (location != nullptr && agent != nullptr && doorway.has_value() &&
				doorway->holdsPartOf(location->point, static_cast<double>(agent->radiusMeters))) {
				return false;
			}
			out.push_back(leaver);
			return true;
		});
		for (const Leaver& leaver : out) {
			routes.dropAskedBy(leaver.mover);
			switch (closedDoorAhead(leaver.mover, {leaver.door})) {
				case DoorAhead::Closed:
					stopRoute(leaver.mover);
					break;
				case DoorAhead::Unknown:
					world->getComponent<NavPath>(leaver.mover)->builtNavVersion = kStaleRoute;
					break;
				case DoorAhead::None:
					break;
			}
		}
	}

	NavigationSystem::DoorAhead NavigationSystem::closedDoorAhead(EntityID mover, const std::vector<construction::OpeningId>& closed) const {
		const NavPath* path = world->getComponent<NavPath>(mover);
		if (closed.empty() || path == nullptr || path->done()) {
			return DoorAhead::None;
		}
		const DoorSystem*	  doors	   = world->tryGetSystem<DoorSystem>();
		const Location*		  location = world->getComponent<Location>(mover);
		const MovementTarget* target   = world->getComponent<MovementTarget>(mover);
		if (doors == nullptr || location == nullptr || target == nullptr || !target->active) {
			return DoorAhead::Unknown;
		}
		const world::WorldPoint& corner	  = path->waypoints[path->current];
		const double			 toCorner = world::distanceMeters(location->point, corner);
		for (const DoorSystem::RouteDoor& door : doors->doorsOnRoute(mover)) {
			const bool isPassed =
				door.lastLeg < path->current || (door.lastLeg == path->current && toCorner <= world::distanceMeters(door.leaves, corner));
			const bool isLeaving = std::ranges::any_of(leavers, [mover, &door](const Leaver& leaver) { return leaver.mover == mover && leaver.door == door.door; });
			if (!isPassed && !isLeaving && std::ranges::binary_search(closed, door.door)) {
				return DoorAhead::Closed;
			}
		}
		return DoorAhead::None;
	}

	void NavigationSystem::stopRoute(EntityID mover) {
		world->getComponent<NavPath>(mover)->valid = false;
		if (MovementTarget* target = world->getComponent<MovementTarget>(mover); target != nullptr) {
			target->active = false;
		}
		if (Task* task = world->getComponent<Task>(mover); task != nullptr && task->state == TaskState::Moving) {
			task->navState = NavState::AwaitingRoute;
		}
	}

	nav::RouteMover NavigationSystem::kindOf(EntityID mover) const {
		return world != nullptr && world->hasComponent<WildAnimal>(mover) ? nav::RouteMover::Animal : nav::RouteMover::Person;
	}

	nav::ClosedDoorList NavigationSystem::doorsClosedTo(EntityID mover) const {
		const nav::ClosedDoorList& closed = closedDoors.closedTo(kindOf(mover));
		if (closed == nullptr || std::ranges::find(leavers, mover, &Leaver::mover) == leavers.end()) {
			return closed;
		}
		std::vector<std::uint64_t> others = *closed;
		std::erase_if(others, [this, mover](std::uint64_t door) {
			return std::ranges::any_of(leavers, [mover, door](const Leaver& leaver) { return leaver.mover == mover && leaver.door == door; });
		});
		return others.empty() ? nullptr : std::make_shared<const std::vector<std::uint64_t>>(std::move(others));
	}

	void NavigationSystem::endTick() {
		submit();
	}

	void NavigationSystem::finishPendingBuilds() {
		do {
			settle();
			gather(nav::globe::NavFeedBudget::unlimited());
			settle();
		} while (feed != nullptr && feed->hasWork());
	}

	void NavigationSystem::gather(const nav::globe::NavFeedBudget& budget) {
		if (feed == nullptr) {
			return;
		}
		assert(placement != nullptr && !gathered.has_value());
		trackMovers();
		gatherRemovedObstacles();
		gatherColliderEntities();
		gatherWalls();
		gatherChangedWater();
		gathered = feed->gather(mesh, budget);
		// The feed asks about more than it takes.
		std::erase_if(comingSolids, [this](const auto& solid) { return !feed->isIn(solid.first); });
	}

	void NavigationSystem::submit() {
		if (!gathered.has_value()) {
			return;
		}
		if (gathered->isEmpty()) {
			gathered.reset();
			feed->landed({});
			return;
		}
		running = true;
		// The slice reads the mesh: it ends before the job writes.
		patchWorker->start([this, edits = std::exchange(gathered, std::nullopt)] {
			routeWorker->wait();
			jobReports = {mesh.applyPatch(*edits), mesh.refreshWidths()};
		});
	}

	struct LandedPatches {
		std::vector<gnav::ChangedTriangle>	   changes;
		std::vector<geometry::globe::SpaceBox> ground; // PatchReport::changedGround
	};

	namespace {
		void forgetEnded(std::vector<std::weak_ptr<LandedPatches>>& looks) {
			std::erase_if(looks, [](const std::weak_ptr<LandedPatches>& look) { return look.expired(); });
		}
	} // namespace

	void NavigationSystem::join() const {
		if (!running) {
			return;
		}
		patchWorker->wait();
		running = false;
		const std::uint64_t before = feed->generation();
		feed->landed(jobReports.front());
		// Routes are restamped here, not on the next tick, since a query may join mid-frame and the AI reads them next.
		if (feed->generation() != before) {
			restampRoutes();
		}
		forgetEnded(landedFor);
		for (const std::weak_ptr<LandedPatches>& look : landedFor) {
			const std::shared_ptr<LandedPatches> landed = look.lock();
			for (const geometry::globe::PatchReport& report : jobReports) {
				landed->changes.insert(landed->changes.end(), report.changes.begin(), report.changes.end());
				landed->ground.insert(landed->ground.end(), report.changedGround.begin(), report.changedGround.end());
			}
		}
		std::ranges::move(jobReports, std::back_inserter(routeReports));
	}

	void NavigationSystem::settle() {
		join();
		submit();
		join();
	}

	// The built walls' bands.
	struct BuiltWallBands {
		const construction::ConstructionWorld* world   = nullptr;
		std::uint64_t						   version = 0;
		std::uint64_t						   doors   = 0; // ClosedDoors::revision
		std::vector<BuiltBand>				   bands;
	};

	namespace {
		const std::vector<BuiltBand>& builtBands(std::unique_ptr<BuiltWallBands>& cache, const construction::ConstructionWorld* world,
												 const nav::ClosedDoors& doors) {
			const std::uint64_t version = world != nullptr ? world->version() : 0;
			if (cache == nullptr) {
				cache = std::make_unique<BuiltWallBands>();
			} else if (cache->world == world && cache->version == version && cache->doors == doors.revision()) {
				return cache->bands;
			}
			cache->world   = world;
			cache->version = version;
			cache->doors   = doors.revision();
			cache->bands   = resolveBuiltBands(world, doors.closedTo(nav::RouteMover::Person));
			return cache->bands;
		}
	} // namespace

	void NavigationSystem::restampRoutes() const {
		if (world == nullptr) {
			return;
		}
		const std::uint64_t current = feed->generation() + doorChanges;
		std::vector<Place>	rest;
		for (auto [entity, location, path] : world->view<Location, NavPath>()) {
			if (!path.valid || path.builtNavVersion != current - 1) {
				continue;
			}
			rest.assign(1, location.point.place());
			for (std::size_t next = path.current; next < path.waypoints.size(); ++next) {
				rest.push_back(path.waypoints[next].place());
			}
			const AgentRadius* agent = world->getComponent<AgentRadius>(entity);
			if (feed->staysOpen(rest, agent != nullptr ? agent->radiusMeters : AgentRadius{}.radiusMeters)) {
				path.builtNavVersion = current;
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
		join();
		return feed != nullptr && feed->ringOf({at.place(), assets::AssetRegistry::Get().getDefNameId(entity.defName)}).has_value();
	}

	bool NavigationSystem::placedObstacleInNavMesh(EntityID entity) const {
		join();
		const auto keys = colliderKeys.find(entity);
		return keys != colliderKeys.end() && std::ranges::all_of(keys->second, [this](const ObstacleKey& key) { return feed->ringOf(key).has_value(); });
	}

	bool NavigationSystem::snapHolds(EntityID mover) const {
		return std::binary_search(snapHeld.begin(), snapHeld.end(), mover);
	}

	void NavigationSystem::snapMovers() {
		const std::vector<EntityID> heldBefore = std::move(snapHeld);
		snapHeld.clear();
		if (world == nullptr || mesh.liveTriangleCount() == 0) {
			return;
		}
		// A route is planned over what the mover remembers, so it can run through a wall it hasn't
		// seen: a candidate has to be walkable in truth, its disc clear on all sides, and the walk
		// stops at the first face that blocks in truth for a reason other than detail (a wall, water,
		// unmeshed ground). Nothing past that is a candidate. The disc is sampled out to its rim at
		// the snap step along 8 rays, so a wall band thinner than the radius can't fall between.
		const float step = static_cast<float>(kSnapStepMm) / static_cast<float>(geometry::kMillimetersPerMeter);

		const auto clearFor = [step](const Anchored& around, glm::vec2 p, float radius, const nav::ClosedDoorList& closed) {
			if (!truthWalkable(around, p, closed)) {
				return false;
			}
			const int rings = std::max(1, static_cast<int>(std::ceil(radius / step)));
			for (int k = 0; k < 8; ++k) {
				const float	 angle = 6.2831853F * static_cast<float>(k) / 8.0F;
				const glm::vec2 ray{std::cos(angle), std::sin(angle)};
				for (int r = 1; r <= rings; ++r) {
					if (!truthWalkable(around, p + ray * (radius * static_cast<float>(r) / static_cast<float>(rings)), closed)) {
						return false;
					}
				}
			}
			return true;
		};
		const auto stopsTheWalk = [this](const Anchored& around, glm::vec2 p, const nav::ClosedDoorList& closed) {
			const std::int32_t tri = around.locate(p);
			if (tri < 0) {
				return true;
			}
			const gnav::NavTriangle& t = mesh.triangles()[static_cast<std::size_t>(tri)];
			return !nav::isCrossed(t, closed) && !isDetailTag(t.faceBlocker);
		};

		for (auto [entity, location, agent] : world->view<Location, AgentRadius>()) {
			const std::int32_t tri = mesh.locate(location.point.place());
			if (tri < 0 || !isDetailTag(mesh.triangles()[static_cast<std::size_t>(tri)].faceBlocker)) {
				continue;
			}
			const Anchored			  frame{mesh, location.point};
			const nav::ClosedDoorList closed   = doorsClosedTo(entity);
			const glm::vec2			  standing = kAsked;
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
					heading = world::offset(here, path->waypoints[path->current]);
					if (path->current > 0) {
						heading -= world::offset(here, path->waypoints[path->current - 1]);
					}
				} else if (const Velocity* velocity = world->getComponent<Velocity>(entity); velocity != nullptr) {
					heading = velocity->value;
				}
				const auto reachable = [&](glm::vec2 to) {
					if (glm::dot(to - standing, heading) < 0.0F) {
						return false;
					}
					const int steps = std::max(1, static_cast<int>(std::ceil(std::sqrt(dist2(standing, to)) / step)));
					for (int i = 1; i <= steps; ++i) {
						if (stopsTheWalk(frame, standing + (to - standing) * (static_cast<float>(i) / static_cast<float>(steps)), closed)) {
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
						if (clearFor(frame, spot, radius, closed) && reachable(spot)) {
							setPosition(*world, entity, frame.place(spot));
							routes.dropAskedBy(entity);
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
					if (stopsTheWalk(frame, p, closed)) {
						stopped = true;
					} else if (clearFor(frame, p, radius, closed)) {
						setPosition(*world, entity, frame.place(p));
						routes.dropAskedBy(entity);
						path->current  = next;
						path->toCorner = std::numeric_limits<float>::max();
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
		if (feed == nullptr || count == 0) {
			return out;
		}

		// The landing runs before the first update: bring in walls and its ground, and wait for it. The searches below
		// reach 2 x reachM + ringRadiusMeters + clearanceMeters from the drop, well inside it.
		const auto bringIn = [this] {
			gathered = feed->gather(mesh, nav::globe::NavFeedBudget::unlimited());
			settle();
		};
		settle();
		gatherWalls();
		feed->land(drop.place(), kLandingSightMeters);
		bringIn();

		auto clear = [this, &frame, clearanceMeters](glm::vec2 p) {
			if (!pointOnGround(mesh, frame.point(p).place(), landingFace)) {
				return false;
			}
			for (int k = 0; k < 8; ++k) {
				const float angle = kTwoPi * static_cast<float>(k) / 8.0F;
				if (!pointOnGround(mesh, frame.point(p + glm::vec2{std::cos(angle), std::sin(angle)} * clearanceMeters).place(), landingFace)) {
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
			gatherRemovedObstacles();
			bringIn();
		}
		return out;
	}

	// --- State ---------------------------------------------------------------------

	bool NavigationSystem::hasMesh() const {
		join();
		return mesh.liveTriangleCount() > 0;
	}

	bool NavigationSystem::isBuilding() const {
		join();
		return feed != nullptr && ((gathered.has_value() && !gathered->isEmpty()) || feed->hasWork());
	}

	std::uint64_t NavigationSystem::generation() const {
		join();
		return feed != nullptr ? feed->generation() + doorChanges : 0;
	}

	std::uint64_t NavigationSystem::awaitedGroundEpoch() const {
		join();
		return feed != nullptr ? feed->awaitedGroundEpoch() + doorChanges : 0;
	}

	const PatchableMesh& NavigationSystem::navMesh() const {
		join();
		return mesh;
	}

	// --- Queries -------------------------------------------------------------------

	bool NavigationSystem::inSimArea(world::WorldPoint point) const {
		join();
		return mesh.locate(point.place()) >= 0;
	}

	NavigationSystem::BeliefAtStart NavigationSystem::beliefFrom(world::WorldPoint start, const gnav::BeliefFilter& belief, EntityID mover) const {
		BeliefAtStart his{.belief = belief};
		his.belief.closedOpenings = doorsClosedTo(mover);
		if (const std::int32_t face = his.belief.closedOpenings != nullptr ? mesh.locate(start.place()) : -1;
			face >= 0 && geometry::globe::standingTriangle(mesh.view(), start.place(), his.belief) < 0) {
			const std::int64_t opening = mesh.triangles()[static_cast<std::size_t>(face)].faceOpening;
			if (opening != gnav::kNoOpening && nav::holds(his.belief.closedOpenings, static_cast<construction::OpeningId>(opening))) {
				his.leaves						  = static_cast<construction::OpeningId>(opening);
				std::vector<std::uint64_t> others = *his.belief.closedOpenings;
				std::erase(others, his.leaves);
				his.belief.closedOpenings = std::make_shared<const std::vector<std::uint64_t>>(std::move(others));
			}
		}
		return his;
	}

	nav::RouteTicket NavigationSystem::requestRoute(world::WorldPoint start, std::span<const world::WorldPoint> goals, float agentRadiusMeters,
												   const gnav::BeliefFilter& belief, EntityID mover) {
		join();
		const BeliefAtStart his = beliefFrom(start, belief, mover);
		if (his.leaves != construction::kInvalidOpening && mover != kInvalidEntity && world != nullptr) {
			leavers.push_back({.mover = mover, .door = his.leaves});
		}
		std::vector<Place> goalPlaces;
		goalPlaces.reserve(goals.size());
		for (const world::WorldPoint& goal : goals) {
			goalPlaces.push_back(goal.place());
		}
		return routes.request(
			mesh,
			{.start				= start.place(),
			 .goals				= goalPlaces,
			 .radiusMillimeters = radiusMm(agentRadiusMeters),
			 .belief			= his.belief,
			 .mover				= kindOf(mover),
			 .askedBy			= mover},
			[this](const Place& place) { return feed != nullptr && feed->isComing(place); }
		);
	}

	std::optional<NavigationSystem::RouteAnswer> NavigationSystem::takeRouteAnswer(nav::RouteTicket ticket) {
		std::optional<nav::globe::RouteAnswer> found = routes.take(ticket);
		if (!found.has_value()) {
			return std::nullopt;
		}
		// The doors are as he asked with them, or his ticket would be gone.
		const std::uint64_t connectivity = connectivityEpoch();
		return RouteAnswer{
			.outcome	  = found->outcome,
			.goalIndex	  = found->goalIndex,
			.waypoints	  = {found->waypoints.begin(), found->waypoints.end()},
			.lengthMeters = static_cast<float>(found->lengthMeters),
			.labelEpoch	  = found->epochs.labels == mesh.components().epoch() ? connectivity : found->epochs.labels,
			.patchEpoch	  = found->epochs.patches,
			.restarts	  = found->restarts,
			.expansions	  = found->expansions,
		};
	}

	bool NavigationSystem::routeTicketLive(nav::RouteTicket ticket) const {
		return routes.isLive(ticket);
	}

	bool NavigationSystem::canStartFrom(world::WorldPoint point, const gnav::BeliefFilter& belief, EntityID mover) const {
		join();
		return geometry::globe::standingTriangle(mesh.view(), point.place(), beliefFrom(point, belief, mover).belief) >= 0;
	}

	void NavigationSystem::cancelRoute(nav::RouteTicket ticket) {
		routes.cancel(ticket);
	}

	bool NavigationSystem::isOnMesh(world::WorldPoint point) const {
		join();
		return pointOnFace(mesh, point.place(), moverFace);
	}

	bool NavigationSystem::isValidPosition(world::WorldPoint point) const {
		join();
		return pointOnFace(mesh, point.place(), [](const gnav::NavTriangle& t) { return gnav::terrainTraversable(t); });
	}

	std::optional<NavigationSystem::PlacedObstacle> NavigationSystem::placedObstacleAt(world::WorldPoint point) const {
		const Anchored around{mesh, point};
		const auto	   obstacleOf = [this, &around](gnav::RingId id) {
			const std::vector<Place>& outline = mesh.outline(id).ring;
			glm::vec2				  centre{0.0F, 0.0F};
			for (const Place& corner : outline) {
				centre += around.meters(corner);
			}
			centre /= static_cast<float>(outline.size());
			float extent2 = 0.0F;
			for (const Place& corner : outline) {
				extent2 = std::max(extent2, dist2(centre, around.meters(corner)));
			}
			return PlacedObstacle{id, centre, std::sqrt(extent2)};
		};
		if (const std::optional<gnav::RingId> standing = feed != nullptr ? feed->ringAt(point.place()) : std::nullopt) {
			return obstacleOf(*standing);
		}
		const std::int32_t tri = mesh.locate(point.place());
		if (tri < 0) {
			return std::nullopt;
		}
		std::optional<PlacedObstacle> nearest;
		for (const gnav::RingId id : mesh.cover(tri)) {
			if (id == gnav::kGroundToken || !isDetailTag(mesh.outline(id).provenanceId)) {
				continue;
			}
			const PlacedObstacle obstacle = obstacleOf(id);
			if (!nearest.has_value() || dist2(kAsked, obstacle.centre) < dist2(kAsked, nearest->centre)) {
				nearest = obstacle;
			}
		}
		return nearest;
	}

	BasicStandPoints<glm::vec2> NavigationSystem::standPointsNear(world::WorldPoint targetPoint, glm::vec2 from, float agentRadiusMeters,
																   std::optional<gnav::ComponentLabel> on) const {
		join();
		const Anchored				around{mesh, targetPoint};
		const glm::vec2				target = kAsked;
		BasicStandPoints<glm::vec2> stands;
		if (around.locate(target) < 0) {
			return stands;
		}
		// Walkable in truth on the nav mesh, so in no placed obstacle it holds.
		const nav::ClosedDoorList& locked	 = closedDoors.closedTo(nav::RouteMover::Person);
		const auto				   standable = [&](glm::vec2 p) { return truthWalkable(around, p, locked); };
		const float					  discWidth = 2.0F * agentRadiusMeters;
		const std::vector<BuiltBand>& built		= builtBands(builtWallBands, constructionWorld, closedDoors);
		// The walls a disc standing within `reach` of the target can touch.
		const auto wallsWithin	 = [&](float reach) { return bandsNear(around, built, reach + agentRadiusMeters + kClearMarginMeters); };
		const auto onTargetsSide = [&](glm::vec2 p, const std::vector<BuiltBand>& near) { return !lineMeetsBand(target, p, near, &BuiltBand::doorSpans); };
		const std::optional<PlacedObstacle> collider = placedObstacleAt(targetPoint);
		if (!collider.has_value()) {
			float reach = discWidth;
			if (!standable(target)) {
				const std::vector<BuiltBand> bands = bandsNear(around, built, kEveryBandMeters);
				if (const BuiltBand* band = bandHolding(target, bands)) {
					stands = besideBand(around, *band, target, agentRadiusMeters, bands, locked);
					if (stands.size() == BasicStandPoints<glm::vec2>::kCapacity && dist2(stands[1], from) < dist2(stands[0], from)) {
						std::swap(stands.points[0], stands.points[1]);
					}
					return stands;
				}
				const auto truthFace = [this, &locked](std::int32_t triangle) {
					return nav::isCrossed(mesh.triangles()[static_cast<std::size_t>(triangle)], locked);
				};
				const std::optional<glm::vec2> nearest = nearestFaceOnMesh(around, target, truthFace);
				if (!nearest.has_value()) {
					return stands;
				}
				reach += glm::length(*nearest);
			}
			// Where his disc fits (nearestPathablePoint's clearance), so WallCollisionSystem never holds him short of
			// it: within a disc's width of the target or the ground nearest it, on the target's side of every wall. Only
			// walls that reach that far matter.
			const std::vector<BuiltBand>   near	 = wallsWithin(reach);
			const std::optional<glm::vec2> clear = nearestStandableWhere(
				around, target, agentRadiusMeters, near, reach * reach, kAnyFace, [&](glm::vec2 point) { return standable(point) && onTargetsSide(point, near); }
			);
			if (clear.has_value()) {
				stands.push(*clear);
			}
			return stands;
		}
		// Round the collider at the disc's radius out from it, nearest the colonist first, each pushed clear of what else
		// stands there by no more than a disc's width.
		const float								 clearance = agentRadiusMeters + 0.05F;
		const float								 standOff = collider->extent + clearance;
		constexpr int							 kSpots	  = 32;
		std::array<std::pair<float, glm::vec2>, kSpots> spots;
		for (int k = 0; k < kSpots; ++k) {
			const float		angle = 6.2831853F * static_cast<float>(k) / static_cast<float>(kSpots);
			const glm::vec2 spot  = collider->centre + standOff * glm::vec2{std::cos(angle), std::sin(angle)};
			spots[static_cast<std::size_t>(k)] = {dist2(spot, from), spot};
		}
		std::sort(spots.begin(), spots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		const std::vector<BuiltBand> near = wallsWithin(glm::length(collider->centre) + standOff + discWidth);
		for (const auto& [d2, spot] : spots) {
			const std::optional<glm::vec2> clear = pushedClear(around, spot, agentRadiusMeters, near);
			if (clear.has_value() && dist2(*clear, spot) <= discWidth * discWidth && standable(*clear) && onTargetsSide(*clear, near) &&
				(!on.has_value() || mesh.components().label(around.locate(*clear)) == *on)) {
				stands.push(*clear);
				return stands;
			}
		}
		// The whole circle is past the walls or taken: against one of its sides, so nothing stands between him and it.
		const std::vector<Place>& outline	= mesh.outline(collider->ring).ring;
		const auto				  onOutline = [&](glm::vec2 point) {
			   glm::vec2 nearest = around.meters(outline.front());
			   for (std::size_t corner = 0; corner < outline.size(); ++corner) {
				   const glm::vec2 side = closestOnSegment(point, around.meters(outline[corner]), around.meters(outline[(corner + 1) % outline.size()]));
				   nearest				= dist2(point, side) < dist2(point, nearest) ? side : nearest;
			   }
			   return nearest;
		};
		const float reach	= glm::length(collider->centre) + standOff;
		const auto	against = [&](auto&& accept) {
			 return nearestStandableWhere(around, target, agentRadiusMeters, near, reach * reach, kAnyFace, [&](glm::vec2 point) {
				 return accept(point) && standable(point) && dist2(point, onOutline(point)) <= clearance * clearance && onTargetsSide(point, near) &&
						(!on.has_value() || mesh.components().label(around.locate(point)) == *on);
			 });
		};
		const std::optional<glm::vec2> beside = against([](glm::vec2) { return true; });
		if (!beside.has_value()) {
			return stands;
		}
		stands.push(*beside);
		if (!on.has_value()) {
			// It may part the room for a body his width, so one on its far side too.
			const glm::vec2				   outward = *beside - onOutline(*beside);
			const std::optional<glm::vec2> across  = against([&](glm::vec2 point) { return glm::dot(point - target, outward) < 0.0F; });
			if (across.has_value()) {
				stands.push(*across);
				if (dist2(*across, from) < dist2(*beside, from)) {
					std::swap(stands.points[0], stands.points[1]);
				}
			}
		}
		return stands;
	}

	void NavigationSystem::appendRingsOf(EntityID entity, std::vector<gnav::RingId>& rings) const {
		const auto keys = colliderKeys.find(entity);
		if (keys == colliderKeys.end()) {
			return;
		}
		for (const ObstacleKey& key : keys->second) {
			if (const std::optional<gnav::RingId> ring = feed->ringOf(key)) {
				rings.push_back(*ring);
			}
		}
	}

	std::vector<gnav::RingId> NavigationSystem::packedUpRings() const {
		std::vector<gnav::RingId> rings;
		if (world != nullptr) {
			for (auto [entity, packaged] : world->view<Packaged>()) {
				appendRingsOf(entity, rings);
			}
		}
		return rings;
	}

	nav::globe::GroundNear NavigationSystem::groundNear(const world::Frame& frame, glm::vec2 lowMeters, glm::vec2 highMeters,
														const std::vector<world::WorldPoint>& seeds, const std::vector<EntityID>& openUnder) const {
		join();
		std::vector<gnav::RingId> under = packedUpRings();
		for (const EntityID entity : openUnder) {
			appendRingsOf(entity, under);
		}
		std::vector<Place> seedPlaces;
		seedPlaces.reserve(seeds.size());
		for (const world::WorldPoint& seed : seeds) {
			seedPlaces.push_back(seed.place());
		}
		return nav::globe::groundNear(
			mesh,
			{
				.frame = frame.globe(),
				.lowMeters = glm::dvec2(lowMeters),
				.highMeters = glm::dvec2(highMeters),
				.seeds = seedPlaces,
				.isLeftOut = [&under](gnav::RingId ring) { return std::ranges::find(under, ring) != under.end(); },
				.closedDoors = closedDoors.closedTo(nav::RouteMover::Person),
			}
		);
	}

	namespace {
		// The bands within `reachMeters` (bandsNear) of the walls `belief` knows, with the doors it doesn't know walled up.
		std::vector<BuiltBand> knownBandsNear(const Anchored& around, const std::vector<BuiltBand>& built, float reachMeters, const gnav::BeliefFilter& belief) {
			std::vector<BuiltBand> bands = bandsNear(around, built, reachMeters);
			std::erase_if(bands, [&belief](const BuiltBand& band) {
				return belief.knownSegments != nullptr && !belief.knownSegments->contains(band.segment);
			});
			for (BuiltBand& band : bands) {
				if (belief.knownSegments != nullptr && band.doorSpans != nullptr) {
					std::vector<std::pair<float, float>> known;
					for (std::size_t index = 0; index < band.doors->size(); ++index) {
						if (belief.knownOpenings != nullptr && belief.knownOpenings->contains((*band.doors)[index])) {
							known.push_back((*band.doorSpans)[index]);
						}
					}
					band.doorSpans = std::make_shared<const std::vector<std::pair<float, float>>>(std::move(known));
				}
			}
			return bands;
		}
	} // namespace

	bool NavigationSystem::wallBlocksReach(world::WorldPoint first, world::WorldPoint second) const {
		const Anchored	around{mesh, first};
		const glm::vec2 to = around.meters(second);
		return lineMeetsBand(kAsked, to, bandsNear(around, builtBands(builtWallBands, constructionWorld, closedDoors), glm::length(to)), &BuiltBand::reachSpans);
	}

	bool NavigationSystem::wallBlocksWalking(world::WorldPoint first, world::WorldPoint second, const gnav::BeliefFilter& belief) const {
		const Anchored	around{mesh, first};
		const glm::vec2 to = around.meters(second);
		return lineMeetsBand(
			kAsked, to, knownBandsNear(around, builtBands(builtWallBands, constructionWorld, closedDoors), glm::length(to), belief), &BuiltBand::doorSpans
		);
	}

	bool NavigationSystem::isStraightWayClear(world::WorldPoint first, world::WorldPoint second) const {
		join();
		const auto isClear = [](const PatchableMesh& ground, std::int32_t triangle) {
			return gnav::terrainTraversable(ground.triangles()[static_cast<std::size_t>(triangle)]);
		};
		return lineOnFaces(mesh, {first, second}, isClear) && !wallBlocksWalking(first, second, {});
	}

	std::function<float(world::WorldPoint)> NavigationSystem::clearWalkFrom(world::WorldPoint from, float reachMeters, float agentRadiusMeters,
																			const gnav::BeliefFilter& belief) const {
		const Anchored		   around{mesh, from};
		std::vector<BuiltBand> bands =
			knownBandsNear(around, builtBands(builtWallBands, constructionWorld, closedDoors), reachMeters + agentRadiusMeters, belief);
		return [around, bands = std::move(bands), clearance = agentRadiusMeters + kClearMarginMeters](world::WorldPoint toward) {
			const glm::vec2 to	  = around.meters(toward);
			float			share = 1.0F;
			for (const BuiltBand& band : bands) {
				share = std::min(share, shareClearOf(band, kAsked, to, &BuiltBand::doorSpans, clearance).value_or(share));
			}
			return std::max(share, 0.0F) * glm::length(to);
		};
	}

	std::vector<geometry::globe::SpaceBox> NavigationSystem::takeLandedPatchBoxes() {
		join();
		std::vector<geometry::globe::SpaceBox> boxes = feed != nullptr ? feed->takeLandedBoxes() : std::vector<geometry::globe::SpaceBox>{};
		boxes.insert(boxes.end(), changedDoorways.begin(), changedDoorways.end());
		changedDoorways.clear();
		return boxes;
	}

	bool NavigationSystem::isAreaBuildableNow(const std::vector<world::WorldPoint>& polygon) const {
		join();
		const std::vector<gnav::RingId>			rings = packedUpRings();
		const std::function<bool(gnav::RingId)> isPackedUp = [&rings](gnav::RingId ring) { return std::ranges::find(rings, ring) != rings.end(); };
		// Nothing to clear first: a placed obstacle blocks, as it does a mover.
		const auto isBuildable = [&rings, &isPackedUp](const PatchableMesh& on, std::int32_t triangle) {
			const bool isOpen = rings.empty() ? gnav::terrainTraversable(on.triangles()[static_cast<std::size_t>(triangle)])
											  : gnav::terrainTraversable(nav::globe::groundWithout(on, triangle, isPackedUp));
			return isOpen && !nav::globe::isInFord(on, triangle);
		};
		return polygon.size() < 3 ? lineOnFaces(mesh, polygon, isBuildable) : areaOnFaces(mesh, polygon, isBuildable) == Buildability::Buildable;
	}

	Buildability NavigationSystem::areaOnceCleared(const std::vector<world::WorldPoint>& polygon) const {
		join();
		return areaOnFaces(mesh, polygon, buildableOnceClearedFace);
	}

	Buildability NavigationSystem::pointOnceCleared(world::WorldPoint point) const {
		join();
		const std::int32_t triangle = mesh.locate(point.place());
		if (triangle < 0) {
			return Buildability::NotMeshed;
		}
		return buildableOnceClearedFace(mesh, triangle) ? Buildability::Buildable : Buildability::Unbuildable;
	}

	bool NavigationSystem::isLineBuildableOnceCleared(const std::vector<world::WorldPoint>& points) const {
		join();
		return lineOnFaces(mesh, points, buildableOnceClearedFace);
	}

	std::optional<world::WorldPoint> NavigationSystem::nearestTerrainWalkablePoint(world::WorldPoint point) const {
		join();
		if (pointOnGround(mesh, point.place(), landingFace)) {
			return point;
		}
		const Anchored around{mesh, point};
		return around.answer(nearestFaceOnMesh(around, kAsked, [this](std::int32_t t) { return landingFace(mesh, t); }));
	}

	bool NavigationSystem::connected(world::WorldPoint first, world::WorldPoint second) const {
		join();
		const std::int32_t a = mesh.locate(first.place());
		return a >= 0 && mesh.components().sameComponent(a, mesh.locate(second.place()));
	}

	geometry::nav::ComponentLabel NavigationSystem::componentAt(world::WorldPoint point) const {
		join();
		return mesh.components().label(mesh.locate(point.place()));
	}

	std::uint64_t NavigationSystem::labelsEpoch() const {
		join();
		return mesh.components().epoch();
	}

	std::uint64_t NavigationSystem::connectivityEpoch() const {
		return std::max(labelsEpoch(), doorsOpenedEpoch);
	}

	std::optional<world::WorldPoint> NavigationSystem::nearestPathablePoint(world::WorldPoint point) const {
		if (isValidPosition(point)) {
			return point;
		}
		const Anchored around{mesh, point};
		return around.answer(nearestFaceOnMesh(around, kAsked, [this](std::int32_t t) { return crossableFace(mesh, t); }));
	}

	std::optional<world::WorldPoint> NavigationSystem::nearestPathablePoint(world::WorldPoint point, float agentRadiusMeters) const {
		if (!inSimArea(point)) {
			return std::nullopt;
		}
		const Anchored around{mesh, point};
		return around.answer(
			nearestStandable(around, kAsked, agentRadiusMeters, bandsNear(around, builtBands(builtWallBands, constructionWorld, closedDoors), kEveryBandMeters))
		);
	}

	std::optional<geometry::globe::GroundExtent>
	NavigationSystem::extentWalkedFrom(world::WorldPoint from, float agentRadiusMeters, const gnav::BeliefFilter& belief, EntityID mover) const {
		join();
		geometry::globe::ReachFrom reach(
			mesh.view(), from.place(), from.place(), radiusMm(agentRadiusMeters), beliefFrom(from, belief, mover).belief
		);
		constexpr std::size_t kMostExtentSteps = 2000;
		return reach.extent(kMostExtentSteps);
	}

	bool NavigationSystem::hasWalkTo(world::WorldPoint target, world::WorldPoint from, float agentRadiusMeters, const gnav::BeliefFilter& belief,
									 EntityID mover, std::size_t& steps) const {
		const WorldStandPoints stands = standPointsBeside(target, from, agentRadiusMeters);
		if (stands.empty()) {
			return false;
		}
		geometry::globe::ReachFrom reach(
			mesh.view(), from.place(), target.place(), radiusMm(agentRadiusMeters), beliefFrom(from, belief, mover).belief
		);
		for (std::size_t index = 0; index < stands.size(); ++index) {
			if (reach.reaches(stands[index].place(), steps).value_or(false)) {
				return true;
			}
		}
		return false;
	}

	// Here for what this file alone knows of bands and of standing beside things.
	struct WayLook::Impl {
		using Reach = geometry::globe::ReachFrom;
		using SpaceBox = geometry::globe::SpaceBox;

		// What finding a place's triangle costs beside steps of the walk, and what a spot beside one does.
		static constexpr std::size_t kStepsAPlace = 2;
		static constexpr std::size_t kStepsASpot = 100;

		const NavigationSystem*		   navigation = nullptr;
		world::WorldPoint			   from;
		float						   radius = 0.0F;
		EntityID					   mover = kInvalidEntity;
		std::shared_ptr<LandedPatches> landed;
		std::vector<world::WorldPoint> places;

		// His side, and what it was begun with.
		std::optional<Reach>	reach;
		std::optional<SpaceBox> stepOutGround; // read for where he steps out of what he stands in
		std::uint64_t			doorsRevision = 0;
		nav::ClosedDoorList		closedToHim;

		std::uint64_t						  wallsVersion = 0;
		std::optional<std::vector<BuiltBand>> bands; // near any of the places, so each looks through only these

		std::size_t					   answered = 0; // of places
		std::vector<world::WorldPoint> noWayTo;
		float						   farthestSpot = 0.0F; // in metres, from a place to what it might be stood beside from

		bool							 isBegunAgain = false;
		std::optional<world::WorldPoint> walkedTo; // where he was last found to have a way to, for as long as no ground changes
		std::optional<world::WorldPoint> standAsked;
		// Beside the place being asked about, once there is no way to that itself.
		std::optional<WorldStandPoints> spots;
		std::size_t						nextSpot = 0;

		static void charge(std::size_t& steps, std::size_t taken) { steps -= std::min(steps, taken); }

		[[nodiscard]] std::uint64_t wallsNow() const {
			return navigation->constructionWorld != nullptr ? navigation->constructionWorld->version() : 0;
		}

		[[nodiscard]] const std::vector<BuiltBand>& everyBand() const {
			return builtBands(navigation->builtWallBands, navigation->constructionWorld, navigation->closedDoors);
		}

		// Past the spot it finds, a search reads no more than an obstacle's width on either side of it, or a doorway's.
		[[nodiscard]] std::int64_t readPast(float meters) const {
			constexpr double kDoorwayMeters = 2.0;
			return static_cast<std::int64_t>(std::ceil(
				1000.0 *
				(2.0 * obstacleReachMeters() + (4.0 * static_cast<double>(radius)) + kDoorwayMeters + (2.0 * static_cast<double>(meters)))
			));
		}

		[[nodiscard]] SpaceBox boxRound(std::span<const world::WorldPoint> points) const {
			std::vector<Place> at;
			at.reserve(points.size());
			std::ranges::transform(points, std::back_inserter(at), [](const world::WorldPoint& point) { return point.place(); });
			return geometry::globe::boxRound(navigation->mesh.globe(), at);
		}

		void nextAsked() {
			spots.reset();
			nextSpot = 0;
		}

		void forgetAnswers() {
			answered = 0;
			noWayTo.clear();
			farthestSpot = 0.0F;
			standAsked.reset();
			nextAsked();
		}

		// Forgets what is no longer so.
		void keepUp() {
			navigation->join();
			const LandedPatches news = std::exchange(*landed, {});
			if (!reach.has_value()) {
				return;
			}
			const bool areWallsNew = wallsVersion != wallsNow();
			if (areWallsNew || !news.changes.empty() || !news.ground.empty()) {
				walkedTo.reset();
			}
			const auto isChanged = [&news](const SpaceBox& box) {
				return std::ranges::any_of(news.ground, [&box](const SpaceBox& ground) { return ground.meets(box); });
			};
			// He may have left a locked doorway, and the door has closed behind him with no door's setting changed.
			const nav::ClosedDoorList closed = navigation->doorsClosedTo(mover);
			const bool areHisDoorsNew = closed != closedToHim && (closed == nullptr || closedToHim == nullptr || *closed != *closedToHim);
			const bool isStepOutNew = stepOutGround.has_value() && (areWallsNew || isChanged(*stepOutGround));
			const Reach::Kept kept = reach->patched(news.changes);
			if (doorsRevision != navigation->closedDoors.revision() || areHisDoorsNew || isStepOutNew || kept == Reach::Kept::Nothing) {
				reach.reset();
				isBegunAgain = true;
				return;
			}
			if (areWallsNew) {
				wallsVersion = wallsNow();
				bands.reset();
			}
			const bool arePlacesNew = !places.empty() && !news.ground.empty() && isChanged(boxRound(places).grown(readPast(farthestSpot)));
			if (areWallsNew || kept == Reach::Kept::FromStart || arePlacesNew) {
				forgetAnswers();
				isBegunAgain = true;
			} else if (!news.changes.empty() && answered == places.size()) {
				nextAsked();
				isBegunAgain = true;
			}
		}

		// Whether he stands anywhere.
		bool begin(const gnav::BeliefFilter& belief) {
			forgetAnswers();
			walkedTo.reset();
			bands.reset();
			stepOutGround.reset();
			wallsVersion = wallsNow();
			doorsRevision = navigation->closedDoors.revision();
			closedToHim = navigation->doorsClosedTo(mover);
			// Inside a placed obstacle the ground nearest him is where he steps out, as in moveOrderPoint.
			std::optional<world::WorldPoint> ground = from;
			if (navigation->componentAt(from) == geometry::nav::kNoComponent) {
				ground = navigation->nearestPathablePoint(from, radius);
				if (!ground.has_value()) {
					return false;
				}
				stepOutGround =
					boxRound(std::array{from, *ground}).grown(readPast(static_cast<float>(world::distanceMeters(from, *ground))));
			}
			reach.emplace(
				navigation->mesh.view(),
				ground->place(),
				(places.empty() ? from : places.front()).place(),
				radiusMm(radius),
				navigation->beliefFrom(*ground, belief, mover).belief,
				Reach::Lives::OverPatches
			);
			if (!reach->canStandAtStart()) {
				reach.reset();
			}
			return reach.has_value();
		}

		[[nodiscard]] const std::vector<BuiltBand>& bandsOfPlaces(std::size_t& steps) {
			if (!bands.has_value()) {
				const Anchored around{navigation->mesh, places.front()};
				float		   farthest = 0.0F;
				for (const world::WorldPoint& place : places) {
					farthest = std::max(farthest, glm::length(around.meters(place)));
				}
				bands = bandsNear(around, everyBand(), farthest + (2.0F * (radius + kClearMarginMeters)));
				charge(steps, everyBand().size());
			}
			return *bands;
		}

		// None when the steps are too few to tell: asked again of the same place, it goes on.
		std::optional<bool> isWalkedTo(world::WorldPoint place, std::size_t& steps) {
			if (!spots.has_value()) {
				const std::optional<bool> isReached = reach->reaches(place.place(), steps);
				if (isReached != false) {
					return isReached;
				}
				const bool					  isStand = answered == places.size();
				const std::vector<BuiltBand>& near = isStand ? everyBand() : bandsOfPlaces(steps);
				// Where his disc fits he would stand on the place itself, so only the others are worth a spot beside them.
				const Anchored at{navigation->mesh, place};
				if (pushedClear(at, kAsked, radius, bandsNear(at, near, radius + kClearMarginMeters)) == std::optional<glm::vec2>(kAsked)) {
					return false;
				}
				// The spots look through every wall there is.
				charge(steps, kStepsASpot + everyBand().size());
				spots = navigation->standPointsBeside(place, from, radius);
				const std::optional<world::WorldPoint> spot = spots->empty() ? navigation->nearestPathablePoint(place) : spots->nearest();
				if (!isStand && spot.has_value()) {
					farthestSpot = std::max(farthestSpot, static_cast<float>(world::distanceMeters(place, *spot)));
				}
			}
			for (; nextSpot < spots->size(); ++nextSpot) {
				const std::optional<bool> isReached = reach->reaches((*spots)[nextSpot].place(), steps);
				if (isReached != false) {
					return isReached;
				}
			}
			return false;
		}

		Progress goOn(const gnav::BeliefFilter& belief, world::WorldPoint stand, std::size_t& steps) {
			keepUp();
			if (!reach.has_value() && !begin(belief)) {
				return Progress::NowhereToStand;
			}
			while (answered < places.size()) {
				const std::optional<bool> isWalked = steps > 0 ? isWalkedTo(places[answered], steps) : std::nullopt;
				if (!isWalked.has_value()) {
					return Progress::Looking;
				}
				if (!*isWalked) {
					noWayTo.push_back(places[answered]);
				}
				++answered;
				nextAsked();
				charge(steps, kStepsAPlace);
			}
			// Everything was asked from `from`, so that he walks on changes none of it. It is true of him where he is now for as
			// long as he has a way there from `from`, which is asked of the same walk, last, and in the same state.
			while (stand != from && walkedTo != stand) {
				if (!standAsked.has_value()) {
					standAsked = stand;
				}
				const std::optional<bool> isWalked = steps > 0 ? isWalkedTo(*standAsked, steps) : std::nullopt;
				if (!isWalked.has_value()) {
					return Progress::Looking;
				}
				const bool isWhereHeIs = *standAsked == stand;
				if (*isWalked) {
					walkedTo = standAsked;
				}
				nextAsked();
				standAsked.reset();
				charge(steps, kStepsAPlace);
				if (isWhereHeIs && !*isWalked) {
					return Progress::OnOtherGround;
				}
			}
			return Progress::Done;
		}
	};

	WayLook::WayLook(const NavigationSystem& navigation, world::WorldPoint from, float agentRadiusMeters, EntityID mover)
		: impl(std::make_unique<Impl>()) {
		impl->navigation = &navigation;
		impl->from = from;
		impl->radius = agentRadiusMeters;
		impl->mover = mover;
		impl->landed = std::make_shared<LandedPatches>();
		forgetEnded(navigation.landedFor);
		navigation.landedFor.push_back(impl->landed);
	}

	WayLook::~WayLook() = default;
	WayLook::WayLook(WayLook&& other) noexcept = default;
	WayLook& WayLook::operator=(WayLook&& other) noexcept = default;

	void WayLook::lookFor(std::vector<world::WorldPoint> places) {
		impl->places = std::move(places);
		impl->bands.reset();
		impl->forgetAnswers();
	}

	WayLook::Progress WayLook::goOn(const gnav::BeliefFilter& belief, world::WorldPoint stand, std::size_t& steps) {
		return impl->goOn(belief, stand, steps);
	}

	bool WayLook::takeBegunAgain() {
		return std::exchange(impl->isBegunAgain, false);
	}

	std::span<const world::WorldPoint> WayLook::noWayTo() const {
		return impl->noWayTo;
	}

	std::size_t WayLook::placesAsked() const {
		return impl->answered;
	}

	std::size_t WayLook::stepsFromStart() const {
		return impl->reach.has_value() ? impl->reach->stepsFromStart() : 0;
	}

	std::optional<world::WorldPoint>
	NavigationSystem::moveOrderPoint(world::WorldPoint clicked, world::WorldPoint from, float agentRadiusMeters, const gnav::BeliefFilter& belief,
									 EntityID mover, const std::function<bool(world::WorldPoint)>& mayGo) const {
		const bool isGround = isValidPosition(clicked);
		// Inside a placed obstacle he is on no ground of his own: the ground nearest him is where he steps out.
		std::optional<world::WorldPoint> ground = from;
		if (componentAt(from) == geometry::nav::kNoComponent) {
			ground = nearestPathablePoint(from, agentRadiusMeters);
		}
		if (!ground.has_value()) {
			// His own ground is on its way into the mesh, and what he can walk to isn't known before it is there.
			return isGround ? std::optional<world::WorldPoint>(clicked) : std::nullopt;
		}
		geometry::globe::ReachFrom reach(
			mesh.view(), ground->place(), clicked.place(), radiusMm(agentRadiusMeters), beliefFrom(*ground, belief, mover).belief
		);
		// The label tells of most ground he can't walk to, the far side of a river too, without a walk over the mesh.
		const geometry::nav::ComponentLabel his = componentAt(*ground);
		if (isGround) {
			const WorldStandPoints stands = standPointsBeside(clicked, from, agentRadiusMeters);
			for (std::size_t index = 0; index < stands.size(); ++index) {
				if (componentAt(stands[index]) == his && reach.reaches(stands[index].place())) {
					return clicked;
				}
			}
		}
		const Anchored				 around{mesh, clicked};
		const std::vector<BuiltBand> bands = bandsNear(around, builtBands(builtWallBands, constructionWorld, closedDoors), kEveryBandMeters);
		const auto isWalkedTo = [&](std::int32_t triangle) { return mesh.components().label(triangle) == his && reach.reachesTriangle(triangle); };
		const auto nearestWithin = [&](float meters, const auto& accept) {
			return nearestStandableWhere(
				around, kAsked, agentRadiusMeters, bands, meters * meters, isWalkedTo,
				[&](glm::vec2 point) {
					return accept(point) && isWalkedTo(around.locate(point));
				},
				mayGo == nullptr ? std::function<bool(glm::vec2)>{} : [&](glm::vec2 point) { return mayGo(*around.answer(point)); }
			);
		};
		// No farther off than he is, but past where he steps out of a placed obstacle he stands in.
		const float limit = glm::length(around.meters(*ground)) + (*ground == from ? 0.0F : 2.0F * agentRadiusMeters);
		if (const std::optional<PlacedObstacle> obstacle = isGround ? std::nullopt : placedObstacleAt(clicked)) {
			const float					   beside = glm::length(obstacle->centre) + obstacle->extent + 4.0F * agentRadiusMeters;
			const std::optional<glm::vec2> onItsSide = nearestWithin(std::min(beside, limit), [&bands](glm::vec2 point) {
				return !lineMeetsBand(kAsked, point, bands, &BuiltBand::doorSpans);
			});
			if (onItsSide.has_value()) {
				return around.answer(onItsSide);
			}
		}
		return around.answer(nearestWithin(limit, [](glm::vec2) { return true; }));
	}

	WorldStandPoints NavigationSystem::standPointsBeside(world::WorldPoint target, world::WorldPoint from, float agentRadiusMeters) const {
		const Anchored					  around{mesh, target};
		const BasicStandPoints<glm::vec2> found = standPointsNear(target, around.meters(from), agentRadiusMeters);
		WorldStandPoints				  stands;
		for (std::size_t index = 0; index < found.size(); ++index) {
			stands.push(around.place(found[index]));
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
			.meshEpoch = mesh.epoch(),
			.walls = constructionWorld,
			.wallsVersion = constructionWorld != nullptr ? constructionWorld->version() : 0,
			.closedDoors = closedDoors.revision(),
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
			const Anchored					  around{mesh, target};
			const BasicStandPoints<glm::vec2> spots = standPointsNear(target, kAsked, agentRadiusMeters, label);
			for (std::size_t index = 0; index < spots.size(); ++index) {
				stands = stands || mesh.components().label(around.locate(spots[index])) == label;
			}
		}
		keptStands.answers.emplace(asked, stands);
		return stands;
	}

	bool NavigationSystem::discFitsAt(world::WorldPoint point, float agentRadiusMeters) const {
		join();
		if (!crossableFace(mesh, mesh.locate(point.place()))) {
			return false;
		}
		// pushedClear leaves a point alone only when no band comes within its clearance and margin.
		const Anchored				 around{mesh, point};
		const std::vector<BuiltBand> near = bandsNear(around, builtBands(builtWallBands, constructionWorld, closedDoors), agentRadiusMeters + kClearMarginMeters);
		return pushedClear(around, kAsked, agentRadiusMeters, near) == std::optional<glm::vec2>(kAsked);
	}

} // namespace ecs
