#include "world/rendering/WallView.h"

#include "world/rendering/ColorShades.h"
#include "world/rendering/OpeningDrawing.h"

#include <assets/FaceTone.h>
#include <assets/StrokeBands.h>
#include <boolean/RingBoolean.h>
#include <core/BoxTree.h>
#include <offset/WallPrism.h>
#include <cedar/vector/Tessellator.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>

namespace worldview {

	namespace {

		using geometry::Vec2i64;

		/// A face narrower than this, in metres on the screen, does not show.
		constexpr double kNoWidthMeters = 1.0e-6;

		/// A piece of highlight under this much doubled area, a tenth of a square millimetre, is not drawn: cutting a
		/// band against the cap's triangles leaves such slivers along their edges, and at the finest level a pixel is 39
		/// square millimetres.
		constexpr double kNoAreaSquareMeters = 2.0e-7;

		/// How far up the screen the source of a drawn point was lifted, as a plane over the screen: a point's plan y is
		/// its screen y plus this (section 8.2). Level for a cap, sloped across a face.
		struct LiftPlane {
			double alongX = 0.0;
			double alongY = 0.0;
			double atOrigin = 0.0;

			[[nodiscard]] double at(glm::dvec2 point) const { return alongX * point.x + alongY * point.y + atOrigin; }
			bool				 operator==(const LiftPlane&) const = default;
		};

		LiftPlane levelAt(double liftMeters) {
			return {.alongX = 0.0, .alongY = 0.0, .atOrigin = liftMeters};
		}

		/// The plane along the line from one point of the screen to another, each with its lift.
		LiftPlane planeAlong(glm::dvec2 from, double fromLift, glm::dvec2 to, double toLift) {
			const glm::dvec2 along = to - from;
			const double	 lengthSquared = glm::dot(along, along);
			if (lengthSquared <= 0.0 || fromLift == toLift) {
				return levelAt(fromLift);
			}
			const glm::dvec2 slope = along * ((toLift - fromLift) / lengthSquared);
			return {.alongX = slope.x, .alongY = slope.y, .atOrigin = fromLift - glm::dot(slope, from)};
		}

		/// The plane through a face's points on the screen with their lifts: a face's map from plan to screen is affine,
		/// so three of them fix it. A ring with no area takes the plane along its longest run.
		LiftPlane planeThrough(std::span<const glm::vec2> points, std::span<const double> lifts) {
			if (points.empty()) {
				return {};
			}
			const glm::dvec2 first = points[0];
			std::size_t		 far = 0;
			double			 farthest = 0.0;
			for (std::size_t index = 1; index < points.size(); ++index) {
				const double distance = glm::length(glm::dvec2(points[index]) - first);
				if (distance > farthest) {
					farthest = distance;
					far = index;
				}
			}
			const glm::dvec2 run = glm::dvec2(points[far]) - first;
			std::size_t		 side = 0;
			double			 widest = 0.0;
			for (std::size_t index = 1; index < points.size(); ++index) {
				const glm::dvec2 to = glm::dvec2(points[index]) - first;
				const double	 cross = run.x * to.y - run.y * to.x;
				if (std::abs(cross) > std::abs(widest)) {
					widest = cross;
					side = index;
				}
			}
			if (std::abs(widest) < 1.0e-12) {
				return planeAlong(first, lifts[0], points[far], lifts[far]);
			}
			const glm::dvec2 across = glm::dvec2(points[side]) - first;
			const double	 runLift = lifts[far] - lifts[0];
			const double	 acrossLift = lifts[side] - lifts[0];
			const glm::dvec2 slope{(runLift * across.y - acrossLift * run.y) / widest, (run.x * acrossLift - across.x * runLift) / widest};
			return {.alongX = slope.x, .alongY = slope.y, .atOrigin = lifts[0] - glm::dot(slope, first)};
		}

		/// What a drawn triangle is sorted by (section 8.2): the plane that sets its points back down on the ground, and
		/// for a stroke the edge it runs along, on the screen. A stroke lies half outside what it outlines, so it goes
		/// where its edge does, not where its own triangles fall. A line wall's face (7.5) is cut to the strips by its
		/// plane as any face is, and for the order within a strip (8.4) it stands on its wall's centre line, `from` to
		/// `to` on the ground (`onCentreLine`): the line is held wider than its wall where the wall is thinner than
		/// a pixel, and by its own ground edge the face would stand on the ground of a wall a few millimetres from it.
		struct TriangleSource {
			LiftPlane  plane;
			bool	   alongEdge = false;
			bool	   onCentreLine = false;
			glm::dvec2 from{};
			glm::dvec2 to{};

			bool operator==(const TriangleSource&) const = default;
		};

		/// When a triangle is drawn (section 7.10): always, or only while the door at a notch of the shape shows shut, or
		/// only while it shows open.
		using DoorTag = std::uint32_t;
		constexpr DoorTag kAlways = 0;

		DoorTag tagOf(std::size_t notch, bool open) {
			return static_cast<DoorTag>(notch * 2 + (open ? 2 : 1));
		}
		bool isOpenTag(DoorTag tag) {
			return tag != kAlways && tag % 2 == 0;
		}
		std::size_t notchOf(DoorTag tag) {
			return (tag - 1) / 2;
		}

		/// A step of a region's drawing (section 7.1), for the split at its doors.
		enum class Phase : std::uint8_t {
			Elevation, ///< an opening's, on a face
			Cap,	  ///< one colour and whole, so its triangles may be painted in any order; the faces are before it
			OneColor, ///< one colour at any coverage, so its triangles may be painted in any order
			Openings,
			BlueprintLines, ///< no part of any built door
		};

		/// Triangles with 32-bit indices while a view is put together; chunks make them 16-bit at the end.
		struct WorkMesh {
			std::vector<glm::vec2>		   positions;
			std::vector<cedar::Color> colors;
			std::vector<std::uint32_t>	   indices;

			/// The source of every triangle from `firstIndex` on, up to the next one's.
			struct SourceStart {
				std::size_t	   firstIndex = 0;
				TriangleSource source;
			};
			std::vector<SourceStart> sources;

			/// The part (PaintedPart) every triangle from `firstIndex` on belongs to, up to the next one's.
			struct PartStart {
				std::size_t	  firstIndex = 0;
				std::uint32_t part = 0;
			};
			std::vector<PartStart> parts;

			/// When every triangle from `firstIndex` on is drawn, up to the next one's; those before the first, always.
			struct DoorStart {
				std::size_t firstIndex = 0;
				DoorTag		tag = kAlways;
			};
			std::vector<DoorStart> doors;

			/// The phase every triangle from `firstIndex` on is of, up to the next one's.
			struct PhaseStart {
				std::size_t firstIndex = 0;
				Phase		phase = Phase::OneColor;
			};
			std::vector<PhaseStart> phases;

			void beginPhase(Phase phase) { phases.push_back({.firstIndex = indices.size(), .phase = phase}); }

			/// Every triangle appended from here on is drawn when `tag` says.
			void beginDoor(DoorTag tag) {
				if (tag == (doors.empty() ? kAlways : doors.back().tag)) {
					return;
				}
				if (!doors.empty() && doors.back().firstIndex == indices.size()) {
					doors.back().tag = tag;
					return;
				}
				doors.push_back({.firstIndex = indices.size(), .tag = tag});
			}

			/// Every triangle appended from here on is of `part`.
			void beginPart(std::uint32_t part) { parts.push_back({.firstIndex = indices.size(), .part = part}); }

			/// Every triangle appended from here on lies on `plane`.
			void use(const LiftPlane& plane) { use(TriangleSource{.plane = plane}); }

			/// Every triangle appended from here on is a stroke's, along the edge from `from` to `to`, which lies on `plane`.
			void useEdge(const LiftPlane& plane, glm::dvec2 from, glm::dvec2 to) {
				use(TriangleSource{.plane = plane, .alongEdge = true, .from = from, .to = to});
			}

			void use(const TriangleSource& source) {
				if (!sources.empty() && sources.back().source == source) {
					return;
				}
				if (!sources.empty() && sources.back().firstIndex == indices.size()) {
					sources.back().source = source;
					return;
				}
				sources.push_back({.firstIndex = indices.size(), .source = source});
			}

			std::uint32_t add(glm::vec2 position, cedar::Color color) {
				positions.push_back(position);
				colors.push_back(color);
				return static_cast<std::uint32_t>(positions.size() - 1);
			}

			/// A mesh's triangles, coloured `color` where it has no colours of its own.
			void append(const cedar::TessellatedMesh& mesh, cedar::Color color) {
				const auto base = static_cast<std::uint32_t>(positions.size());
				for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
					add(mesh.vertices[index], mesh.hasColors() ? mesh.colors[index] : color);
				}
				for (const std::uint16_t index : mesh.indices) {
					indices.push_back(base + index);
				}
			}
		};

		glm::dvec2 toDouble(Vec2i64 point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		/// Plan millimetres to metres from the origin, raised `liftMeters` up the screen.
		glm::vec2 onScreen(glm::dvec2 planMm, Vec2i64 origin, double liftMeters) {
			return {
				static_cast<float>((planMm.x - static_cast<double>(origin.x)) * 0.001),
				static_cast<float>((planMm.y - static_cast<double>(origin.y)) * 0.001 - liftMeters),
			};
		}

		cedar::Color toned(cedar::Color color, float tone) {
			return {std::min(color.r * tone, 1.0F), std::min(color.g * tone, 1.0F), std::min(color.b * tone, 1.0F), color.a};
		}

		bool sameColor(const cedar::Color& first, const cedar::Color& second) {
			return first.r == second.r && first.g == second.g && first.b == second.b && first.a == second.a;
		}

		/// Rings filled together by the nonzero rule, as triangles; empty when they fill nothing.
		cedar::TessellatedMesh filled(std::span<const std::vector<glm::vec2>> rings) {
			std::vector<cedar::VectorPath> contours;
			for (const std::vector<glm::vec2>& ring : rings) {
				if (ring.size() >= 3) {
					contours.emplace_back(ring, true);
				}
			}
			cedar::TessellatedMesh mesh;
			if (contours.empty()) {
				return mesh;
			}
			cedar::Tessellator tessellator;
			if (!tessellator.Tessellate(std::span<const cedar::VectorPath>(contours), mesh, cedar::TessellatorOptions{.useNonZeroFillRule = true})) {
				mesh.clear();
			}
			return mesh;
		}

		/// Fills rings together by the nonzero rule.
		void appendFill(std::span<const std::vector<glm::vec2>> rings, cedar::Color color, WorkMesh& out) {
			out.append(filled(rings), color);
		}

		double crossOf(glm::dvec2 first, glm::dvec2 second) {
			return first.x * second.y - first.y * second.x;
		}

		/// A convex polygon cut down to its part inside a triangle, clipped by each side in turn; either may wind
		/// either way. `spare` is working room.
		void clipToTriangle(std::vector<glm::dvec2>& polygon, const std::array<glm::dvec2, 3>& triangle, std::vector<glm::dvec2>& spare) {
			const double turn = crossOf(triangle[1] - triangle[0], triangle[2] - triangle[0]) >= 0.0 ? 1.0 : -1.0;
			for (std::size_t side = 0; side < 3 && polygon.size() >= 3; ++side) {
				const glm::dvec2 from = triangle[side];
				const glm::dvec2 along = (triangle[(side + 1) % 3] - from) * turn;
				spare.clear();
				for (std::size_t index = 0; index < polygon.size(); ++index) {
					const glm::dvec2 current = polygon[index];
					const glm::dvec2 following = polygon[(index + 1) % polygon.size()];
					const double	 currentSide = crossOf(along, current - from);
					const double	 followingSide = crossOf(along, following - from);
					if (currentSide >= 0.0) {
						spare.push_back(current);
					}
					if ((currentSide > 0.0 && followingSide < 0.0) || (currentSide < 0.0 && followingSide > 0.0)) {
						spare.push_back(current + (following - current) * (currentSide / (currentSide - followingSide)));
					}
				}
				std::swap(polygon, spare);
			}
			if (polygon.size() < 3) {
				polygon.clear();
			}
		}

		/// Two convex polygons wound one way that share a side, as one where that is convex too, without the corners it
		/// runs straight through; nothing otherwise.
		std::optional<std::vector<glm::dvec2>> joinedAcrossSide(const std::vector<glm::dvec2>& left, const std::vector<glm::dvec2>& right) {
			constexpr double kSamePointMeters = 1.0e-7;
			const auto		 same = [](glm::dvec2 one, glm::dvec2 other) {
				  return std::abs(one.x - other.x) <= kSamePointMeters && std::abs(one.y - other.y) <= kSamePointMeters;
			};
			for (std::size_t mine = 0; mine < left.size(); ++mine) {
				for (std::size_t other = 0; other < right.size(); ++other) {
					if (!same(left[mine], right[(other + 1) % right.size()]) || !same(left[(mine + 1) % left.size()], right[other])) {
						continue;
					}
					double doubledArea = 0.0;
					for (std::size_t index = 1; index + 1 < left.size(); ++index) {
						doubledArea += crossOf(left[index] - left[0], left[index + 1] - left[0]);
					}
					const double			winding = doubledArea < 0.0 ? -1.0 : 1.0;
					std::vector<glm::dvec2> joined;
					joined.reserve(left.size() + right.size());
					for (std::size_t step = 1; step <= left.size(); ++step) {
						joined.push_back(left[(mine + step) % left.size()]);
					}
					for (std::size_t step = 2; step < right.size(); ++step) {
						joined.push_back(right[(other + step) % right.size()]);
					}
					// Only the shared side's two ends can turn the wrong way, or not at all: the later one first.
					for (const std::size_t end : {left.size() - 1, std::size_t{0}}) {
						const glm::dvec2 before = joined[(end + joined.size() - 1) % joined.size()];
						const glm::dvec2 along = joined[(end + 1) % joined.size()] - before;
						const double	 outside = winding * crossOf(joined[end] - before, along) / std::max(glm::length(along), kSamePointMeters);
						if (outside < -kSamePointMeters) {
							return std::nullopt;
						}
						if (outside <= kSamePointMeters) {
							joined.erase(joined.begin() + static_cast<std::ptrdiff_t>(end));
						}
					}
					return joined.size() < 3 ? std::nullopt : std::optional(std::move(joined));
				}
			}
			return std::nullopt;
		}

		/// Adds a convex polygon to `held`, joined to every one there it can be (joinedAcrossSide).
		void holdJoined(std::vector<std::vector<glm::dvec2>>& held, std::vector<glm::dvec2> part) {
			for (std::size_t other = 0; other < held.size();) {
				if (std::optional<std::vector<glm::dvec2>> joined = joinedAcrossSide(held[other], part)) {
					part = std::move(*joined);
					held.erase(held.begin() + static_cast<std::ptrdiff_t>(other));
					other = 0;
				} else {
					++other;
				}
			}
			held.push_back(std::move(part));
		}

		/// A cap's triangles as drawn, in a tree over their boxes: what a highlight band is clipped against, so each
		/// band meets only the triangles near it and never the whole cap (section 7.3).
		struct CapTriangles {
			std::vector<std::array<glm::dvec2, 3>> triangles;
			geometry::BoxTree					   tree;

			explicit CapTriangles(const cedar::TessellatedMesh& mesh) {
				std::vector<geometry::TreeBox> boxes;
				triangles.reserve(mesh.indices.size() / 3);
				boxes.reserve(mesh.indices.size() / 3);
				for (std::size_t corner = 0; corner + 2 < mesh.indices.size(); corner += 3) {
					std::array<glm::dvec2, 3> triangle{};
					for (std::size_t vertex = 0; vertex < 3; ++vertex) {
						const glm::vec2 point = mesh.vertices[mesh.indices[corner + vertex]];
						triangle[vertex] = {static_cast<double>(point.x), static_cast<double>(point.y)};
					}
					boxes.push_back(boxOf(triangle));
					triangles.push_back(triangle);
				}
				tree = geometry::BoxTree(std::move(boxes));
			}

			static geometry::TreeBox boxOf(std::span<const glm::dvec2> points) {
				geometry::TreeBox box{points.front().x, points.front().y, points.front().x, points.front().y};
				for (const glm::dvec2 point : points) {
					box = {std::min(box.lowX, point.x), std::min(box.lowY, point.y), std::max(box.highX, point.x), std::max(box.highY, point.y)};
				}
				return box;
			}
		};

		/// An edge's outward unit normal: the wall is on its left.
		glm::dvec2 outwardNormal(Vec2i64 from, Vec2i64 to) {
			const glm::dvec2 along = toDouble(to) - toDouble(from);
			const double	 length = glm::length(along);
			if (length <= 0.0) {
				return {0.0, 0.0};
			}
			return {along.y / length, -along.x / length};
		}

		/// Where two lines meet: `point + direction * t`. Nothing for parallel lines.
		std::optional<glm::dvec2> meet(glm::dvec2 firstPoint, glm::dvec2 firstDirection, glm::dvec2 secondPoint, glm::dvec2 secondDirection) {
			const double cross = firstDirection.x * secondDirection.y - firstDirection.y * secondDirection.x;
			if (std::abs(cross) < 1.0e-9) {
				return std::nullopt;
			}
			const glm::dvec2 between = secondPoint - firstPoint;
			const double	 along = (between.x * secondDirection.y - between.y * secondDirection.x) / cross;
			return firstPoint + firstDirection * along;
		}

		std::size_t segmentIndexOf(const construction::WallGraphShape& shape, construction::SegmentId id) {
			const auto found = std::lower_bound(shape.segments.begin(), shape.segments.end(), id);
			return found != shape.segments.end() && *found == id ? static_cast<std::size_t>(found - shape.segments.begin()) : shape.segments.size();
		}

		/// An edge of a cap ring or a visible face on the screen, each end with how far it was lifted there.
		struct SilhouetteSource {
			glm::dvec2 from{};
			glm::dvec2 to{};
			double	   fromLift = 0.0;
			double	   toLift = 0.0;
		};

		double distanceToEdge(glm::dvec2 point, const SilhouetteSource& edge) {
			const glm::dvec2 along = edge.to - edge.from;
			const double	 lengthSquared = glm::dot(along, along);
			const double	 fraction = lengthSquared > 0.0 ? std::clamp(glm::dot(point - edge.from, along) / lengthSquared, 0.0, 1.0) : 0.0;
			return glm::length(point - (edge.from + along * fraction));
		}

		/// The source edges of a region's silhouette in a tree over their boxes, so each edge of the silhouette finds
		/// the one it lies on without walking them all.
		class SilhouetteSources {
		  public:
			explicit SilhouetteSources(const std::vector<SilhouetteSource>& edges)
				: edges(edges) {
				std::vector<geometry::TreeBox> boxes;
				boxes.reserve(edges.size());
				for (const SilhouetteSource& edge : edges) {
					boxes.push_back({
						std::min(edge.from.x, edge.to.x) - kCollinearMeters,
						std::min(edge.from.y, edge.to.y) - kCollinearMeters,
						std::max(edge.from.x, edge.to.x) + kCollinearMeters,
						std::max(edge.from.y, edge.to.y) + kCollinearMeters,
					});
				}
				tree = geometry::BoxTree(std::move(boxes));
			}

			/// The lift plane of the silhouette edge from `from` to `to`: that of the source edge both its ends lie on,
			/// the nearest of several. The union the silhouette comes from is cut from these edges, rounded to the
			/// millimetre, so one is within kCollinearMeters of each end. No one edge holds both ends of the silhouette
			/// up a wall's end seen edge on, a line on the screen from the ground to the cap: each end then takes its
			/// own lift (liftAt), and the plane runs between them.
			[[nodiscard]] LiftPlane planeOf(glm::dvec2 from, glm::dvec2 to, double liftMeters) const {
				const glm::dvec2		middle = (from + to) * 0.5;
				const SilhouetteSource* best = nullptr;
				double					nearest = kCollinearMeters;
				tree.each({middle.x, middle.y, middle.x, middle.y}, [&](std::size_t index) {
					const double distance = std::max(distanceToEdge(from, edges[index]), distanceToEdge(to, edges[index]));
					if (distance <= nearest && (best == nullptr || distance < nearest)) {
						nearest = distance;
						best = &edges[index];
					}
				});
				if (best != nullptr) {
					return planeAlong(best->from, best->fromLift, best->to, best->toLift);
				}
				return planeAlong(from, liftAt(from, to - from, liftMeters), to, liftAt(to, to - from, liftMeters));
			}

		  private:
			/// Section 8.2: a silhouette edge lies on its source edge within 2 mm, and a little for the floats.
			static constexpr double kCollinearMeters = 0.0021;

			/// How far the source under a silhouette point was lifted: on the source edge it lies on, one running the way
			/// the silhouette does (`direction`) before any other, the nearest of those; `liftMeters` with none.
			[[nodiscard]] double liftAt(glm::dvec2 point, glm::dvec2 direction, double liftMeters) const {
				static constexpr double kParallelSine = 0.01;
				double			 lift = liftMeters;
				double			 nearest = std::numeric_limits<double>::infinity();
				tree.each({point.x, point.y, point.x, point.y}, [&](std::size_t index) {
					const SilhouetteSource& edge = edges[index];
					const glm::dvec2		along = edge.to - edge.from;
					const double			lengthSquared = glm::dot(along, along);
					const double			fraction = lengthSquared > 0.0 ? std::clamp(glm::dot(point - edge.from, along) / lengthSquared, 0.0, 1.0) : 0.0;
					const double			distance = glm::length(point - (edge.from + along * fraction));
					if (distance > kCollinearMeters) {
						return;
					}
					const double cross = std::abs(along.x * direction.y - along.y * direction.x);
					const bool	 parallel = cross <= kParallelSine * std::sqrt(lengthSquared * glm::dot(direction, direction));
					const double rank = distance + (parallel ? 0.0 : kCollinearMeters);
					if (rank < nearest) {
						nearest = rank;
						lift = edge.fromLift + (edge.toLift - edge.fromLift) * fraction;
					}
				});
				return lift;
			}

			const std::vector<SilhouetteSource>& edges;
			geometry::BoxTree					 tree;
		};

		/// Section 7.5: how each of a graph's walls is drawn at the build's level.
		struct WallForms {
			std::vector<std::uint16_t> heightSteps; // per segment; 0 for a wall with nothing standing yet
			std::vector<char>		   line;		// per segment: standing, and too narrow on screen to stand as a prism
			std::vector<std::size_t>   region;		// per segment: its region in the build
			std::vector<char>		   wireframe;	// per segment: a blueprint under its full height (section 7.8)
			/// Each end of each segment by its point, sorted: the walls that meet at a point are one run.
			struct End {
				Vec2i64		point;
				std::size_t segment = 0;
			};
			std::vector<End> ends;

			[[nodiscard]] std::vector<std::size_t> meetingAt(Vec2i64 point) const {
				const auto before = [](const End& end, Vec2i64 other) {
					return end.point.x != other.x ? end.point.x < other.x : end.point.y < other.y;
				};
				std::vector<std::size_t> segments;
				for (auto end = std::lower_bound(ends.begin(), ends.end(), point, before); end != ends.end() && end->point == point;
					 ++end) {
					segments.push_back(end->segment);
				}
				return segments;
			}
		};

		/// A line wall's width in millimetres: its wall's, and the line minimum at the least, in whole millimetres at
		/// the level's density as the other held widths are.
		double lineWidthMm(const WallBuild& build, std::size_t segment) {
			const double least =
				std::ceil(static_cast<double>(build.config.outlineMinimumPixels) * 1000.0 / static_cast<double>(build.pixelsPerMeter));
			return std::max(2.0 * static_cast<double>(build.shape.geometrySegments[segment].halfThicknessMm), least);
		}

		/// Section 7.5: whether a wall is too narrow at the build's level to stand as a prism, two faces and a cap at
		/// their least widths. Decided on whole millimetres against the pixel keys, so a wall exactly a prism's least
		/// width stands whatever the density's bits.
		bool tooNarrowToStand(const WallBuild& build, std::size_t segment) {
			const double prismPixels =
				2.0 * static_cast<double>(build.config.walls.faceMinimumPixels) + static_cast<double>(build.config.walls.capMinimumPixels);
			const double widthMm = 2.0 * static_cast<double>(build.shape.geometrySegments[segment].halfThicknessMm);
			return widthMm * static_cast<double>(build.pixelsPerMeter) < prismPixels * 1000.0;
		}

		WallForms wallForms(const WallBuild& build) {
			const construction::WallGraphShape& shape = build.shape;
			WallForms							forms;
			forms.heightSteps.assign(shape.segments.size(), 0);
			forms.line.assign(shape.segments.size(), 0);
			forms.region.assign(shape.segments.size(), build.regions.size());
			forms.wireframe.assign(shape.segments.size(), 0);
			for (std::size_t regionIndex = 0; regionIndex < build.regions.size(); ++regionIndex) {
				const construction::WallRegion& region = build.regions[regionIndex];
				for (const std::size_t member : region.members) {
					forms.region[member] = regionIndex;
					forms.heightSteps[member] = region.heightSteps;
					forms.line[member] = region.heightSteps > 0 && tooNarrowToStand(build, member) ? 1 : 0;
					forms.wireframe[member] = region.blueprint && !region.takenDown && region.heightSteps < build.fullHeightSteps ? 1 : 0;
				}
			}
			forms.ends.reserve(shape.segments.size() * 2);
			for (std::size_t segment = 0; segment < shape.segments.size(); ++segment) {
				forms.ends.push_back({shape.geometrySegments[segment].a, segment});
				forms.ends.push_back({shape.geometrySegments[segment].b, segment});
			}
			std::sort(forms.ends.begin(), forms.ends.end(), [](const WallForms::End& first, const WallForms::End& second) {
				if (first.point.x != second.point.x) {
					return first.point.x < second.point.x;
				}
				return first.point.y != second.point.y ? first.point.y < second.point.y : first.segment < second.segment;
			});
			return forms;
		}

		/// Section 5.1: the wall a junction is drawn with, of the walls `meeting` there. A wall stands when it is built
		/// and not a line. Where two or more stand, the junction is the tallest's of those, whatever a line's height
		/// there, so their caps reach its corner. Otherwise it is the tallest wall's, a line's before a standing wall's
		/// as tall, so a line runs through a junction one standing wall ends at. Ties go to the lowest index.
		std::size_t junctionOwner(std::span<const std::size_t> meeting, const WallForms& forms) {
			static constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
			std::size_t					 standing = kNone;
			std::size_t					 line = kNone;
			std::size_t					 lowest = kNone;
			std::size_t					 standingCount = 0;
			const auto					 before = [&](std::size_t segment, std::size_t held) {
				  return held == kNone || forms.heightSteps[segment] > forms.heightSteps[held] ||
						 (forms.heightSteps[segment] == forms.heightSteps[held] && segment < held);
			};
			for (const std::size_t segment : meeting) {
				lowest = std::min(lowest, segment);
				if (forms.line[segment] != 0) {
					line = before(segment, line) ? segment : line;
				} else if (forms.heightSteps[segment] > 0) {
					standing = before(segment, standing) ? segment : standing;
					++standingCount;
				}
			}
			if (standing == kNone) {
				return line == kNone ? lowest : line;
			}
			return line == kNone || standingCount >= 2 || forms.heightSteps[standing] > forms.heightSteps[line] ? standing : line;
		}

		/// Section 7.8: the forms a graph's wireframes are drawn from. Each wireframe wall is as it will stand when it
		/// is built, at its full height and a line where it is too narrow for a prism; every other wall is as it stands.
		WallForms finishedForms(const WallBuild& build, const WallForms& forms) {
			WallForms finished = forms;
			for (std::size_t segment = 0; segment < forms.wireframe.size(); ++segment) {
				if (forms.wireframe[segment] != 0) {
					finished.heightSteps[segment] = build.fullHeightSteps;
					finished.line[segment] = tooNarrowToStand(build, segment) ? 1 : 0;
				}
			}
			return finished;
		}

		/// Section 7.8: the wall a junction is drawn with in the wireframes. One the standing drawing gives to a wall
		/// that is no wireframe stays that wall's, so no wireframe runs round a corner a standing wall fills; any other
		/// goes as it will once the wireframe walls there are built.
		std::size_t wireframeJunctionOwner(std::span<const std::size_t> meeting, const WallForms& forms, const WallForms& finished) {
			const std::size_t standing = junctionOwner(meeting, forms);
			return forms.wireframe[standing] != 0 ? junctionOwner(meeting, finished) : standing;
		}

		/// Section 5.7: `owner`, or the wall that draws fill `fill` in its place. A line is drawn along its own centre
		/// line and no wider, so it draws a fill only from a free end at the seam: where `owner` is a line in `forms`
		/// with no such end, the fill goes to the first wall `allowed` passes that has one.
		template <typename Allowed>
		std::size_t fillOwnerThatDraws(const construction::WallGraphShape& shape, std::size_t fill, std::size_t owner, const WallForms& forms, Allowed allowed) {
			if (forms.line[owner] == 0) {
				return owner;
			}
			std::size_t drawing = owner;
			for (const construction::WallSeamEnd& end : shape.seamEnds) {
				if (end.fill != fill) {
					continue;
				}
				if (end.segment == owner) {
					return owner;
				}
				if (drawing == owner && allowed(end.segment)) {
					drawing = end.segment;
				}
			}
			return drawing;
		}

		/// Section 5.7: the wall a fill is drawn with, of the walls it joins: the lowest of them, so the ground between
		/// two walls is wall no higher than both stand and is no wall until both have something standing. Of walls as
		/// tall, one that stands before a line, then the lowest index.
		std::size_t fillOwner(const construction::WallGraphShape& shape, std::size_t fill, const WallForms& forms) {
			const std::vector<std::size_t>& joined = shape.fills[fill].segments;
			std::size_t						owner = joined.front();
			for (const std::size_t segment : joined) {
				const bool lower = forms.heightSteps[segment] < forms.heightSteps[owner];
				const bool asTall = forms.heightSteps[segment] == forms.heightSteps[owner];
				const bool standsFirst = forms.line[segment] == 0 && forms.line[owner] != 0;
				if (lower || (asTall && (standsFirst || (forms.line[segment] == forms.line[owner] && segment < owner)))) {
					owner = segment;
				}
			}
			return fillOwnerThatDraws(shape, fill, owner, forms, [](std::size_t) { return true; });
		}

		/// Section 7.8: the wall a fill is drawn with in the wireframes. One the standing drawing gives to a wall that is
		/// no wireframe stays that wall's. Any other goes to a wireframe wall it joins, one that will stand before one
		/// that will be a line, so the wireframe runs round the fill and closes on the wall across the seam.
		std::size_t wireframeFillOwner(const construction::WallGraphShape& shape, std::size_t fill, const WallForms& forms, const WallForms& finished) {
			std::size_t owner = fillOwner(shape, fill, forms);
			if (forms.wireframe[owner] == 0) {
				return owner;
			}
			for (const std::size_t segment : shape.fills[fill].segments) {
				if (forms.wireframe[segment] != 0 &&
					(finished.line[segment] < finished.line[owner] || (finished.line[segment] == finished.line[owner] && segment < owner))) {
					owner = segment;
				}
			}
			return fillOwnerThatDraws(shape, fill, owner, finished, [&](std::size_t segment) { return forms.wireframe[segment] != 0; });
		}

		/// Section 7.5: what a seam closure does to the ends of the walls drawn as lines. `reachTo` is the point a
		/// wall's line runs on to from its end, per segment and end (a, b), in plan millimetres: across the seam where
		/// the line's own wall is the fill's, none otherwise. `againstSteps` is the height of the tallest wall across
		/// the seam from an end, which shows its end face above that wall and no lower. `closed` is an end with one at
		/// least as tall, which shows none. `fillAt` is the fill that closes an end, kNoFill at any other.
		struct LineSeams {
			std::vector<std::array<std::optional<glm::dvec2>, 2>> reachTo;
			std::vector<std::array<std::uint16_t, 2>>			  againstSteps;
			std::vector<std::array<char, 2>>					  closed;
			std::vector<std::array<std::size_t, 2>>				  fillAt;
		};

		LineSeams lineSeams(const construction::WallGraphShape& shape, const WallForms& forms, std::span<const std::size_t> fillOwners) {
			LineSeams seams;
			seams.reachTo.assign(shape.segments.size(), {});
			seams.againstSteps.assign(shape.segments.size(), {0, 0});
			seams.closed.assign(shape.segments.size(), {0, 0});
			seams.fillAt.assign(shape.segments.size(), {geometry::kNoFill, geometry::kNoFill});
			for (const construction::WallSeamEnd& end : shape.seamEnds) {
				const std::size_t side = end.atB ? 1 : 0;
				seams.fillAt[end.segment][side] = end.fill;
				if (fillOwners[end.fill] == end.segment) {
					seams.reachTo[end.segment][side] = toDouble(end.reachTo);
				}
				for (const std::size_t across : shape.fills[end.fill].segments) {
					if (across == end.segment) {
						continue;
					}
					seams.againstSteps[end.segment][side] = std::max(seams.againstSteps[end.segment][side], forms.heightSteps[across]);
					if (forms.heightSteps[across] >= forms.heightSteps[end.segment]) {
						seams.closed[end.segment][side] = 1;
					}
				}
			}
			return seams;
		}

		/// Section 7.5: a line's way on from its end at `end`, where its wall runs `outward` (a unit vector), to the
		/// point `target` a seam closure takes it to, in plan millimetres. Within kSeamRunStraightMm of the wall's own
		/// line the target is on it, and the line runs `straight` on that far. Further off, the line turns at its end
		/// and runs to the target (`bent`), where the turn is one the mitre limit allows, as the corner of two lines
		/// that meet is (mitredTo). A sharper turn has its target beside the end or behind it, and mitred its corner
		/// would stand out past the end by more than the limit, without bound as the turn nears a half turn: that line
		/// ends at its wall's own end and runs nowhere.
		struct SeamRun {
			double straight = 0.0;
			bool   bent = false;
		};
		/// A target computed from two points each rounded to the millimetre lies this near the line it is on.
		constexpr double kSeamRunStraightMm = 2.0;
		SeamRun seamRun(glm::dvec2 end, glm::dvec2 outward, glm::dvec2 target) {
			const glm::dvec2 way = target - end;
			if (std::abs(crossOf(outward, way)) <= kSeamRunStraightMm) {
				return {.straight = std::max(glm::dot(way, outward), 0.0)};
			}
			// 1 + the turn's cosine, against the 2 / limit squared a mitre within the limit has at the least.
			static constexpr double kLimit = assets::kFeatherMitreLimit;
			const double			length = glm::length(way);
			return {.bent = (length + glm::dot(way, outward)) * kLimit * kLimit >= 2.0 * length};
		}

		/// The stretch of `line`, of its first `stretches`, that `point` lies nearest, the first of two as near.
		std::size_t nearestStretch(std::span<const glm::vec2> line, std::size_t stretches, glm::dvec2 point) {
			std::size_t nearest = 0;
			double		least = std::numeric_limits<double>::infinity();
			for (std::size_t stretch = 0; stretch < stretches; ++stretch) {
				const double distance = distanceToEdge(point, {.from = line[stretch], .to = line[(stretch + 1) % line.size()]});
				if (distance < least) {
					least = distance;
					nearest = stretch;
				}
			}
			return nearest;
		}

		/// Appends a line wall's stroke along `line` on the screen, closed back to its first point or not. Section 8.2: a
		/// line is a stroke along its wall's centreline, as wide as it is held and feathered past its wall's footprint,
		/// so each of its triangles is sorted by the stretch of the centreline it lies nearest, as a silhouette's is by
		/// its edge, and goes to the strip the centreline is in there.
		void appendAlong(std::span<const glm::vec2> line, bool closed, const LiftPlane& plane, const cedar::TessellatedMesh& mesh, WorkMesh& out) {
			if (line.size() < 2) {
				return;
			}
			const auto base = static_cast<std::uint32_t>(out.positions.size());
			for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
				out.add(mesh.vertices[index], mesh.colors[index]);
			}
			const std::size_t stretches = closed ? line.size() : line.size() - 1;
			for (std::size_t triangle = 0; triangle + 2 < mesh.indices.size(); triangle += 3) {
				glm::dvec2 middle{0.0};
				for (std::size_t corner = 0; corner < 3; ++corner) {
					middle += glm::dvec2(mesh.vertices[mesh.indices[triangle + corner]]) / 3.0;
				}
				const std::size_t nearest = nearestStretch(line, stretches, middle);
				out.useEdge(plane, line[nearest], line[(nearest + 1) % line.size()]);
				for (std::size_t corner = 0; corner < 3; ++corner) {
					out.indices.push_back(base + mesh.indices[triangle + corner]);
				}
			}
		}

		/// The line walls drawn as one: a region's, at its height (drawLines), or a wireframe's (drawWireframeLines).
		struct LineRun {
			std::span<const std::size_t> members; // the walls, any that are no line passed over
			/// Per segment, the run it is in: two lines are mitred only within one run.
			std::span<const std::size_t> runOf;
			std::size_t					 run = 0;
			double						 heightFraction = 1.0;
			const LineSeams*			 seams = nullptr; // the ends its graph's seam closures close
		};

		/// Section 7.8: an open blueprint line that turns by more than 120 degrees, whose cosine this is, is cut square
		/// at the turn and goes on as another. Mitred there, its point would stand out past the corner by more than the
		/// line's width. Geometry of the mitre, not a look value.
		constexpr float kBlueprintLineSplitCosine = -0.5F;

		/// Section 7.8: an end's face narrower than this many of the blueprint's line widths has its two end lines
		/// within one line of each other, no room between them, and is one line up its middle. It follows from the
		/// line's width, which is the key; not a look value of its own.
		constexpr double kEndFaceRoomLineWidths = 2.0;

		/// Section 7.8: an unbuilt opening's outline on a face the lift has sheared sharp is drawn only with its two
		/// long sides this many of the blueprint's line widths apart or more, three clear between them. Nearer, the
		/// sides that close its ends lie along the long ones more than across them, and it is one line midway
		/// (oneLineOf). Counted in the line's width, which is the key.
		constexpr double kFaceOutlineRoomLineWidths = 4.0;

		/// Section 7.8: a corner of such an outline that turns by more than 153.4 degrees, whose cosine this is
		/// (2 / sqrt 5), runs out along the wall past the opening's end over twice as far as the long sides are apart,
		/// at any width and any zoom: a spike, and the outline is one line midway. A shape of the corner, as
		/// kBlueprintLineSplitCosine is.
		constexpr float kOutlineSpikeCosine = -0.894427F;

		/// The width of a blueprint's line in metres at the build's level: held at the line minimum (section 7.8).
		float blueprintLineWidthMeters(const WallBuild& build) {
			return build.config.heldWidthMeters(build.blueprintLineWidthPixels / build.pixelsPerMeter, build.pixelsPerMeter);
		}

		/// The blueprint's line along `points` on the screen (section 7.8), closed back to its first point or not.
		/// Section 8.2: each piece of it goes with the stretch of the line nearest it.
		/// An open line is cut square at a turn past kBlueprintLineSplitCosine and goes on as another.
		void appendBlueprintStroke(const WallBuild& build, std::span<const glm::vec2> points, bool closed, const LiftPlane& plane, WorkMesh& out) {
			const float width = blueprintLineWidthMeters(build);
			const float featherMeters = 1.0F / build.pixelsPerMeter;
			if (closed) {
				cedar::TessellatedMesh mesh;
				assets::appendFeatheredClosedStroke(points, build.blueprintLineColor, width, featherMeters, mesh);
				appendAlong(points, true, plane, mesh, out);
				return;
			}
			std::size_t from = 0;
			for (std::size_t corner = 1; corner < points.size(); ++corner) {
				const bool last = corner + 1 == points.size();
				if (!last) {
					const glm::vec2 before = points[corner] - points[corner - 1];
					const glm::vec2 after = points[corner + 1] - points[corner];
					if (glm::dot(before, after) >= kBlueprintLineSplitCosine * glm::length(before) * glm::length(after)) {
						continue;
					}
				}
				const std::span<const glm::vec2> run = points.subspan(from, corner - from + 1);
				cedar::TessellatedMesh			 mesh;
				assets::appendOpenStroke(run, build.blueprintLineColor, width, featherMeters, mesh);
				appendAlong(run, false, plane, mesh, out);
				from = corner;
			}
		}

		/// Section 7.8: the first corner of `quad` whose turn is past the one `cosine` is of, or its size where it has
		/// none. `quad` is an unbuilt opening's rectangle on a face as the screen has it, a parallelogram: square on a
		/// wall that runs east to west, and sheared by the lift on any other, as sharp as a few degrees on the
		/// taper-wide face of a wall that runs north to south.
		std::size_t cornerPast(const std::array<glm::vec2, 4>& quad, float cosine) {
			for (std::size_t corner = 0; corner < quad.size(); ++corner) {
				const glm::vec2 before = quad[corner] - quad[(corner + quad.size() - 1) % quad.size()];
				const glm::vec2 after = quad[(corner + 1) % quad.size()] - quad[corner];
				if (glm::dot(before, after) < cosine * glm::length(before) * glm::length(after)) {
					return corner;
				}
			}
			return quad.size();
		}

		/// Section 7.8: the one line an outline round `quad` (cornerPast has its points) is where it would not read as
		/// one. An outline with a corner cut square, a turn past kBlueprintLineSplitCosine, has the sides that close
		/// its ends leaning along its long ones. With the long sides under kFaceOutlineRoomLineWidths line widths
		/// apart, or a corner past kOutlineSpikeCosine at any width, those sides are a point past each end and not an
		/// end. It is then one line midway between its two nearer sides, from end to end. None where the outline has
		/// room and no spike, or no corner cut square: a rectangle's short sides close it at any width.
		std::optional<std::array<glm::vec2, 2>> oneLineOf(const WallBuild& build, const std::array<glm::vec2, 4>& quad) {
			if (cornerPast(quad, kBlueprintLineSplitCosine) == quad.size()) {
				return std::nullopt;
			}
			// How far `point` lies from the line through `from` and `to`.
			const auto apart = [](glm::dvec2 point, glm::dvec2 from, glm::dvec2 to) {
				const glm::dvec2 along = to - from;
				return std::abs(along.x * (point.y - from.y) - along.y * (point.x - from.x)) / glm::length(along);
			};
			const double acrossTheFace = apart(quad[3], quad[0], quad[1]);
			const double acrossTheSpan = apart(quad[1], quad[0], quad[3]);
			const double room = kFaceOutlineRoomLineWidths * static_cast<double>(blueprintLineWidthMeters(build));
			const bool	 spike = cornerPast(quad, kOutlineSpikeCosine) != quad.size();
			if (!spike && acrossTheFace >= room && acrossTheSpan >= room) {
				return std::nullopt;
			}
			const auto midway = [&](std::size_t first, std::size_t second) { return (quad[first] + quad[second]) * 0.5F; };
			if (acrossTheFace <= acrossTheSpan) {
				return std::array<glm::vec2, 2>{midway(0, 3), midway(1, 2)};
			}
			return std::array<glm::vec2, 2>{midway(0, 1), midway(3, 2)};
		}

		/// Section 7.8: the closed outline round `quad` (cornerPast has its points). A closed line is mitred at every
		/// corner, as far out as the feather's mitre limit at a sharp one, four line offsets past the corner. So a ring
		/// with a sharp corner is opened there and drawn as an open line is, cut square at each such turn.
		void appendBlueprintOutline(const WallBuild& build, const std::array<glm::vec2, 4>& quad, const LiftPlane& plane, WorkMesh& out) {
			const std::size_t sharp = cornerPast(quad, kBlueprintLineSplitCosine);
			if (sharp == quad.size()) {
				appendBlueprintStroke(build, quad, true, plane, out);
				return;
			}
			std::array<glm::vec2, 5> opened{};
			for (std::size_t point = 0; point < opened.size(); ++point) {
				opened[point] = quad[(sharp + point) % quad.size()];
			}
			appendBlueprintStroke(build, opened, false, plane, out);
		}

		/// The slab of its wall an opening takes, in millimetres up the wall.
		struct OpeningSlab {
			double fromMm = 0.0;
			double toMm = 0.0;
		};

		/// Section 5.5: an opening's slab of a wall drawn `heightMm` tall. The short-wall view cuts every wall off low, so
		/// an opening runs from its sill up to the wall's top; at full height it stops at its head, or at the top of a
		/// wall still under it. None for an opening wholly above what is drawn of its wall, its sill at or over that top,
		/// and for a wall with no height.
		std::optional<OpeningSlab> openingSlab(const construction::WallNotchSpec& notch, WallLook look, double heightMm) {
			const double sillMm = static_cast<double>(notch.sillMm);
			const double headMm = look == WallLook::FullHeight ? std::min(static_cast<double>(notch.headMm), heightMm) : heightMm;
			if (!(heightMm > 0.0) || sillMm >= headMm) {
				return std::nullopt;
			}
			return OpeningSlab{.fromMm = sillMm, .toMm = headMm};
		}

		/// Section 7.5: a face of a line wall in the full-height view, on the screen: what the edge of the wall's band on
		/// the ground from `from` to `to` passes over as it rises `topLift`, between the lines of `profile`. The
		/// profile's offsets are measured down the face from its top, at right angles to the edge; a line past the
		/// ground edge lies beside it on the ground. The face's two ends are cut hard along the lift, as a band's are cut
		/// square. Section 8.2: its triangles lie on the face's own plane, and for the order it stands on `centreLine`,
		/// its wall's on the ground.
		void appendLineFace(
			glm::dvec2						 from,
			glm::dvec2						 to,
			const std::array<glm::dvec2, 2>& centreLine,
			double							 topLift,
			const assets::FeatherProfile&	 profile,
			cedar::Color					 color,
			WorkMesh&						 out
		) {
			const glm::dvec2 edge = to - from;
			const double	 length = glm::length(edge);
			if (length <= 0.0 || profile.count < 2) {
				return;
			}
			glm::dvec2 outward{-edge.y / length, edge.x / length};
			if (outward.y < 0.0) {
				outward = -outward;
			}
			// How much of a lift lies at right angles to the edge.
			const double across = outward.y;
			if (across <= 0.0) {
				return;
			}
			const double				   width = topLift * across;
			const std::array<glm::vec2, 4> ring{
				glm::vec2(from), glm::vec2(to), glm::vec2(glm::dvec2{to.x, to.y - topLift}), glm::vec2(glm::dvec2{from.x, from.y - topLift})
			};
			const std::array<double, 4> lifts{0.0, 0.0, topLift, topLift};
			out.use(TriangleSource{.plane = planeThrough(ring, lifts), .onCentreLine = true, .from = centreLine[0], .to = centreLine[1]});
			const auto base = static_cast<std::uint32_t>(out.positions.size());
			for (std::size_t line = 0; line < profile.count; ++line) {
				const auto		 offset = static_cast<double>(profile.lines[line].offset);
				const glm::dvec2 shift = offset <= width ? glm::dvec2{0.0, offset / across - topLift} : outward * (offset - width);
				cedar::Color	 shade = color;
				shade.a *= profile.lines[line].coverage;
				out.add(glm::vec2(from + shift), shade);
				out.add(glm::vec2(to + shift), shade);
			}
			for (std::uint32_t line = 0; line + 1 < profile.count; ++line) {
				const std::uint32_t corner = base + line * 2;
				out.indices.insert(out.indices.end(), {corner, corner + 1, corner + 3, corner, corner + 3, corner + 2});
			}
		}

		/// Section 7.5: what a line wall's band lies over in the full-height view between its centreline and the edge
		/// that faces the viewer, where the band is a ramp and the long face stops under it: the triangles of `band`
		/// (the stroke along `line`) on that side, in the face colour of the stretch each lies along (`faceColors`, one a
		/// stretch, none for a stretch with no long face), whole from the centreline out and nothing across it.
		/// Section 8.2: each is the very triangle of the band drawn over it, so the cut gives the two the same pieces in
		/// the same strips, this one first. A shape of its own would be cut and sorted by its own pieces, and where it
		/// fell in a later strip than the band the face's colour would cover the line.
		void appendUnderBand(
			std::span<const glm::vec2>					 line,
			bool										 closed,
			std::span<const std::optional<cedar::Color>> faceColors,
			const cedar::TessellatedMesh&				 band,
			cedar::TessellatedMesh&						 under
		) {
			// Wider than a float's error in a vertex laid on the centreline, far under any band's half width.
			constexpr double kOnTheCentreline = 1.0e-4;
			if (line.size() < 2) {
				return;
			}
			const std::size_t stretches = closed ? line.size() : line.size() - 1;
			assert(
				under.vertices.size() + band.indices.size() <= std::numeric_limits<std::uint16_t>::max() && "a mesh is indexed in 16 bits"
			);
			for (std::size_t triangle = 0; triangle + 2 < band.indices.size(); triangle += 3) {
				std::array<glm::dvec2, 3> corners{};
				glm::dvec2				  middle{0.0};
				for (std::size_t corner = 0; corner < 3; ++corner) {
					corners[corner] = glm::dvec2(band.vertices[band.indices[triangle + corner]]);
					middle += corners[corner] / 3.0;
				}
				const std::size_t stretch = nearestStretch(line, stretches, middle);
				if (!faceColors[stretch].has_value()) {
					continue;
				}
				const glm::dvec2 from = glm::dvec2(line[stretch]);
				const glm::dvec2 run = glm::dvec2(line[(stretch + 1) % line.size()]) - from;
				const double	 length = glm::length(run);
				if (length <= 0.0) {
					continue;
				}
				glm::dvec2 side{-run.y / length, run.x / length};
				if (side.y < 0.0) {
					side = -side;
				}
				std::array<double, 3> offsets{};
				for (std::size_t corner = 0; corner < 3; ++corner) {
					offsets[corner] = glm::dot(corners[corner] - from, side);
				}
				if (std::ranges::max(offsets) <= kOnTheCentreline) {
					continue;
				}
				for (std::size_t corner = 0; corner < 3; ++corner) {
					cedar::Color color = *faceColors[stretch];
					if (offsets[corner] < -kOnTheCentreline) {
						color.a = 0.0F;
					}
					under.indices.push_back(static_cast<std::uint16_t>(under.vertices.size()));
					under.vertices.push_back(band.vertices[band.indices[triangle + corner]]);
					under.colors.push_back(color);
				}
			}
		}

		/// Section 7.5: a run's line walls. Each is a band along its centreline at the run's lift, as wide as
		/// lineWidthMm, in its material's colour lineOutlineMix of the way to the outline colour, its two long edges
		/// feathered. Where two of the run's lines meet with no other wall, as wide and of one colour and at a
		/// corner the mitre limit allows, they are one stroke, mitred at the point as a stroke is. Every other end is
		/// cut square. An end no other wall reaches is the wall's end, or runs on across a seam closure whose fill is
		/// this wall's (section 5.7). An end at a junction a standing wall is drawn
		/// with (`ownerOf` names the wall, of those meeting there) stops where the wall's own band does, against that
		/// wall. At any other shared end the band runs on past the point as far as the walls it meets reach across it
		/// (their half widths, by the sine of the angle between), so a junction a standing wall ends at is covered. A
		/// built opening is a break in the band, filled by a band as wide in the door's colour or the glass's; one not
		/// built draws nothing, and neither does one wholly above what stands of its wall (openingSlab).
		///
		/// In the full-height view the band is the wall's top and the wall stands under it: each side of the band on the
		/// ground that faces the viewer, a long side or a square end, has a face from the ground up to the band, flat in
		/// the material's colour at the side's tone, where the face is faceMinimumPixels wide or more. An end against a
		/// standing wall has none, and a mitred corner's faces start at the mitre. Under the band's half on that side the
		/// band's own triangles are drawn first in the face's colour (appendUnderBand). A built opening is on the long
		/// face from its sill to its head, glass in its colour at the face's tone and a door's leaf in its own
		/// lineOutlineMix of the way from there to the outline colour. It breaks the band only where its head reaches
		/// the top of what stands of its wall, as every built opening the wall has reached does in the short-wall view;
		/// under that top the band runs whole over it.
		template <typename OwnerOf>
		void drawLines(const WallBuild& build, const WallForms& forms, const LineRun& run, const OwnerOf& ownerOf, WorkMesh& out) {
			static constexpr std::size_t		kNone = std::numeric_limits<std::size_t>::max();
			const construction::WallGraphShape& shape = build.shape;
			const double liftMeters = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters) * run.heightFraction;
			const double heightMm = static_cast<double>(build.wallHeightMeters) * 1000.0 * run.heightFraction;
			const auto	 featherMeters = 1.0F / build.pixelsPerMeter;
			const double faceMinimum = static_cast<double>(build.config.walls.faceMinimumPixels) / static_cast<double>(build.pixelsPerMeter);
			const bool	 faces = build.look == WallLook::FullHeight && heightMm > 0.0;
			const auto	 pointOn = [&](std::size_t member, double along) {
				  const glm::dvec2 start = toDouble(shape.geometrySegments[member].a);
				  const glm::dvec2 run = toDouble(shape.geometrySegments[member].b) - start;
				  return onScreen(start + run * (along / glm::length(run)), shape.origin, liftMeters);
			};

			// Section 7.5: the colour of a line's long face, on the side of its band that faces the viewer, in the
			// full-height view; none where the face would be under faceMinimumPixels wide, and none in the short view.
			// `way` is the way the band runs there: the wall's own, or a seam closure's link past its end.
			const auto faceColorAlong = [&](std::size_t member, glm::dvec2 way) -> std::optional<cedar::Color> {
				if (!faces) {
					return std::nullopt;
				}
				const glm::dvec2 run = way;
				const double	 length = glm::length(run);
				if (length <= 0.0) {
					return std::nullopt;
				}
				glm::dvec2 side{-run.y / length, run.x / length};
				if (side.y < 0.0) {
					side = -side;
				}
				if (liftMeters * side.y < faceMinimum) {
					return std::nullopt;
				}
				return toned(build.segmentColors[member], assets::faceTone({static_cast<float>(side.x), static_cast<float>(side.y)}, build.config));
			};
			const auto longFaceColor = [&](std::size_t member) {
				return faceColorAlong(member, toDouble(shape.geometrySegments[member].b) - toDouble(shape.geometrySegments[member].a));
			};

			// A wall's unit direction away from the end of it at `point`. No wall here has equal ends:
			// wallGraphShapes leaves one out.
			const auto awayFrom = [&](std::size_t member, Vec2i64 point) {
				const geometry::WallSegment& wall = shape.geometrySegments[member];
				assert(!(wall.a == wall.b));
				return glm::normalize(toDouble(wall.a == point ? wall.b : wall.a) - toDouble(point));
			};
			// The line `member` is mitred to at `point`: the one other wall there, a line of this region as wide and of
			// the same colour, at a corner the mitre limit allows (1 / sin(corner / 2) offsets at the most). Past the
			// limit a stroke pulls its corner vertices in and its bands narrow all the way to them, so a sharper corner
			// is cut square as an unlike pair is.
			const auto mitredTo = [&](std::size_t member, Vec2i64 point) {
				const std::vector<std::size_t> meeting = forms.meetingAt(point);
				if (meeting.size() != 2) {
					return kNone;
				}
				const std::size_t	other = meeting[0] == member ? meeting[1] : meeting[0];
				const cedar::Color& own = build.segmentColors[member];
				const cedar::Color& its = build.segmentColors[other];
				const bool			alike = forms.line[other] != 0 && run.runOf[other] == run.run &&
								   lineWidthMm(build, other) == lineWidthMm(build, member) && own.r == its.r && own.g == its.g &&
								   own.b == its.b && own.a == its.a;
				static constexpr double kLimit = assets::kFeatherMitreLimit;
				const bool withinLimit = (1.0 - glm::dot(awayFrom(member, point), awayFrom(other, point))) * kLimit * kLimit >= 2.0;
				return alike && withinLimit ? other : kNone;
			};

			// A stretch of a line wall in its own colour, from an end or a break to the next.
			struct Piece {
				std::size_t member = 0;
				double		from = 0.0; // along the wall from its first end, in millimetres
				double		to = 0.0;
				bool		drawn = false;
			};
			struct Break {
				double		 from = 0.0;
				double		 to = 0.0;
				cedar::Color color;
				bool		 window = false;
				// How far up the wall the opening starts and stops, in metres of lift.
				double sillLift = 0.0;
				double headLift = 0.0;
				std::size_t notch = 0;

				/// When what is drawn of the opening is: a window's always, a door's while it shows shut.
				[[nodiscard]] DoorTag tag() const { return window ? kAlways : tagOf(notch, false); }
			};
			std::vector<Piece> pieces;
			std::vector<Break> breaks;
			std::vector<Break> onFace; // the wall's built openings, for its long face
			// Per segment and end, the line it is mitred to there and its piece that reaches the point.
			struct Mitre {
				std::size_t other = kNone;
				std::size_t piece = kNone;
			};
			std::vector<std::array<Mitre, 2>> mitres(shape.segments.size());
			// Section 5.7: per segment and end, the point its line turns to at that end and runs on to, across a seam
			// closure whose link is not on the wall's own line.
			std::vector<std::array<std::optional<glm::dvec2>, 2>> bends(shape.segments.size());

			for (const std::size_t member : run.members) {
				if (forms.line[member] == 0) {
					continue;
				}
				const geometry::WallSegment& segment = shape.geometrySegments[member];
				const double				 length = glm::length(toDouble(segment.b) - toDouble(segment.a));
				if (length <= 0.0) {
					continue;
				}
				const glm::dvec2 along = (toDouble(segment.b) - toDouble(segment.a)) / length;
				// Section 5.7: a free end runs on across a seam closure whose fill is this wall's, to the wall there:
				// straight on where the closure's link lies on the wall's own line, and round a turn at the end otherwise.
				const std::array<Vec2i64, 2> endPoints{segment.a, segment.b};
				std::array<double, 2>		 straightOn{0.0, 0.0};
				for (std::size_t end = 0; end < 2; ++end) {
					const std::optional<glm::dvec2>& target = run.seams->reachTo[member][end];
					if (!target.has_value() || forms.meetingAt(endPoints[end]).size() >= 2) {
						continue;
					}
					const SeamRun runOn = seamRun(toDouble(endPoints[end]), end == 0 ? -along : along, *target);
					straightOn[end] = runOn.straight;
					if (runOn.bent) {
						bends[member][end] = *target;
					}
				}
				// How far past its point a square end runs: under zero where it stops short, at its band's end.
				const auto reach = [&](Vec2i64 point, std::int64_t trimMm) {
					const std::vector<std::size_t> meeting = forms.meetingAt(point);
					if (meeting.size() < 2) {
						return straightOn[point == segment.a ? 0 : 1];
					}
					if (forms.line[ownerOf(meeting)] == 0) {
						return -static_cast<double>(trimMm);
					}
					double past = 0.0;
					for (const std::size_t other : meeting) {
						if (other == member) {
							continue;
						}
						const geometry::WallSegment& wall = shape.geometrySegments[other];
						const glm::dvec2			 run = toDouble(wall.b) - toDouble(wall.a);
						const double				 runLength = glm::length(run);
						if (runLength <= 0.0) {
							continue;
						}
						const double half =
							forms.line[other] != 0 ? lineWidthMm(build, other) * 0.5 : static_cast<double>(wall.halfThicknessMm);
						past = std::max(past, half * std::abs(crossOf(along, run / runLength)));
					}
					return past;
				};
				mitres[member][0].other = mitredTo(member, segment.a);
				mitres[member][1].other = mitredTo(member, segment.b);
				const double first = mitres[member][0].other != kNone ? 0.0 : -reach(segment.a, shape.bands.trimAtA[member]);
				const double last = mitres[member][1].other != kNone ? length : length + reach(segment.b, shape.bands.trimAtB[member]);
				if (last <= first) {
					continue;
				}

				breaks.clear();
				onFace.clear();
				for (std::size_t notchIndex = 0; notchIndex < shape.notches.size(); ++notchIndex) {
					const construction::WallNotchSpec& notch = shape.notches[notchIndex];
					if (!notch.built || segmentIndexOf(shape, notch.segment) != member) {
						continue;
					}
					const double			  from = glm::dot(toDouble(notch.from) - toDouble(segment.a), along);
					const double			  to = glm::dot(toDouble(notch.to) - toDouble(segment.a), along);
					const WallOpeningLook&	  look = build.openings[notchIndex];
					const assets::StyleColor& glass = build.openingStyle.glassColor;
					Break					  opening{
						.from = std::clamp(std::min(from, to), first, last),
						.to = std::clamp(std::max(from, to), first, last),
						.color = look.window ? cedar::Color{glass.r, glass.g, glass.b, glass.a} : look.color,
						.window = look.window,
						.notch = notchIndex,
					};
					// An opening wholly above what stands of its wall draws nothing, as on a standing wall.
					const std::optional<OpeningSlab> slab = openingSlab(notch, build.look, heightMm);
					if (!slab.has_value()) {
						continue;
					}
					if (!faces) {
						breaks.push_back(opening);
						continue;
					}
					opening.sillLift = liftMeters * slab->fromMm / heightMm;
					opening.headLift = liftMeters * slab->toMm / heightMm;
					if (slab->toMm >= heightMm) {
						breaks.push_back(opening);
					}
					if (opening.to > opening.from) {
						onFace.push_back(opening);
					}
				}
				for (std::vector<Break>* openings : {&breaks, &onFace}) {
					std::sort(openings->begin(), openings->end(), [](const Break& left, const Break& right) { return left.from < right.from; });
				}
				const auto width = static_cast<float>(lineWidthMm(build, member) * 0.001);
				if (faces) {
					const glm::dvec2 start = toDouble(segment.a);
					const double	 half = lineWidthMm(build, member) * 0.5;
					const auto		 ground = [&](glm::dvec2 planMm) { return glm::dvec2(onScreen(planMm, shape.origin, 0.0)); };
					const auto		 toneOf = [&](glm::dvec2 normal) {
						  return assets::faceTone({static_cast<float>(normal.x), static_cast<float>(normal.y)}, build.config);
					};
					// The face on the ground edge from `from` to `to`, whose outward normal is `normal`, from the band down
					// to `footLift` over the ground: hard under the band, feathered along its foot. `centre` is the centre
					// line it stands on for the order (8.4), in plan millimetres: the wall's own, or a turned stretch's.
					const auto faceOf = [&](glm::dvec2 from, glm::dvec2 to, const std::array<glm::dvec2, 2>& centre, glm::dvec2 normal, double footLift) {
						const auto profile = assets::featherProfile(0.0F, static_cast<float>((liftMeters - footLift) * normal.y), featherMeters, false);
						appendLineFace(
							ground(from), ground(to), {ground(centre[0]), ground(centre[1])}, liftMeters, profile,
							toned(build.segmentColors[member], toneOf(normal)), out
						);
					};
					const std::array<glm::dvec2, 2> ownCentre{toDouble(segment.a), toDouble(segment.b)};
					// The side of the band that faces the viewer, and which hand of the wall's run it is on.
					glm::dvec2 side{-along.y, along.x};
					double	   hand = 1.0;
					if (side.y < 0.0) {
						side = -side;
						hand = -1.0;
					}
					const std::array<glm::dvec2, 2> centres{start + along * first, start + along * last};
					const bool						longFace = liftMeters * side.y >= faceMinimum;
					// An end that turns: the stretch past it, the way through it in the wall's own direction, and the side
					// of the stretch that faces the viewer with the hand of that way it is on.
					struct Turn {
						glm::dvec2 to{};
						glm::dvec2 through{};
						glm::dvec2 side{};
						double	   hand = 1.0;
					};
					std::array<std::optional<Turn>, 2> turns;
					for (std::size_t end = 0; end < 2; ++end) {
						if (!bends[member][end].has_value()) {
							continue;
						}
						Turn turn{.to = *bends[member][end]};
						turn.through = glm::normalize(end == 0 ? toDouble(segment.a) - turn.to : turn.to - toDouble(segment.b));
						turn.side = {-turn.through.y, turn.through.x};
						if (turn.side.y < 0.0) {
							turn.side = -turn.side;
							turn.hand = -1.0;
						}
						turns[end] = turn;
					}
					// Where the band's edge on `onHand` of the wall's run turns at such an end: the point the wall's edge
					// and the stretch's meet at. seamRun makes no turn past the mitre limit, so the two normals' dot is
					// 2 / kFeatherMitreLimit squared over -1 at the least, and the point no further from the end than the
					// limit's share of the half width.
					const auto turnCorner = [&](std::size_t end, double onHand) {
						const glm::dvec2 own = glm::dvec2{-along.y, along.x} * onHand;
						const glm::dvec2 its = glm::dvec2{-turns[end]->through.y, turns[end]->through.x} * onHand;
						return toDouble(endPoints[end]) + (own + its) * (half / (1.0 + glm::dot(own, its)));
					};
					if (longFace) {
						// Each end of the side: square, or at a mitred corner the point the two walls' sides meet at.
						std::array<glm::dvec2, 2> corners{centres[0] + side * half, centres[1] + side * half};
						for (std::size_t end = 0; end < 2; ++end) {
							if (mitres[member][end].other == kNone) {
								continue;
							}
							const Vec2i64	 point = end == 0 ? segment.a : segment.b;
							const glm::dvec2 away = awayFrom(mitres[member][end].other, point);
							const glm::dvec2 its = glm::dvec2{-away.y, away.x} * (end == 0 ? -hand : hand);
							corners[end] = toDouble(point) + (side + its) * (half / (1.0 + glm::dot(side, its)));
						}
						for (std::size_t end = 0; end < 2; ++end) {
							if (turns[end].has_value()) {
								corners[end] = turnCorner(end, hand);
							}
						}
						// Section 7.10: the face over a door's width is drawn while the door shows shut, and while it shows open
						// only what is over its head.
						glm::dvec2	 reached = corners[0];
						const double farEnd = glm::dot(corners[1] - start, along);
						for (const Break& opening : onFace) {
							const double from = std::max(opening.from, glm::dot(reached - start, along));
							const double to = std::min(opening.to, farEnd);
							if (opening.window || to <= from) {
								continue;
							}
							const glm::dvec2 jambFrom = start + along * from + side * half;
							const glm::dvec2 jambTo = start + along * to + side * half;
							faceOf(reached, jambFrom, ownCentre, side, 0.0);
							if (liftMeters - opening.headLift > kNoWidthMeters) {
								out.beginDoor(tagOf(opening.notch, true));
								faceOf(jambFrom, jambTo, ownCentre, side, opening.headLift);
							}
							out.beginDoor(opening.tag());
							faceOf(jambFrom, jambTo, ownCentre, side, 0.0);
							out.beginDoor(kAlways);
							reached = jambTo;
						}
						faceOf(reached, corners[1], ownCentre, side, 0.0);
						for (const Break& opening : onFace) {
							// A leaf may be the colour of the face it stands in, and no stroke is drawn round it here: it takes the
							// outline's share into its colour as the wall's line does.
							const cedar::Color onTheFace = toned(opening.color, toneOf(side));
							const auto		   profile = assets::featherProfile(
								static_cast<float>((liftMeters - opening.headLift) * side.y),
								static_cast<float>((liftMeters - opening.sillLift) * side.y),
								featherMeters
							);
							out.beginDoor(opening.tag());
							appendLineFace(
								ground(start + along * opening.from + side * half),
								ground(start + along * opening.to + side * half),
								{ground(ownCentre[0]), ground(ownCentre[1])},
								liftMeters,
								profile,
								opening.window ? onTheFace : mixed(onTheFace, build.config.outlineColor, build.config.walls.lineOutlineMix),
								out
							);
							out.beginDoor(kAlways);
						}
					}
					for (std::size_t end = 0; end < 2; ++end) {
						// The stretch past a turn has its own long face, from the turn to its end.
						if (!turns[end].has_value() || liftMeters * turns[end]->side.y < faceMinimum) {
							continue;
						}
						const glm::dvec2 corner = turnCorner(end, turns[end]->hand);
						const glm::dvec2 tip = turns[end]->to + turns[end]->side * half;
						faceOf(end == 0 ? tip : corner, end == 0 ? corner : tip, {toDouble(endPoints[end]), turns[end]->to}, turns[end]->side, 0.0);
					}
					for (std::size_t end = 0; end < 2; ++end) {
						// An end's face is across the way the band leaves by: the wall's own, or the stretch's past a turn.
						const glm::dvec2 through = turns[end].has_value() ? turns[end]->through : along;
						const glm::dvec2 outward = end == 0 ? -through : through;
						const glm::dvec2 tip = turns[end].has_value() ? turns[end]->to : centres[end];
						const glm::dvec2 across = turns[end].has_value() ? turns[end]->side : side;
						if (mitres[member][end].other != kNone) {
							continue;
						}
						const std::vector<std::size_t> meeting = forms.meetingAt(end == 0 ? segment.a : segment.b);
						if (meeting.size() >= 2 && forms.line[ownerOf(meeting)] == 0) {
							continue; // against a standing wall, whose own faces stand there
						}
						// Section 5.7: against the wall across a seam the face shows above that wall, as a step's does.
						const double footLift = meeting.size() < 2 ? liftMeters * static_cast<double>(run.seams->againstSteps[member][end]) /
																		 static_cast<double>(forms.heightSteps[member])
																   : 0.0;
						if ((meeting.size() < 2 && run.seams->closed[member][end] != 0) || (liftMeters - footLift) * outward.y < faceMinimum) {
							continue;
						}
						faceOf(
							tip - across * half, tip + across * half,
							turns[end].has_value() ? std::array<glm::dvec2, 2>{toDouble(endPoints[end]), turns[end]->to} : ownCentre, outward, footLift
						);
					}
				}
				const auto piece = [&](double from, double to) {
					if (to <= from) {
						return;
					}
					if (from == first) {
						mitres[member][0].piece = pieces.size();
					}
					if (to == last) {
						mitres[member][1].piece = pieces.size();
					}
					pieces.push_back({.member = member, .from = from, .to = to});
				};
				double reached = first;
				for (const Break& opening : breaks) {
					piece(reached, opening.from);
					if (opening.to > std::max(reached, opening.from)) {
						const std::array<glm::vec2, 2> ends{pointOn(member, std::max(reached, opening.from)), pointOn(member, opening.to)};
						cedar::TessellatedMesh		   mesh;
						assets::appendFeatheredLine(ends[0], ends[1], opening.color, width, featherMeters, mesh);
						const std::array<std::optional<cedar::Color>, 1> faceColor{longFaceColor(member)};
						cedar::TessellatedMesh							 under;
						appendUnderBand(ends, false, faceColor, mesh, under);
						out.beginDoor(opening.tag());
						appendAlong(ends, false, levelAt(liftMeters), under, out);
						appendAlong(ends, false, levelAt(liftMeters), mesh, out);
						out.beginDoor(kAlways);
					}
					reached = std::max(reached, opening.to);
				}
				piece(reached, last);
			}

			// The piece mitred to `piece` at its first end or its last, and which of that piece's ends it is.
			struct Across {
				std::size_t piece = kNone;
				bool		atLast = false;
			};
			const auto across = [&](std::size_t piece, bool atLast) {
				const std::size_t member = pieces[piece].member;
				const Mitre&	  mitre = mitres[member][atLast ? 1 : 0];
				if (mitre.other == kNone || mitre.piece != piece) {
					return Across{};
				}
				const geometry::WallSegment& own = shape.geometrySegments[member];
				const bool					 otherLast = shape.geometrySegments[mitre.other].b == (atLast ? own.b : own.a);
				return Across{.piece = mitres[mitre.other][otherLast ? 1 : 0].piece, .atLast = otherLast};
			};
			// One stroke from `piece`, entered at its last end when `fromLast`, through every piece mitred on from it: to
			// the far end, or round to where it began.
			std::vector<glm::vec2>					 points;
			std::vector<std::optional<cedar::Color>> faceColors; // one a stretch of `points`
			// The point a stroke turns to past the end of `piece`, where that end is its wall's and turns (section 5.7).
			const auto turnPast = [&](std::size_t piece, bool atLast) -> std::optional<glm::dvec2> {
				const std::size_t end = atLast ? 1 : 0;
				return mitres[pieces[piece].member][end].piece == piece ? bends[pieces[piece].member][end] : std::nullopt;
			};
			const auto endOfWall = [&](std::size_t piece, bool atLast) {
				const geometry::WallSegment& wall = shape.geometrySegments[pieces[piece].member];
				return toDouble(atLast ? wall.b : wall.a);
			};
			const auto								 stroke = [&](std::size_t piece, bool fromLast) {
				const std::size_t member = pieces[piece].member;
				bool			  closed = false;
				points.clear();
				faceColors.clear();
				if (const std::optional<glm::dvec2> from = turnPast(piece, fromLast)) {
					faceColors.push_back(faceColorAlong(member, endOfWall(piece, fromLast) - *from));
					points.push_back(onScreen(*from, shape.origin, liftMeters));
				}
				while (true) {
					pieces[piece].drawn = true;
					faceColors.push_back(longFaceColor(pieces[piece].member));
					points.push_back(pointOn(pieces[piece].member, fromLast ? pieces[piece].to : pieces[piece].from));
					const Across next = across(piece, !fromLast);
					if (next.piece == kNone) {
						points.push_back(pointOn(pieces[piece].member, fromLast ? pieces[piece].from : pieces[piece].to));
						if (const std::optional<glm::dvec2> to = turnPast(piece, !fromLast)) {
							faceColors.push_back(faceColorAlong(pieces[piece].member, *to - endOfWall(piece, !fromLast)));
							points.push_back(onScreen(*to, shape.origin, liftMeters));
						}
						break;
					}
					if (pieces[next.piece].drawn) {
						closed = true; // round to the piece the stroke began with
						break;
					}
					piece = next.piece;
					fromLast = next.atLast;
				}
				const cedar::Color color = mixed(build.segmentColors[member], build.config.outlineColor, build.config.walls.lineOutlineMix);
				const auto		  width = static_cast<float>(lineWidthMm(build, member) * 0.001);
				cedar::TessellatedMesh mesh;
				if (closed) {
					assets::appendFeatheredClosedStroke(points, color, width, featherMeters, mesh);
				} else {
					assets::appendOpenStroke(points, color, width, featherMeters, mesh);
				}
				cedar::TessellatedMesh under;
				appendUnderBand(points, closed, faceColors, mesh, under);
				appendAlong(points, closed, levelAt(liftMeters), under, out);
				appendAlong(points, closed, levelAt(liftMeters), mesh, out);
			};
			// Strokes with an end first, each from an end; what is left is closed loops.
			for (std::size_t piece = 0; piece < pieces.size(); ++piece) {
				const bool mitredAtFirst = across(piece, false).piece != kNone;
				const bool mitredAtLast = across(piece, true).piece != kNone;
				if (!pieces[piece].drawn && !(mitredAtFirst && mitredAtLast)) {
					stroke(piece, mitredAtFirst);
				}
			}
			for (std::size_t piece = 0; piece < pieces.size(); ++piece) {
				if (!pieces[piece].drawn) {
					stroke(piece, false);
				}
			}
		}

		/// Section 7.8: the line walls of a wireframe. Each is the blueprint's line along its wall's centreline at the
		/// finished lift, and the lines that meet at a point are one shape there: every wall's band is cut where it
		/// meets the band of the wall next round the point on each hand, on the line that halves the angle between
		/// them, so the bands tile the joint with nothing drawn twice. The line is not opaque, and a band run on over
		/// another would show as a darker patch. A free end is cut square, and an end against a wall that stands in the
		/// wireframe stops at that wall's edge, as the built line's does.
		///
		/// In the full-height view each face the built line wall will show is its outline in that line: its foot along
		/// the ground and the line up each of its ends, the three cut to each other at the foot's corners. A line two
		/// faces share is drawn once. The line up an end stops under the lowest edge of the lines that meet there, so
		/// it is drawn over none of them, and is left out where under a line's width of it would show. An end's face
		/// too narrow for two lines is one line up its middle.
		template <typename OwnerOf>
		void drawWireframeLines(const WallBuild& build, const WallForms& forms, const LineRun& run, const OwnerOf& ownerOf, WorkMesh& out) {
			const construction::WallGraphShape& shape = build.shape;
			const double						liftMeters = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters);
			const float							featherMeters = 1.0F / build.pixelsPerMeter;
			const float							width = blueprintLineWidthMeters(build);
			const assets::FeatherProfile		profile = assets::featherProfile(-width * 0.5F, width * 0.5F, featherMeters);
			const double faceMinimum = static_cast<double>(build.config.walls.faceMinimumPixels) / static_cast<double>(build.pixelsPerMeter);
			const bool	 faces = build.look == WallLook::FullHeight && liftMeters > 0.0;
			const auto	 isLine = [&](std::size_t wall) { return forms.line[wall] != 0 && run.runOf[wall] == run.run; };
			// A wall's unit direction away from the end of it at `point`; a shape holds no wall of equal ends.
			const auto awayFrom = [&](std::size_t wall, Vec2i64 point) {
				const geometry::WallSegment& segment = shape.geometrySegments[wall];
				assert(!(segment.a == segment.b));
				return glm::normalize(toDouble(segment.a == point ? segment.b : segment.a) - toDouble(point));
			};
			const auto lengthOf = [&](std::size_t wall) {
				return glm::length(toDouble(shape.geometrySegments[wall].b) - toDouble(shape.geometrySegments[wall].a));
			};
			const auto ground = [&](glm::dvec2 planMm) { return glm::dvec2(onScreen(planMm, shape.origin, 0.0)); };

			// How a line ends at `point`: where its centreline stops, and on each hand (seen from the point, looking
			// along the wall) the direction its band's lines are cut along and how far out they go for each unit of
			// their offset. A square end is cut straight across. At a joint each hand is cut on the line that halves the
			// angle to the next wall round, 1 / sin(half the angle) out, no further than the feather's mitre limit.
			// Another line met at a joint: its direction away from the point, its length, and whether the line up the
			// joint is not this line's to draw.
			struct MetLine {
				glm::dvec2 away{};
				double	   lengthMm = 0.0;
				bool	   takesTheLineUp = false;
			};
			struct LineEnd {
				glm::dvec2 centre{};
				glm::dvec2 point{}; // where the lines of a joint meet
				bool	   joint = false;
				bool	   standing = false; // against a wall that stands in the wireframe
				bool	   runsOn = false;	 // across a seam into a wall of this wireframe, with no line between the two
				glm::dvec2 leftCut{};
				glm::dvec2 rightCut{};
				std::vector<MetLine> others; // the lines a joint is with
				/// Section 5.7: the point the line turns to at this end and runs on to, across a seam closure whose link
				/// is not on the wall's own line.
				std::optional<glm::dvec2> turnsTo;
			};
			// A square end at `point` of a line running `away` from it.
			const auto squareEnd = [](glm::dvec2 point, glm::dvec2 away) {
				const glm::dvec2 left{-away.y, away.x};
				return LineEnd{.centre = point, .point = point, .leftCut = left, .rightCut = -left};
			};
			// `end`, of a line running `away` from it, as a joint with `others`.
			const auto joinTo = [](LineEnd& end, glm::dvec2 away, std::vector<MetLine> others) {
				constexpr double kWhole = 2.0 * std::numbers::pi;
				const glm::dvec2 left{-away.y, away.x};
				double			 leftTurn = kWhole;
				double			 rightTurn = kWhole;
				for (const MetLine& other : others) {
					double turn = std::atan2(crossOf(away, other.away), glm::dot(away, other.away));
					if (turn <= 0.0) {
						turn += kWhole;
					}
					leftTurn = std::min(leftTurn, turn);
					rightTurn = std::min(rightTurn, kWhole - turn);
				}
				const auto cut = [&](double turn, double hand) {
					const double half = turn * 0.5;
					const double out = std::min(1.0 / std::max(std::sin(half), 1.0e-9), static_cast<double>(assets::kFeatherMitreLimit));
					return (away * std::cos(half) + left * (hand * std::sin(half))) * out;
				};
				end.joint = true;
				end.leftCut = cut(leftTurn, 1.0);
				end.rightCut = cut(rightTurn, -1.0);
				end.others = std::move(others);
			};
			// Whether a line of this wireframe shows its long face: the lift across its side, as wide as a face is held.
			const auto showsLongFace = [&](std::size_t wall) {
				const glm::dvec2 direction = toDouble(shape.geometrySegments[wall].b) - toDouble(shape.geometrySegments[wall].a);
				return liftMeters * std::abs(direction.x) / glm::length(direction) >= faceMinimum;
			};
			const auto endOf = [&](std::size_t member, Vec2i64 point, std::int64_t trimMm) {
				const glm::dvec2			   away = awayFrom(member, point);
				LineEnd						   end = squareEnd(toDouble(point), away);
				const std::vector<std::size_t> meeting = forms.meetingAt(point);
				if (meeting.size() >= 2 && forms.line[ownerOf(meeting)] == 0) {
					end.centre += away * static_cast<double>(trimMm);
					end.standing = true;
					return end;
				}
				if (meeting.size() < 2) {
					// Section 5.7: across a seam closure, and no end face against the wall there.
					const std::size_t side = point == shape.geometrySegments[member].a ? 0 : 1;
					end.standing = run.seams->closed[member][side] != 0;
					if (const std::size_t fill = run.seams->fillAt[member][side]; fill != geometry::kNoFill) {
						const std::vector<std::size_t>& joined = shape.fills[fill].segments;
						end.runsOn = std::any_of(joined.begin(), joined.end(), [&](std::size_t other) {
							return other != member && run.runOf[other] == run.run;
						});
					}
					if (const std::optional<glm::dvec2>& target = run.seams->reachTo[member][side]; target.has_value()) {
						const SeamRun runOn = seamRun(end.centre, -away, *target);
						end.centre -= away * runOn.straight;
						if (runOn.bent) {
							end.turnsTo = *target;
						}
					}
					return end;
				}
				std::vector<MetLine> others;
				for (const std::size_t other : meeting) {
					if (other != member && isLine(other)) {
						// A line two faces share is the first wall's.
						others.push_back(
							{.away = awayFrom(other, point), .lengthMm = lengthOf(other), .takesTheLineUp = other < member && showsLongFace(other)}
						);
					}
				}
				if (!others.empty()) {
					joinTo(end, away, std::move(others));
				}
				return end;
			};

			// One line of the wireframe, from `start` to `finish` in plan millimetres, of `member`'s width.
			const auto drawLine = [&](std::size_t member, glm::dvec2 start, glm::dvec2 finish, const std::array<LineEnd, 2>& ends) {
				const glm::dvec2 along = glm::normalize(finish - start);
				if (glm::dot(ends[1].centre - ends[0].centre, along) <= 0.0) {
					return;
				}

				// A band of the line from `from` to `to` on the screen: a line of vertices for each line of the profile,
				// ended where `fromAt` and `toAt` put the line at an offset (metres, to the left of the way from `from`
				// to `to`). With `notched`, the band's whole part closes on the centre point at each end, where its two
				// hands are cut apart.
				const auto vertexAt = [&](glm::dvec2 point, float coverage) {
					cedar::Color color = build.blueprintLineColor;
					color.a *= coverage;
					return out.add(glm::vec2(point), color);
				};
				const auto band = [&](glm::dvec2 from, glm::dvec2 to, const auto& fromAt, const auto& toAt, const LiftPlane& plane, bool notched) {
					out.useEdge(plane, from, to);
					std::array<std::array<std::uint32_t, 4>, 2> rows{};
					for (std::size_t line = 0; line < profile.count; ++line) {
						const auto offset = static_cast<double>(profile.lines[line].offset);
						rows[0][line] = vertexAt(fromAt(offset), profile.lines[line].coverage);
						rows[1][line] = vertexAt(toAt(offset), profile.lines[line].coverage);
					}
					for (std::size_t line = 0; line + 1 < profile.count; ++line) {
						out.indices.insert(
							out.indices.end(), {rows[0][line], rows[1][line], rows[1][line + 1], rows[0][line], rows[1][line + 1], rows[0][line + 1]}
						);
						const assets::FeatherLine& below = profile.lines[line];
						const assets::FeatherLine& above = profile.lines[line + 1];
						if (notched && below.offset < 0.0F && above.offset > 0.0F) {
							const float atCentre = below.coverage + (above.coverage - below.coverage) * (-below.offset / (above.offset - below.offset));
							out.indices.insert(out.indices.end(), {rows[0][line], vertexAt(from, atCentre), rows[0][line + 1]});
							out.indices.insert(out.indices.end(), {rows[1][line], vertexAt(to, atCentre), rows[1][line + 1]});
						}
					}
				};
				const auto lifted = [&](glm::dvec2 planMm) { return glm::dvec2(onScreen(planMm, shape.origin, liftMeters)); };
				band(
					lifted(ends[0].centre),
					lifted(ends[1].centre),
					[&](double offset) { return lifted(ends[0].centre + (offset >= 0.0 ? ends[0].leftCut : ends[0].rightCut) * (std::abs(offset) * 1000.0)); },
					[&](double offset) { return lifted(ends[1].centre + (offset >= 0.0 ? ends[1].rightCut : ends[1].leftCut) * (std::abs(offset) * 1000.0)); },
					levelAt(liftMeters),
					true
				);

				if (!faces) {
					return;
				}
				// Section 7.5's faces, each its outline: the side of the band that faces the viewer, and its ends.
				const double half = lineWidthMm(build, member) * 0.5;
				glm::dvec2	 side{-along.y, along.x};
				double		 hand = 1.0;
				if (side.y < 0.0) {
					side = -side;
					hand = -1.0;
				}
				const glm::dvec2 rise{0.0, -liftMeters};
				// An end's face, or one line up its middle: its foot and the line up each end that is this face's to draw.
				const auto outlineOf = [&](glm::dvec2 from, glm::dvec2 to, bool fromEnd, bool toEnd) {
					const std::array<glm::vec2, 4> ring{
						glm::vec2(ground(from)), glm::vec2(ground(to)), glm::vec2(ground(to) + rise), glm::vec2(ground(from) + rise)
					};
					const std::array<double, 4> lifts{0.0, 0.0, liftMeters, liftMeters};
					std::vector<glm::vec2>		outline;
					if (fromEnd) {
						outline.push_back(ring[3]);
					}
					outline.push_back(ring[0]);
					outline.push_back(ring[1]);
					if (toEnd) {
						outline.push_back(ring[2]);
					}
					appendBlueprintStroke(build, outline, false, planeThrough(ring, lifts), out);
				};
				const bool longFace = liftMeters * side.y >= faceMinimum;
				if (longFace) {
					const double halfLine = static_cast<double>(width) * 0.5;
					// Where the line up an end stops, at `x` on the screen: under the lowest edge there of the lines that
					// meet at that end, this wall's own among them, so it is drawn over none of them. A line's band is the
					// strip half the line's width to each side of its centreline, from the point to its far end.
					const auto topAt = [&](std::size_t end, double x) {
						const glm::dvec2 first = lifted(start);
						double			 top = first.y + (x - first.x) * along.y / along.x + halfLine / std::abs(along.x);
						if (!ends[end].joint) {
							return top;
						}
						const glm::dvec2 joint = lifted(ends[end].point);
						for (const MetLine& other : ends[end].others) {
							const glm::dvec2 away = other.away;
							const double	 length = other.lengthMm * 0.001;
							const double	 across = x - joint.x;
							if (std::abs(away.x) < 1.0e-9) {
								if (away.y > 0.0 && std::abs(across) <= halfLine) {
									top = std::max(top, joint.y + length);
								}
								continue;
							}
							const double edge = joint.y + across * away.y / away.x + halfLine / std::abs(away.x);
							const double reached = across * away.x + (edge - joint.y) * away.y;
							if (reached >= 0.0 && reached <= length) {
								top = std::max(top, edge);
							} else if (reached > length && away.y > 0.0) {
								const double cap = joint.y + (length - across * away.x) / away.y;
								if (std::abs((cap - joint.y) * away.x - across * away.y) <= halfLine) {
									top = std::max(top, cap);
								}
							}
						}
						return top;
					};
					std::array<glm::dvec2, 2> corners{ends[0].centre + side * half, ends[1].centre + side * half};
					std::array<bool, 2>		  own{!ends[0].runsOn, !ends[1].runsOn};
					for (std::size_t end = 0; end < 2; ++end) {
						if (!ends[end].joint) {
							continue;
						}
						for (const MetLine& other : ends[end].others) {
							if (other.takesTheLineUp) {
								own[end] = false;
							}
						}
						// Two lines at a corner the built walls mitre: the faces meet at the point their sides do.
						static constexpr double kLimit = assets::kFeatherMitreLimit;
						const glm::dvec2		away = ends[end].others.back().away;
						if (ends[end].others.size() == 1 && (1.0 - glm::dot(end == 0 ? along : -along, away)) * kLimit * kLimit >= 2.0) {
							const glm::dvec2 its = glm::dvec2{-away.y, away.x} * (end == 0 ? -hand : hand);
							corners[end] = ends[end].point + (side + its) * (half / (1.0 + glm::dot(side, its)));
						}
					}
					const std::array<glm::dvec2, 2> feet{ground(corners[0]), ground(corners[1])};
					const double					outermost = static_cast<double>(profile.lines[profile.count - 1].offset);
					for (std::size_t end = 0; end < 2; ++end) {
						// Under a line's width of it clear of the lines above: the line up this end is theirs.
						for (const double offset : {-outermost, 0.0, outermost}) {
							own[end] = own[end] && topAt(end, feet[end].x + offset) <= feet[end].y - static_cast<double>(width);
						}
					}
					const std::array<glm::vec2, 4> ring{glm::vec2(feet[0]), glm::vec2(feet[1]), glm::vec2(feet[1] + rise), glm::vec2(feet[0] + rise)};
					const std::array<double, 4>	   lifts{0.0, 0.0, liftMeters, liftMeters};
					const LiftPlane				   plane = planeThrough(ring, lifts);
					const glm::dvec2			   toward = glm::normalize(feet[1] - feet[0]);
					// Where the line at `offset` to the left of the way `leaving` a foot ends there: on the line that halves
					// the corner with the line up that end, or cut square where that line is not this face's.
					const auto atFoot = [&](std::size_t end, glm::dvec2 leaving, glm::dvec2 other, double offset) {
						const double sine = glm::length(leaving - other) * 0.5;
						if (!own[end] || sine * static_cast<double>(assets::kFeatherMitreLimit) < 1.0) {
							return feet[end] + glm::dvec2{-leaving.y, leaving.x} * offset;
						}
						const double turned = crossOf(leaving, other) >= 0.0 ? 1.0 : -1.0;
						return feet[end] + glm::normalize(leaving + other) * (turned * offset / sine);
					};
					const glm::dvec2 up{0.0, -1.0};
					band(
						feet[0],
						feet[1],
						[&](double offset) { return atFoot(0, toward, up, offset); },
						[&](double offset) { return atFoot(1, -toward, up, -offset); },
						plane,
						false
					);
					for (std::size_t end = 0; end < 2; ++end) {
						if (!own[end]) {
							continue;
						}
						// From the foot up: an offset to the left of the way up is to the east on the screen, whose y runs down.
						band(
							feet[end],
							{feet[end].x, topAt(end, feet[end].x)},
							[&](double offset) { return atFoot(end, up, end == 0 ? toward : -toward, offset); },
							[&](double offset) { return glm::dvec2{feet[end].x + offset, topAt(end, feet[end].x + offset)}; },
							plane,
							false
						);
					}
				}
				for (std::size_t end = 0; end < 2; ++end) {
					const glm::dvec2 outward = end == 0 ? -along : along;
					if (ends[end].joint || ends[end].standing || liftMeters * outward.y < faceMinimum) {
						continue;
					}
					// A free end's face is as wide as the wall's band. Wide enough, the corner on the long face's side is
					// that face's end, drawn with it; too narrow, the end is one line up its middle, and none where the
					// long face's own end line stands beside it.
					const glm::dvec2 before = ends[end].centre - side * half;
					const glm::dvec2 after = ends[end].centre + side * half;
					if (half * 0.002 >= kEndFaceRoomLineWidths * static_cast<double>(width)) {
						outlineOf(before, after, true, !longFace);
					} else if (!longFace) {
						const std::array<glm::vec2, 4> ring{
							glm::vec2(ground(before)), glm::vec2(ground(after)), glm::vec2(ground(after) + rise), glm::vec2(ground(before) + rise)
						};
						const std::array<double, 4>	   lifts{0.0, 0.0, liftMeters, liftMeters};
						const std::array<glm::vec2, 2> middle{glm::vec2(ground(ends[end].centre) + rise), glm::vec2(ground(ends[end].centre))};
						appendBlueprintStroke(build, middle, false, planeThrough(ring, lifts), out);
					}
				}
			};

			for (const std::size_t member : run.members) {
				if (!isLine(member)) {
					continue;
				}
				const geometry::WallSegment& segment = shape.geometrySegments[member];
				const double				 length = lengthOf(member);
				if (length <= 0.0) {
					continue;
				}
				std::array<LineEnd, 2> ends{
					endOf(member, segment.a, shape.bands.trimAtA[member]), endOf(member, segment.b, shape.bands.trimAtB[member])
				};
				// Section 5.7: an end that turns is a joint of the wall's line and the stretch past it, a line of its own
				// from the turn to the wall across the seam, with no line up the turn. What closes the wall's end closes
				// the stretch's far one.
				struct Stretch {
					glm::dvec2			   from{};
					glm::dvec2			   to{};
					std::array<LineEnd, 2> ends;
				};
				std::vector<Stretch> stretches;
				for (std::size_t end = 0; end < 2; ++end) {
					if (!ends[end].turnsTo.has_value()) {
						continue;
					}
					const glm::dvec2 turn = ends[end].centre;
					const glm::dvec2 target = *ends[end].turnsTo;
					const glm::dvec2 onward = glm::normalize(target - turn);
					const glm::dvec2 back = awayFrom(member, end == 0 ? segment.a : segment.b);
					Stretch			 stretch{.from = turn, .to = target, .ends = {squareEnd(turn, onward), squareEnd(target, -onward)}};
					joinTo(stretch.ends[0], onward, {{.away = back, .lengthMm = length, .takesTheLineUp = true}});
					stretch.ends[1].standing = ends[end].standing;
					stretch.ends[1].runsOn = ends[end].runsOn;
					ends[end].standing = false;
					ends[end].runsOn = false;
					joinTo(ends[end], back, {{.away = onward, .lengthMm = glm::length(target - turn), .takesTheLineUp = true}});
					stretches.push_back(std::move(stretch));
				}
				drawLine(member, toDouble(segment.a), toDouble(segment.b), ends);
				for (const Stretch& stretch : stretches) {
					drawLine(member, stretch.from, stretch.to, stretch.ends);
				}
			}
		}

		/// Section 7.5: a visible face narrower than faceMinimumPixels is held at it by raising its inset. `normalY` is
		/// the y of the face's outward unit normal.
		std::int64_t heldInsetMm(double normalY, std::int64_t taper, double liftMeters, double faceMinimum) {
			if (taper <= 0) {
				return 0;
			}
			const double inset = static_cast<double>(taper) * 0.001;
			const double width = inset + liftMeters * normalY;
			if (width > kNoWidthMeters && width < faceMinimum) {
				return std::llround((faceMinimum - liftMeters * normalY) * 1000.0);
			}
			return taper;
		}

		/// How far up edge `edge`'s face a plan point on it is: the fraction of the inset it lies in from the base edge.
		/// The face's points are on whole millimetres, so on a wall at an angle one of its cap's lies up to 0.71 mm
		/// to either side of the inset: a point that near the cap's line is at the cap, and one that near the foot's
		/// at the foot, or the face would stop short of the cap's edge by that share of the lift.
		double faceRaise(Vec2i64 point, const geometry::InsetLoop& loop, std::size_t edge, double insetMm) {
			constexpr double kRoundedMm = 0.75;
			const Vec2i64	 from = loop.base[edge];
			const Vec2i64	 to = loop.base[(edge + 1) % loop.base.size()];
			const glm::dvec2 normal = outwardNormal(from, to);
			const double	 inward = -glm::dot(toDouble(point) - toDouble(from), normal);
			if (inward >= std::max(insetMm - kRoundedMm, insetMm * 0.5)) {
				return 1.0;
			}
			return inward <= kRoundedMm ? 0.0 : inward / insetMm;
		}

		/// How an opening on a standing wall is drawn at the build's level (sections 5.2, 5.5, and 7.5).
		enum class NotchForm : std::uint8_t {
			None,	 ///< on a line wall or one with nothing standing, or wholly above its wall's drawn height
			Flush,	 ///< no notch at this level: the opening lies on the cap and on the faces
			Cut,	 ///< the wall's outline steps in to the leaf or glass on both faces
			Through, ///< as thick as the cap beside it: the wall is cut through and the leaf or glass stands in the gap
			Clear,	 ///< an open door's (section 7.10): the wall is cut through up to the head and nothing stands in the gap
		};

		struct NotchPlan {
			NotchForm	form = NotchForm::None;
			std::size_t segment = 0; ///< index into the shape's segments
			/// The notch's slab, as fractions of its wall's drawn height (section 5.5).
			double from = 0.0;
			double to = 1.0;

			[[nodiscard]] bool reachesTheCap() const { return to >= 1.0; }
			[[nodiscard]] bool cutsTheWall() const { return cutsThrough() || form == NotchForm::Cut; }
			[[nodiscard]] bool cutsThrough() const { return form == NotchForm::Through || form == NotchForm::Clear; }
		};

		/// The gap an opening leaves in its wall where the wall is cut through.
		geometry::WallGap gapOf(const geometry::WallSegment& wall, const construction::WallNotchSpec& notch) {
			const glm::dvec2 start = toDouble(wall.a);
			return {std::llround(glm::length(toDouble(notch.from) - start)), std::llround(glm::length(toDouble(notch.to) - start))};
		}

		/// Per notch of the shape, built or not: an unbuilt opening's plan says where its lines go.
		std::vector<NotchPlan> notchPlans(const WallBuild& build, const WallForms& forms) {
			const construction::WallGraphShape& shape = build.shape;
			const double						density = static_cast<double>(build.pixelsPerMeter);
			const double						faceMinimum = static_cast<double>(build.config.walls.faceMinimumPixels) / density;
			std::vector<NotchPlan>				plans(shape.notches.size());
			for (std::size_t index = 0; index < shape.notches.size(); ++index) {
				const construction::WallNotchSpec& notch = shape.notches[index];
				NotchPlan&						   plan = plans[index];
				plan.segment = segmentIndexOf(shape, notch.segment);
				if (plan.segment >= shape.segments.size() || forms.line[plan.segment] != 0 || forms.heightSteps[plan.segment] == 0) {
					continue;
				}
				const double heightFraction = static_cast<double>(forms.heightSteps[plan.segment]) / static_cast<double>(build.fullHeightSteps);
				const double heightMm = static_cast<double>(build.wallHeightMeters) * 1000.0 * heightFraction;
				const std::optional<OpeningSlab> slab = openingSlab(notch, build.look, heightMm);
				if (!slab.has_value()) {
					continue;
				}
				plan.from = slab->fromMm / heightMm;
				plan.to = slab->toMm / heightMm;
				plan.form = NotchForm::Flush;
				// An opening with no thickness (a preset the registry does not hold) has no notch at any level. The
				// depth is decided on whole millimetres against the pixel key, as the other least sizes are.
				const std::int64_t depthMm = notch.wallHalfMm - notch.openingHalfMm;
				if (notch.openingHalfMm <= 0 || depthMm <= 0 ||
					static_cast<double>(depthMm) * density < static_cast<double>(build.config.walls.notchMinimumPixels) * 1000.0) {
					continue;
				}
				// The inset its wall's two faces are drawn with: a cap as narrow as the opening has no notch to step into.
				const geometry::WallSegment& wall = shape.geometrySegments[plan.segment];
				const glm::dvec2			 along = toDouble(wall.b) - toDouble(wall.a);
				const double				 normalY = along.x / glm::length(along);
				const double				 liftMeters = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters) * heightFraction;
				const std::int64_t			 taper = std::llround(static_cast<double>(shape.taperMm[plan.segment]) * heightFraction);
				const std::int64_t			 inset =
					std::max(heldInsetMm(normalY, taper, liftMeters, faceMinimum), heldInsetMm(-normalY, taper, liftMeters, faceMinimum));
				if (notch.openingHalfMm < notch.wallHalfMm - inset) {
					plan.form = NotchForm::Cut;
				} else if (plan.reachesTheCap()) {
					plan.form = NotchForm::Through;
				}
			}
			return plans;
		}

		struct FaceDraw {
			double						   southMm = 0.0; // the base edge's largest plan y: southern faces paint later
			std::vector<std::vector<geometry::RaisedPoint>> rings;		   // on the ground, each point with how far up it is
			cedar::Color			   color;
			/// Drawn over the rings: an opening's elevation (section 7.4), and the plane of the face it is drawn on.
			cedar::TessellatedMesh overlay;
			LiftPlane			   overlayPlane;
			/// When it is drawn: a door's leaf, or its elevation on a face, while the door shows shut.
			DoorTag tag = kAlways;
		};

		/// One face of a wall where an opening's notch is cut into it, as the outline and its prism hold it, so what is
		/// drawn in the notch meets the wall's own faces point for point.
		struct NotchSide {
			std::size_t notch = 0; ///< index into the shape's notches
			/// The clear width's two ends on the face's line, in the outline's walking order, and the cap's points
			/// over them: the wall's face leans from each end to its cap point.
			Vec2i64 from;
			Vec2i64 to;
			Vec2i64 capFrom;
			Vec2i64 capTo;
			/// The leaf's or glass's two ends at the notch's back, and where the back ends at the cap's height, past
			/// the clear width under the leaning jambs.
			Vec2i64	   leafFrom;
			Vec2i64	   leafTo;
			Vec2i64	   leafCapFrom;
			Vec2i64	   leafCapTo;
			glm::dvec2 inward{0.0}; ///< unit, from the face toward the wall's centreline
			double	   depthMm = 0.0;
			double	   wallInsetMm = 0.0;
			double	   jambInsetFromMm = 0.0;
			double	   jambInsetToMm = 0.0;
			bool	   hasFrom = false;
			bool	   hasTo = false;
		};

		class RegionDrawer;

		/// How a RegionDrawer draws its walls.
		struct RegionDraw {
			/// The walls' height as a share of a full wall's.
			double heightFraction = 1.0;
			/// Section 7.8: the walls' edges as lines and no fill, the wireframe of what would be drawn.
			bool wireframe = false;
			/// Section 7.10: the region these walls are a piece of, drawn already: its cap's and faces' colours and its strokes'
			/// widths are theirs. Null for a region of its own.
			const RegionDrawer* pieceOf = nullptr;
			/// The outlines uncut where a wall is cut through under a head, for the cap that runs over it. Null where no
			/// wall is.
			const geometry::WallRegionOutlines* overHeads = nullptr;
		};

		/// One region's standing walls drawn: faces, cap, highlight, openings, top stroke, silhouette (section 7.1); or,
		/// as a wireframe, the edges of those faces and of the cap (section 7.8).
		class RegionDrawer {
		  public:
			/// `standing` is the region's walls that stand, ascending; `region` is its index in `outlines`.
			RegionDrawer(
				const WallBuild&					build,
				const WallForms&					forms,
				const geometry::WallRegionOutlines& outlines,
				std::size_t							region,
				std::span<const std::size_t>		standing,
				std::span<const NotchPlan>			plans,
				RegionDraw							how,
				WorkMesh&							out,
				WallBuildWork&						work,
				std::vector<construction::OpeningId>& flushed
			)
				: build(build),
				  forms(forms),
				  outlines(outlines),
				  region(region),
				  standing(standing),
				  plans(plans.begin(), plans.end()),
				  how(how),
				  out(out),
				  work(work),
				  flushed(flushed) {}

			/// False when the region's outline insets away to a defect.
			bool draw() {
				const construction::WallGraphShape& shape = build.shape;
				const double						heightFraction = how.heightFraction;
				liftMeters = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters) * heightFraction;

				// Decided on whole millimetres against the pixel key, so a lift exactly a face's least width shows its
				// straight faces whatever the density's bits.
				const double density = static_cast<double>(build.pixelsPerMeter);
				const double facePixels = static_cast<double>(build.config.walls.faceMinimumPixels);
				faceMinimum = facePixels / density;
				straightFacesShow = static_cast<double>(std::llround(liftMeters * 1000.0)) * density >= facePixels * 1000.0;
				// A line wall's edge on a junction drawn here has no taper: the line has none to meet.
				taperMm.assign(shape.segments.size(), 0);
				for (std::size_t segment = 0; segment < shape.segments.size(); ++segment) {
					if (forms.line[segment] == 0) {
						taperMm[segment] = std::llround(static_cast<double>(shape.taperMm[segment]) * heightFraction);
					}
				}

				// Section 5.2: the built openings on this region's walls that cut its outline at this level. A wireframe
				// is of the wall whole, the lines of its openings over it.
				std::vector<geometry::OutlineNotch> cuts;
				std::vector<std::size_t>			cutNotches;
				for (std::size_t index = 0; index < shape.notches.size(); ++index) {
					const construction::WallNotchSpec& notch = shape.notches[index];
					if (!how.wireframe && notch.built && plans[index].cutsTheWall() && standsHere(plans[index].segment)) {
						cuts.push_back(
							{.segment = plans[index].segment,
							 .from = notch.from,
							 .to = notch.to,
							 .wallHalfMm = notch.wallHalfMm,
							 .openingHalfMm = notch.openingHalfMm,
							 .through = plans[index].cutsThrough()}
						);
						cutNotches.push_back(index);
					}
				}
				geometry::NotchedOutline notched = geometry::notchOutline(outlines.regions[region], cuts);
				// The cap is whole over a notch that stops under a head (section 5.5).
				std::vector<geometry::OutlineNotch> capCuts;
				// A notch the outline could not hold draws flat. The plans are this drawer's own copy, and changing
				// one here reaches everything that reads it: a notch is on one segment, a segment stands in one
				// region, and only that region's drawer draws the notch. The gaps the outlines were cut with came
				// from the plans before any drawer ran, so a wall cut through keeps its gap whatever its notch's
				// form becomes here.
				for (std::size_t cut = 0; cut < cuts.size(); ++cut) {
					if (notched.placed[cut] == 0) {
						plans[cutNotches[cut]].form = NotchForm::Flush;
						flushed.push_back(shape.notches[cutNotches[cut]].opening);
					} else if (plans[cutNotches[cut]].reachesTheCap()) {
						capCuts.push_back(cuts[cut]);
					}
				}
				for (std::vector<geometry::RegionEdge>& loop : notched.loops) {
					for (geometry::RegionEdge& edge : loop) {
						if (edge.notch != geometry::kNoNotch) {
							edge.notch = cutNotches[edge.notch];
						}
					}
				}
				strokeMinimumMeters = static_cast<double>(build.config.outlineMinimumPixels) / density;
				if (!build.config.holdsLines(build.pixelsPerMeter)) {
					std::int64_t thinnestMm = std::numeric_limits<std::int64_t>::max();
					for (const std::size_t member : standing) {
						thinnestMm = std::min(thinnestMm, 2 * shape.geometrySegments[member].halfThicknessMm);
					}
					strokeMaximumMeters =
						static_cast<double>(build.config.walls.strokeWallFraction) * static_cast<double>(thinnestMm) * 0.001;
				}
				if (how.pieceOf != nullptr) {
					strokeMaximumMeters = how.pieceOf->strokeMaximumMeters;
				}
				featherMeters = 1.0 / density;
				if (!inset(notched.loops, true)) {
					return false;
				}
				if (how.wireframe) {
					drawWireframe();
					drawBlueprintOpenings();
					return true;
				}
				collectNotchSides();
				capColor = how.pieceOf != nullptr ? how.pieceOf->capColor : build.segmentColors[standing.front()];

				facedLoops = loops;
				drawFaces();
				const geometry::WallRegionOutlines& capOutlines = how.overHeads != nullptr ? *how.overHeads : outlines;
				if (capCuts.size() != cuts.size() &&
					!inset(geometry::notchOutline(capOutlines.regions[region], capCuts).loops, false)) {
					return false;
				}
				out.beginPhase(Phase::Cap);
				drawCap();
				out.beginPhase(Phase::OneColor);
				drawHighlight();
				out.beginPhase(Phase::Openings);
				drawOpenings();
				drawStrokes();
				out.beginPhase(Phase::BlueprintLines);
				drawBlueprintOpenings();
				return true;
			}

		  private:
			/// The colour of the region's face over a point of the ground, facing `outward`: that of the wall its edge names, the
			/// first of a run of walls in line (wallPrism joins them), whichever wall of the run the point is on.
			[[nodiscard]] std::optional<cedar::Color> regionsFaceAt(glm::dvec2 groundMm, glm::dvec2 outward) const {
				constexpr double kSameWay = 0.99;
				for (const std::vector<geometry::RegionEdge>& loop : facedLoops) {
					for (const geometry::RegionEdge& candidate : loop) {
						const glm::dvec2 normal = outwardNormal(candidate.from, candidate.to);
						if (candidate.kind != geometry::RegionEdgeKind::Wall || glm::dot(normal, outward) < kSameWay) {
							continue;
						}
						const glm::dvec2 reach = toDouble(candidate.to) - toDouble(candidate.from);
						const glm::dvec2 offset = groundMm - toDouble(candidate.from);
						const double	 along = glm::dot(offset, reach) / glm::length(reach);
						if (std::abs(glm::dot(offset, normal)) <= geometry::kFaceWithinMm && along >= -geometry::kFaceWithinMm &&
							along <= glm::length(reach) + geometry::kFaceWithinMm) {
							return build.segmentColors[candidate.index];
						}
					}
				}
				return std::nullopt;
			}

			/// The colour of a wall's face over a point of the ground: where these walls are a piece of a region, that
			/// region's there, and the wall's own where it has none.
			[[nodiscard]] cedar::Color faceColorAt(std::size_t segment, glm::dvec2 groundMm, glm::dvec2 outward) const {
				if (how.pieceOf != nullptr) {
					if (const std::optional<cedar::Color> color = how.pieceOf->regionsFaceAt(groundMm, outward)) {
						return *color;
					}
				}
				return build.segmentColors[segment];
			}

			[[nodiscard]] bool standsHere(std::size_t segment) const { return std::binary_search(standing.begin(), standing.end(), segment); }

			/// The prism of `outline`, whose edges are its loops from here on, and its faces where they are drawn from it.
			/// False when it is a defect.
			[[nodiscard]] bool inset(std::vector<std::vector<geometry::RegionEdge>> outline, bool hasFaces) {
				WallPrism standingPrism = wallPrism(build.shape, std::move(outline), taperMm, liftMeters, faceMinimum);
				if (hasFaces) {
					faceRings = wallFaces(standingPrism);
				}
				loops = std::move(standingPrism.loops);
				insetsMm = std::move(standingPrism.insetsMm);
				segmentInsetMm = std::move(standingPrism.segmentInsetMm);
				prism = std::move(standingPrism.outline);
				work.booleanPoints += prism.booleanPoints;
				return prism.simple;
			}

			/// Each cut notch's two faces, read from the jambs the outline holds: a jamb leaves a face's line at the
			/// clear width's first end on that face and comes back to it at the last. A jamb of a wall cut through
			/// runs from one face to the other and is an end of both.
			void collectNotchSides() {
				const construction::WallGraphShape& shape = build.shape;
				std::map<std::pair<std::size_t, bool>, NotchSide> found;
				for (std::size_t loopIndex = 0; loopIndex < loops.size(); ++loopIndex) {
					const std::vector<geometry::RegionEdge>& loop = loops[loopIndex];
					const geometry::InsetLoop&				 capOf = prism.loops[loopIndex];
					for (std::size_t edge = 0; edge < loop.size(); ++edge) {
						if (loop[edge].kind != geometry::RegionEdgeKind::Jamb) {
							continue;
						}
						const construction::WallNotchSpec& notch = shape.notches[loop[edge].notch];
						const glm::dvec2				   centre = toDouble(notch.from);
						const glm::dvec2				   run = toDouble(notch.to) - centre;
						const glm::dvec2				   left = glm::dvec2{-run.y, run.x} / glm::length(run);
						const auto						   acrossOf = [&](Vec2i64 point) { return glm::dot(toDouble(point) - centre, left); };
						const auto sideAt = [&](Vec2i64 point) -> NotchSide& {
							const bool onLeft = acrossOf(point) > 0.0;
							NotchSide& side = found[{loop[edge].notch, onLeft}];
							side.notch = loop[edge].notch;
							side.inward = onLeft ? -left : left;
							side.depthMm = static_cast<double>(notch.wallHalfMm - notch.openingHalfMm);
							return side;
						};
						// Where the leaf meets a jamb that crosses the whole wall: the notch's depth in from the face, and
						// at the cap's height as far along the wall as the jamb has leant.
						const auto leafOn = [](const NotchSide& side, Vec2i64 end, Vec2i64 capEnd, Vec2i64& leaf, Vec2i64& leafCap) {
							const glm::dvec2 back = toDouble(end) + side.inward * side.depthMm;
							const glm::dvec2 lean = toDouble(capEnd) - toDouble(end);
							const glm::dvec2 top = back + lean - side.inward * glm::dot(lean, side.inward);
							leaf = {std::llround(back.x), std::llround(back.y)};
							leafCap = {std::llround(top.x), std::llround(top.y)};
						};
						// A jamb's end is on a face where the edge beside it there is the wall's and not the leaf's: read
						// from the outline's order, which no rounding moves.
						const bool leaves = loop[(edge + loop.size() - 1) % loop.size()].kind != geometry::RegionEdgeKind::Leaf;
						const bool returns = loop[(edge + 1) % loop.size()].kind != geometry::RegionEdgeKind::Leaf;
						if (leaves) {
							NotchSide& side = sideAt(loop[edge].from);
							side.from = loop[edge].from;
							side.capFrom = capOf.capFrom[edge];
							side.jambInsetFromMm = static_cast<double>(insetsMm[loopIndex][edge]);
							side.wallInsetMm = static_cast<double>(insetsMm[loopIndex][(edge + loop.size() - 1) % loop.size()]);
							side.hasFrom = true;
							if (returns) {
								leafOn(side, side.from, side.capFrom, side.leafFrom, side.leafCapFrom);
							} else {
								side.leafFrom = loop[edge].to;
								side.leafCapFrom = capOf.capTo[edge];
							}
						}
						if (returns) {
							NotchSide& side = sideAt(loop[edge].to);
							side.to = loop[edge].to;
							side.capTo = capOf.capTo[edge];
							side.jambInsetToMm = static_cast<double>(insetsMm[loopIndex][edge]);
							side.hasTo = true;
							if (leaves) {
								leafOn(side, side.to, side.capTo, side.leafTo, side.leafCapTo);
							} else {
								side.leafTo = loop[edge].from;
								side.leafCapTo = capOf.capFrom[edge];
							}
						}
					}
				}
				for (const auto& [key, side] : found) {
					if (side.hasFrom && side.hasTo) {
						sides.push_back(side);
					}
				}
			}

			/// Whether a face with outward normal `normal` and inset `insetMm` shows (sections 5.4 and 7.5).
			[[nodiscard]] bool faceShows(glm::dvec2 normal, double insetMm) const {
				return (insetMm > 0.0 || straightFacesShow) && insetMm * 0.001 + liftMeters * normal.y > kNoWidthMeters;
			}

			[[nodiscard]] float toneOf(glm::dvec2 normal) const {
				return assets::faceTone({static_cast<float>(normal.x), static_cast<float>(normal.y)}, build.config);
			}

			[[nodiscard]] OpeningLook openingLookOf(std::size_t notch) const {
				return {
					.kind = build.openings[notch].window ? OpeningKind::Window : OpeningKind::Door,
					.color = build.openings[notch].color,
					.alpha = 1.0F,
					.outlineWidthPixels = build.openingStyle.outlineWidthBuilt,
				};
			}

			/// When what is drawn of a built opening is: a window's always, a door's while it shows shut.
			[[nodiscard]] DoorTag tagOfOpening(std::size_t notch) const { return build.openings[notch].window ? kAlways : tagOf(notch, false); }

			/// A point of a notch at a height: on the line from its place on the ground to its place at the cap.
			[[nodiscard]] static geometry::RaisedPoint notchPoint(Vec2i64 base, Vec2i64 cap, double raise) {
				const glm::dvec2 point = toDouble(base) + (toDouble(cap) - toDouble(base)) * raise;
				return {.point = {std::llround(point.x), std::llround(point.y)}, .raise = raise};
			}

			/// Sections 5.4 and 5.5: what stands in each cut notch between its sill and its head. The leaf or glass at
			/// its back with its elevation, the wall's top under a sill, a jamb at each end, and the wall's own face
			/// under the sill and over the head.
			void appendNotchFaces(std::vector<FaceDraw>& faces) {
				const std::size_t wallFaces = faces.size();
				for (const NotchSide& side : sides) {
					const NotchPlan&   plan = plans[side.notch];
					const bool		   clear = plan.form == NotchForm::Clear;
					const cedar::Color wallColor = build.segmentColors[plan.segment];
					const glm::dvec2   along = glm::normalize(toDouble(side.to) - toDouble(side.from));
					const glm::dvec2   outward = -side.inward;
					const double	   low = plan.from;
					const double	   high = plan.to;
					const auto		   push = [&](std::vector<geometry::RaisedPoint> ring, cedar::Color color) -> FaceDraw& {
						FaceDraw face;
						face.southMm = static_cast<double>(std::numeric_limits<std::int64_t>::lowest());
						for (const geometry::RaisedPoint& point : ring) {
							face.southMm = std::max(face.southMm, static_cast<double>(point.point.y));
						}
						face.color = color;
						face.rings.push_back(std::move(ring));
						faces.push_back(std::move(face));
						return faces.back();
					};
					// The wall's face leans from each end of the clear width to the cap's point over it, in with the
					// wall's inset and back with the jamb's; the notch's back widens under the leaning jambs.
					const auto wallFrom = [&](double raise) { return notchPoint(side.from, side.capFrom, raise); };
					const auto wallTo = [&](double raise) { return notchPoint(side.to, side.capTo, raise); };
					const auto backFrom = [&](double raise) { return notchPoint(side.leafFrom, side.leafCapFrom, raise); };
					const auto backTo = [&](double raise) { return notchPoint(side.leafTo, side.leafCapTo, raise); };

					if (!clear && faceShows(outward, 0.0)) {
						const float tone = toneOf(outward);
						FaceDraw&	leaf = push({backFrom(low), backTo(low), backTo(high), backFrom(high)}, toned(build.openings[side.notch].color, tone));
						// The leaf or glass itself stands straight over the clear width.
						const std::array<glm::vec2, 4> upright{
							onScreen(toDouble(side.leafFrom), build.shape.origin, liftMeters * low),
							onScreen(toDouble(side.leafTo), build.shape.origin, liftMeters * low),
							onScreen(toDouble(side.leafTo), build.shape.origin, liftMeters * high),
							onScreen(toDouble(side.leafFrom), build.shape.origin, liftMeters * high),
						};
						leaf.overlayPlane = planeOfFace(upright, low, high);
						leaf.tag = tagOfOpening(side.notch);
						appendOpeningElevation(
							{.face = upright,
							 .look = openingLookOf(side.notch),
							 .style = build.openingStyle,
							 .tone = tone,
							 .pixelsPerMeter = build.pixelsPerMeter},
							leaf.overlay
						);
					}
					if (low > 0.0 && side.depthMm > side.wallInsetMm * low) {
						push({wallFrom(low), wallTo(low), backTo(low), backFrom(low)}, wallColor);
					}
					if (clear) {
						// One jamb from face to face, drawn from the face it leaves: the other end of it is the other face's.
						const auto across = std::find_if(sides.begin(), sides.end(), [&](const NotchSide& other) {
							return other.notch == side.notch && &other != &side;
						});
						if (across != sides.end() && faceShows(along, side.jambInsetFromMm)) {
							push(
								{wallFrom(low), notchPoint(across->to, across->capTo, low), notchPoint(across->to, across->capTo, high), wallFrom(high)},
								toned(wallColor, toneOf(along))
							);
						}
					} else if (faceShows(along, side.jambInsetFromMm)) {
						push({wallFrom(low), backFrom(low), backFrom(high), wallFrom(high)}, toned(wallColor, toneOf(along)));
					}
					if (!clear && faceShows(-along, side.jambInsetToMm)) {
						push({backTo(low), wallTo(low), wallTo(high), backTo(high)}, toned(wallColor, toneOf(-along)));
					}
					if (faceShows(outward, side.wallInsetMm)) {
						const cedar::Color faceColor =
							toned(faceColorAt(plan.segment, (toDouble(side.from) + toDouble(side.to)) * 0.5, outward), toneOf(outward));
						if (low > 0.0) {
							push({wallFrom(0.0), wallTo(0.0), wallTo(low), wallFrom(low)}, faceColor);
						}
						if (high < 1.0) {
							push({wallFrom(high), wallTo(high), wallTo(1.0), wallFrom(1.0)}, faceColor);
						}
					}
					// The wall's faces either side of the notch take the points a sill or a head puts on the lines they
					// share with it, so the silhouette's union finds no sliver between them.
					std::vector<double> between;
					for (const double raise : {low, high}) {
						if (raise > 0.0 && raise < 1.0) {
							between.push_back(raise);
						}
					}
					if (between.empty()) {
						continue;
					}
					for (const auto& [base, cap] : {std::pair{side.from, side.capFrom}, std::pair{side.to, side.capTo}}) {
						for (std::size_t face = 0; face < wallFaces; ++face) {
							for (std::vector<geometry::RaisedPoint>& ring : faces[face].rings) {
								for (std::size_t index = 0; index < ring.size(); ++index) {
									const geometry::RaisedPoint& first = ring[index];
									const geometry::RaisedPoint& second = ring[(index + 1) % ring.size()];
									const bool up = first.point == base && first.raise <= 0.0 && second.point == cap && second.raise >= 1.0;
									const bool down = first.point == cap && first.raise >= 1.0 && second.point == base && second.raise <= 0.0;
									if (!up && !down) {
										continue;
									}
									std::vector<geometry::RaisedPoint> added;
									for (const double raise : between) {
										added.push_back(notchPoint(base, cap, raise));
									}
									if (down) {
										std::reverse(added.begin(), added.end());
									}
									ring.insert(ring.begin() + static_cast<std::ptrdiff_t>(index) + 1, added.begin(), added.end());
									break;
								}
							}
						}
					}
				}
			}

			/// A wall's face under an opening: the clear width's two ends on the face's line, the face's outward
			/// normal and inset, and the largest plan y of the outline edge the face stands on.
			struct FaceUnder {
				glm::dvec2 from{0.0};
				glm::dvec2 to{0.0};
				glm::dvec2 outward{0.0};
				double	   insetMm = 0.0;
				double	   southMm = 0.0;
			};

			/// The faces of its wall that an opening with no cut notch lies on, those that show.
			[[nodiscard]] std::vector<FaceUnder> facesUnder(const construction::WallNotchSpec& notch) const {
				std::vector<FaceUnder> under;
				const glm::dvec2	   spanFrom = toDouble(notch.from);
				const glm::dvec2	   spanTo = toDouble(notch.to);
				const glm::dvec2	   run = spanTo - spanFrom;
				const glm::dvec2	   left = glm::dvec2{-run.y, run.x} / glm::length(run);
				const auto			   wallHalf = static_cast<double>(notch.wallHalfMm);
				for (const double sign : {1.0, -1.0}) {
					FaceUnder face;
					face.outward = left * sign;
					bool found = false;
					for (std::size_t loopIndex = 0; loopIndex < loops.size() && !found; ++loopIndex) {
						for (std::size_t edge = 0; edge < loops[loopIndex].size() && !found; ++edge) {
							const geometry::RegionEdge& candidate = loops[loopIndex][edge];
							// Any wall edge of the region, not only one that names the notch's segment: the loops
							// are joined, and a face that runs on along a wall in line carries the first wall's
							// segment. So another wall's face can be taken, and only when it lies within
							// geometry::kFaceWithinMm of this wall's, faces the same way, and holds both feet: there
							// the two draw as one face, and what is drawn on it is drawn where this wall's face is.
							if (candidate.kind != geometry::RegionEdgeKind::Wall) {
								continue;
							}
							const glm::dvec2 start = toDouble(candidate.from);
							const glm::dvec2 reach = toDouble(candidate.to) - start;
							const double	 length = glm::length(reach);
							if (length <= 0.0) {
								continue;
							}
							// The span's end on the edge's own line, where the edge is this face: its line passes the
							// centreline point at the wall's half thickness on this side, within the edge's length.
							// Measured as the notch's own search measures it (geometry::notchOutline): the whole
							// distance to the edge's line, so a long wall's face is found as a short one's is and the
							// wall's end, square to the face, never is; and within geometry::kFaceWithinMm, which
							// holds a face that ends at a junction's corner or at another opening's notch.
							const auto footOnTheFace = [&](glm::dvec2 centre) -> std::optional<glm::dvec2> {
								const double	 along = glm::dot(centre - start, reach) / length;
								const glm::dvec2 foot = start + reach * (along / length);
								const bool		 onThisFace =
									  glm::dot(foot - centre, face.outward) > 0.0 &&
									  std::abs(glm::length(foot - centre) - wallHalf) <= geometry::kFaceWithinMm;
								return onThisFace && along >= -geometry::kFaceWithinMm && along <= length + geometry::kFaceWithinMm
										   ? std::optional<glm::dvec2>(foot)
										   : std::nullopt;
							};
							const std::optional<glm::dvec2> footFrom = footOnTheFace(spanFrom);
							const std::optional<glm::dvec2> footTo = footOnTheFace(spanTo);
							if (footFrom.has_value() && footTo.has_value() && glm::dot(outwardNormal(candidate.from, candidate.to), face.outward) > 0.0) {
								face.from = *footFrom;
								face.to = *footTo;
								face.insetMm = static_cast<double>(insetsMm[loopIndex][edge]);
								face.southMm = static_cast<double>(std::max(candidate.from.y, candidate.to.y));
								found = true;
							}
						}
					}
					if (found && faceShows(face.outward, face.insetMm)) {
						under.push_back(face);
					}
				}
				return under;
			}

			/// The opening on a face between two heights, on the screen: its base, then its top back again.
			[[nodiscard]] std::array<glm::vec2, 4> onFace(const FaceUnder& face, double low, double high) const {
				const glm::dvec2 lean = -face.outward * face.insetMm;
				return {
					onScreen(face.from + lean * low, build.shape.origin, liftMeters * low),
					onScreen(face.to + lean * low, build.shape.origin, liftMeters * low),
					onScreen(face.to + lean * high, build.shape.origin, liftMeters * high),
					onScreen(face.from + lean * high, build.shape.origin, liftMeters * high),
				};
			}

			/// The plane of a face on the screen as onFace gives it, its base `low` of the way up the lift and its top `high`.
			[[nodiscard]] LiftPlane planeOfFace(const std::array<glm::vec2, 4>& face, double low, double high) const {
				const std::array<double, 4> lifts{liftMeters * low, liftMeters * low, liftMeters * high, liftMeters * high};
				return planeThrough(face, lifts);
			}

			/// Section 7.4: a built opening with no cut notch draws its elevation flush on each face that shows.
			void appendFlushElevations(std::vector<FaceDraw>& faces) {
				const construction::WallGraphShape& shape = build.shape;
				for (std::size_t index = 0; index < shape.notches.size(); ++index) {
					const NotchPlan& plan = plans[index];
					if (!shape.notches[index].built || plan.form != NotchForm::Flush || !standsHere(plan.segment)) {
						continue;
					}
					for (const FaceUnder& under : facesUnder(shape.notches[index])) {
						FaceDraw face;
						face.southMm = under.southMm;
						const std::array<glm::vec2, 4> onIt = onFace(under, plan.from, plan.to);
						face.overlayPlane = planeOfFace(onIt, plan.from, plan.to);
						face.tag = tagOfOpening(index);
						appendOpeningElevation(
							{.face = onIt,
							 .look = openingLookOf(index),
							 .style = build.openingStyle,
							 .tone = toneOf(under.outward),
							 .pixelsPerMeter = build.pixelsPerMeter},
							face.overlay
						);
						faces.push_back(std::move(face));
					}
				}
			}

			[[nodiscard]] glm::vec2 raised(const geometry::RaisedPoint& point) const {
				return onScreen(toDouble(point.point), build.shape.origin, liftMeters * point.raise);
			}

			/// Section 5.6: how far up a seam's face starts, as a share of this region's height: the height of the wall
			/// across it. 1 or more where that wall is as tall, and the seam has no face.
			[[nodiscard]] double stepFrom(const geometry::RegionEdge& seam) const {
				const double across = static_cast<double>(forms.heightSteps[seam.across]) / static_cast<double>(build.fullHeightSteps);
				return across / how.heightFraction;
			}

			/// The part of an upright face's ring `from` of the way up and over, cut level across it.
			[[nodiscard]] static std::vector<geometry::RaisedPoint> raisedFrom(const std::vector<geometry::RaisedPoint>& ring, double from) {
				std::vector<geometry::RaisedPoint> above;
				for (std::size_t index = 0; index < ring.size(); ++index) {
					const geometry::RaisedPoint& first = ring[index];
					const geometry::RaisedPoint& second = ring[(index + 1) % ring.size()];
					if (first.raise >= from) {
						above.push_back(first);
					}
					if ((first.raise < from) != (second.raise < from)) {
						const double	 share = (from - first.raise) / (second.raise - first.raise);
						const glm::dvec2 point = toDouble(first.point) + (toDouble(second.point) - toDouble(first.point)) * share;
						above.push_back({.point = {std::llround(point.x), std::llround(point.y)}, .raise = from});
					}
				}
				return above.size() >= 3 ? above : std::vector<geometry::RaisedPoint>{};
			}

			/// Sections 5.4 and 5.6: the faces of the region's outline that show, each on its edge: a wall's face leaning
			/// in to the cap, an end's standing straight, and at a seam with a lower wall the step up from that wall's
			/// height. A wireframe is of the walls built, all one height, so it has no step.
			[[nodiscard]] std::vector<FaceDraw> standingFaces() const {
				std::vector<FaceDraw> faces;
				const double		  density = static_cast<double>(build.pixelsPerMeter);
				const double		  facePixels = static_cast<double>(build.config.walls.faceMinimumPixels);
				for (std::size_t loopIndex = 0; loopIndex < prism.loops.size(); ++loopIndex) {
					const geometry::InsetLoop& loop = prism.loops[loopIndex];
					for (std::size_t edge = 0; edge < loop.base.size(); ++edge) {
						const geometry::RegionEdge& source = loops[loopIndex][edge];
						const auto					insetMm = static_cast<double>(insetsMm[loopIndex][edge]);
						const bool					straight = insetMm <= 0.0;
						const Vec2i64				from = loop.base[edge];
						const Vec2i64				to = loop.base[(edge + 1) % loop.base.size()];
						const glm::dvec2			normal = outwardNormal(from, to);
						// A notch's jambs and its leaf are drawn between its sill and its head (appendNotchFaces).
						if (source.kind == geometry::RegionEdgeKind::Jamb || source.kind == geometry::RegionEdgeKind::Leaf) {
							continue;
						}
						double lowest = 0.0;
						if (source.kind == geometry::RegionEdgeKind::Seam) {
							lowest = how.wireframe ? 1.0 : stepFrom(source);
							// Its least height is a face's least width, on whole millimetres as a straight face's is.
							const double rise = liftMeters * (1.0 - lowest);
							if (!straight || lowest >= 1.0 || static_cast<double>(std::llround(rise * 1000.0)) * density < facePixels * 1000.0 ||
								rise * normal.y <= kNoWidthMeters) {
								continue;
							}
						} else if ((straight && !straightFacesShow) || insetMm * 0.001 + liftMeters * normal.y <= kNoWidthMeters) {
							continue;
						}
						FaceDraw face;
						face.southMm = static_cast<double>(std::max(from.y, to.y));
						const float tone = assets::faceTone({static_cast<float>(normal.x), static_cast<float>(normal.y)}, build.config);
						// A piece of a region is seen only beside its doorway, so its colour is the region's at that end.
						glm::dvec2 seenAt = toDouble(from);
						if (how.pieceOf != nullptr) {
							const construction::WallNotchSpec& doorway = build.shape.notches.front();
							const glm::dvec2				   middle = (toDouble(doorway.from) + toDouble(doorway.to)) * 0.5;
							seenAt = glm::distance(toDouble(from), middle) < glm::distance(toDouble(to), middle) ? toDouble(from) : toDouble(to);
						}
						face.color = toned(faceColorAt(source.index, seenAt, normal), tone);
						if (straight && lowest > 0.0) {
							for (const std::vector<geometry::RaisedPoint>& ring : prism.upright[loopIndex][edge]) {
								std::vector<geometry::RaisedPoint> above = raisedFrom(ring, lowest);
								if (!above.empty()) {
									face.rings.push_back(std::move(above));
								}
							}
						} else {
							face.rings = faceRings[loopIndex][edge];
						}
						if (!face.rings.empty()) {
							faces.push_back(std::move(face));
						}
					}
				}
				return faces;
			}

			/// The blueprint's line along `points` on the screen, into this drawer's mesh.
			void appendBlueprintLine(std::span<const glm::vec2> points, bool closed, const LiftPlane& plane) {
				appendBlueprintStroke(build, points, closed, plane, out);
			}

			/// Section 7.8: the walls' wireframe. Every cap ring, and of each face that would show its foot and the
			/// lines up its ends: its edge along the cap is the cap ring's, and a line two faces share is drawn once.
			void drawWireframe() {
				std::set<std::pair<std::int64_t, std::int64_t>> onCap;
				for (const geometry::Ring& ring : prism.cap) {
					for (const Vec2i64 point : ring) {
						onCap.insert({point.x, point.y});
					}
					appendBlueprintLine(lifted(ring), true, levelAt(liftMeters));
				}
				// An edge by its two ends on the ground and whether each is up at the cap, whichever way it runs.
				using End = std::tuple<std::int64_t, std::int64_t, bool>;
				std::set<std::pair<End, End>> drawn;
				const auto					  endOf = [&](const geometry::RaisedPoint& point) {
					   return End{point.point.x, point.point.y, point.raise >= 0.5 && onCap.contains({point.point.x, point.point.y})};
				};
				std::vector<glm::vec2> screen;
				std::vector<double>	   lifts;
				std::vector<char>	   wanted;
				std::vector<glm::vec2> line;
				for (const FaceDraw& face : standingFaces()) {
					for (const std::vector<geometry::RaisedPoint>& ring : face.rings) {
						const std::size_t count = ring.size();
						screen.clear();
						lifts.clear();
						wanted.assign(count, 0);
						std::size_t first = count;
						for (std::size_t edge = 0; edge < count; ++edge) {
							screen.push_back(raised(ring[edge]));
							lifts.push_back(liftMeters * ring[edge].raise);
							const End  from = endOf(ring[edge]);
							const End  to = endOf(ring[(edge + 1) % count]);
							const bool alongCap = std::get<2>(from) && std::get<2>(to);
							wanted[edge] = !alongCap && drawn.insert(std::minmax(from, to)).second ? 1 : 0;
							if (wanted[edge] == 0 && first == count) {
								first = edge;
							}
						}
						const LiftPlane plane = planeThrough(screen, lifts);
						if (first == count) {
							appendBlueprintLine(screen, true, plane); // a face that nowhere reaches the cap: its whole outline
							continue;
						}
						// Each run of its edges still to draw is one line, from the edge after one not drawn.
						line.clear();
						for (std::size_t step = 1; step <= count; ++step) {
							const std::size_t edge = (first + step) % count;
							if (wanted[edge] != 0) {
								if (line.empty()) {
									line.push_back(screen[edge]);
								}
								line.push_back(screen[(edge + 1) % count]);
							} else if (!line.empty()) {
								appendBlueprintLine(line, false, plane);
								line.clear();
							}
						}
					}
				}
			}

			void drawFaces() {
				std::vector<FaceDraw> faces = standingFaces();
				appendNotchFaces(faces);
				appendFlushElevations(faces);
				std::stable_sort(faces.begin(), faces.end(), [](const FaceDraw& first, const FaceDraw& second) { return first.southMm < second.southMm; });

				// Section 7.9: where two faces share an edge, the one painted later ramps out over the other. An edge is
				// named by its two ends on the ground and how far up each is, which both its faces hold alike.
				struct SeamSide {
					std::size_t face = 0;
					std::size_t ring = 0;
					std::size_t edge = 0;
				};
				using SeamKey = std::array<std::int64_t, 6>;
				static constexpr double kRaiseSteps = 4096.0;
				const auto				keyOf = [](const geometry::RaisedPoint& from, const geometry::RaisedPoint& to) {
					 return SeamKey{
						 from.point.x,
						 from.point.y,
						 std::llround(from.raise * kRaiseSteps),
						 to.point.x,
						 to.point.y,
						 std::llround(to.raise * kRaiseSteps)
					 };
				};
				std::map<SeamKey, SeamSide> sides;
				for (std::size_t face = 0; face < faces.size(); ++face) {
					for (std::size_t ring = 0; ring < faces[face].rings.size(); ++ring) {
						const std::vector<geometry::RaisedPoint>& points = faces[face].rings[ring];
						for (std::size_t edge = 0; edge < points.size(); ++edge) {
							sides.emplace(keyOf(points[edge], points[(edge + 1) % points.size()]), SeamSide{face, ring, edge});
						}
					}
				}
				// Section 8.2: a face's triangles go to the strip its ground lies in, so each ring keeps the plane that
				// takes its screen points back down.
				std::vector<std::vector<LiftPlane>> planes(faces.size());
				std::vector<double>					lifts;
				for (std::size_t face = 0; face < faces.size(); ++face) {
					for (const std::vector<geometry::RaisedPoint>& points : faces[face].rings) {
						std::vector<glm::vec2> ring;
						lifts.clear();
						for (const geometry::RaisedPoint& point : points) {
							ring.push_back(raised(point));
							lifts.push_back(liftMeters * point.raise);
						}
						planes[face].push_back(planeThrough(ring, lifts));
						for (std::size_t edge = 0; edge < ring.size(); ++edge) {
							const std::size_t next = (edge + 1) % ring.size();
							silhouetteSources.push_back({.from = ring[edge], .to = ring[next], .fromLift = lifts[edge], .toLift = lifts[next]});
						}
						visibleFaces.push_back(std::move(ring));
					}
				}
				for (std::size_t face = 0; face < faces.size(); ++face) {
					// Its fill and its ramps are one colour, its rings side by side; an elevation is several.
					out.beginPhase(Phase::OneColor);
					out.beginDoor(faces[face].tag);
					for (std::size_t ringIndex = 0; ringIndex < faces[face].rings.size(); ++ringIndex) {
						std::vector<glm::vec2> ring;
						for (const geometry::RaisedPoint& point : faces[face].rings[ringIndex]) {
							ring.push_back(raised(point));
						}
						out.use(planes[face][ringIndex]);
						appendFill(std::span<const std::vector<glm::vec2>>(&ring, 1), faces[face].color, out);
					}
					if (!faces[face].overlay.indices.empty()) {
						out.beginPhase(Phase::Elevation);
						out.use(faces[face].overlayPlane);
						out.append(faces[face].overlay, faces[face].color);
						out.beginPhase(Phase::OneColor);
					}
					out.beginDoor(kAlways);
					for (const std::vector<geometry::RaisedPoint>& points : faces[face].rings) {
						for (std::size_t edge = 0; edge < points.size(); ++edge) {
							const geometry::RaisedPoint& from = points[edge];
							const geometry::RaisedPoint& to = points[(edge + 1) % points.size()];
							const auto					 other = sides.find(keyOf(to, from));
							if (other == sides.end() || other->second.face >= face ||
								sameColor(faces[other->second.face].color, faces[face].color)) {
								continue;
							}
							// The other face's ring runs the edge the other way: its point before the edge is beside
							// `to`, its point after beside `from`.
							const std::vector<geometry::RaisedPoint>& neighbour = faces[other->second.face].rings[other->second.ring];
							const std::size_t						  count = neighbour.size();
							out.use(planes[other->second.face][other->second.ring]); // the ramp lies on the face beside the seam
							appendSeamRamp(
								{raised(from), raised(to)},
								raised(neighbour[(other->second.edge + 2) % count]),
								raised(neighbour[(other->second.edge + count - 1) % count]),
								faces[face].color
							);
						}
					}
				}
			}

			/// A ramp a feather wide from `seam` at `color` out to nothing over the face beside it, whose ring leaves the
			/// seam's two ends toward `besideFrom` and `besideTo`: the ramp's ends run along those edges, so it stays on
			/// that face.
			void appendSeamRamp(const std::array<glm::vec2, 2>& seam, glm::vec2 besideFrom, glm::vec2 besideTo, cedar::Color color) {
				const glm::dvec2 from = seam[0];
				const glm::dvec2 to = seam[1];
				const double	 length = glm::length(to - from);
				if (length <= kNoWidthMeters) {
					return;
				}
				const glm::dvec2 along = (to - from) / length;
				const auto		 reach = [&](glm::dvec2 at, glm::dvec2 beside) -> std::optional<glm::dvec2> {
					  const glm::dvec2 toward = beside - at;
					  const double	   room = glm::length(toward);
					  if (room <= kNoWidthMeters) {
						  return std::nullopt;
					  }
					  const double sine = std::abs(toward.x * along.y - toward.y * along.x) / room;
					  const double distance =
						  featherMeters * std::min(static_cast<double>(assets::kFeatherMitreLimit), 1.0 / std::max(sine, 1.0e-9));
					  return at + toward * (std::min(distance, room) / room);
				};
				const std::optional<glm::dvec2> farFrom = reach(from, besideFrom);
				const std::optional<glm::dvec2> farTo = reach(to, besideTo);
				if (!farFrom.has_value() || !farTo.has_value() || glm::dot(*farTo - *farFrom, along) <= 0.0) {
					return;
				}
				const cedar::Color clear{color.r, color.g, color.b, 0.0F};
				const std::uint32_t		first = out.add(seam[0], color);
				out.add(seam[1], color);
				out.add(glm::vec2(*farTo), clear);
				out.add(glm::vec2(*farFrom), clear);
				for (const std::uint32_t offset : {0U, 1U, 2U, 0U, 2U, 3U}) {
					out.indices.push_back(first + offset);
				}
			}

			[[nodiscard]] std::vector<glm::vec2> lifted(const geometry::Ring& ring) const {
				std::vector<glm::vec2> screen;
				screen.reserve(ring.size());
				for (const Vec2i64 point : ring) {
					screen.push_back(onScreen(toDouble(point), build.shape.origin, liftMeters));
				}
				return screen;
			}

			void drawCap() {
				for (const geometry::Ring& ring : prism.cap) {
					capRings.push_back(lifted(ring));
					const std::vector<glm::vec2>& screen = capRings.back();
					for (std::size_t edge = 0; edge < screen.size(); ++edge) {
						silhouetteSources.push_back(
							{.from = screen[edge], .to = screen[(edge + 1) % screen.size()], .fromLift = liftMeters, .toLift = liftMeters}
						);
					}
				}
				capMesh = filled(capRings);
				out.use(levelAt(liftMeters));
				out.append(capMesh, capColor);
			}

			/// Section 7.3: a band on each cap edge facing the light, a fraction of the cap's width in from it, clipped to
			/// the cap. Each strip of a band is cut against the cap's own triangles near it, found through a tree over
			/// their boxes, so a band's cost does not grow with the region.
			void drawHighlight() {
				const assets::WallViewConfig& walls = build.config.walls;
				const double				  azimuth = static_cast<double>(build.config.lightAzimuthDegrees) * std::numbers::pi / 180.0;
				const glm::dvec2			  toLight{std::sin(azimuth), -std::cos(azimuth)};
				const cedar::Color		  color = lighten(capColor, walls.highlightLighten);
				const CapTriangles			  cap(capMesh);
				out.use(levelAt(liftMeters)); // on the cap
				// One strip of a band's profile (section 7.9): the two lines it lies between, by how far in from the cap
				// edge each is.
				struct Strip {
					glm::dvec2			edge{};	  // a point of the cap edge, on the screen
					glm::dvec2			inward{}; // across the band, a unit long
					assets::FeatherLine outer;
					assets::FeatherLine inner;
				};
				Strip					strip;
				std::vector<glm::dvec2> piece;
				std::vector<glm::dvec2> spare;
				// Coverage is linear across a strip, so a point takes it from how far in it lies.
				const auto colorAt = [&](glm::dvec2 point) {
					const double inMm = glm::dot(point - strip.edge, strip.inward) * 1000.0;
					const double across = std::clamp(
						(inMm - static_cast<double>(strip.outer.offset)) / static_cast<double>(strip.inner.offset - strip.outer.offset), 0.0, 1.0
					);
					const double coverage =
						static_cast<double>(strip.outer.coverage) + static_cast<double>(strip.inner.coverage - strip.outer.coverage) * across;
					return cedar::Color{color.r, color.g, color.b, color.a * static_cast<float>(coverage)};
				};
				// A convex polygon as a fan from its first corner, less the triangles with no area; a corner is added when a
				// triangle first needs it.
				const auto drawFan = [&](const std::vector<glm::dvec2>& polygon) {
					std::optional<std::uint32_t> first;
					std::size_t					 previousCorner = 0;
					std::uint32_t				 previous = 0;
					for (std::size_t index = 1; index + 1 < polygon.size(); ++index) {
						if (std::abs(crossOf(polygon[index] - polygon[0], polygon[index + 1] - polygon[0])) < kNoAreaSquareMeters) {
							continue;
						}
						if (!first.has_value()) {
							first = out.add(glm::vec2(polygon[0]), colorAt(polygon[0]));
						}
						const std::uint32_t from = previousCorner == index ? previous : out.add(glm::vec2(polygon[index]), colorAt(polygon[index]));
						previous = out.add(glm::vec2(polygon[index + 1]), colorAt(polygon[index + 1]));
						previousCorner = index + 1;
						out.indices.insert(out.indices.end(), {*first, from, previous});
					}
				};
				// A convex piece of a strip, on the screen, drawn where the cap's triangles hold it. What they hold is
				// joined back together before it's drawn, since a long wall with many openings has a cap of long thin
				// triangles, each across every piece beside it.
				std::vector<std::vector<glm::dvec2>> held;
				std::vector<glm::dvec2>				 part;
				const auto							 drawPiece = [&]() {
					held.clear();
					cap.tree.each(CapTriangles::boxOf(piece), [&](std::size_t triangle) {
						++work.highlightClips;
						part = piece;
						clipToTriangle(part, cap.triangles[triangle], spare);
						if (part.size() < 3) {
							return;
						}
						holdJoined(held, part);
					});
					for (const std::vector<glm::dvec2>& polygon : held) {
						drawFan(polygon);
					}
				};

				for (std::size_t loopIndex = 0; loopIndex < prism.loops.size(); ++loopIndex) {
					const geometry::InsetLoop& loop = prism.loops[loopIndex];
					const std::size_t		   count = loop.base.size();
					std::vector<std::size_t>   standing;
					for (std::size_t edge = 0; edge < count; ++edge) {
						if (loop.dropped[edge] == 0U && loop.capFrom[edge] != loop.capTo[edge]) {
							standing.push_back(edge);
						}
					}
					// The cap's width beside an edge: its wall's thickness less twice the edge's inset. A free end has no
					// inset of its own (section 5.3) and the cap behind it is as wide as along the wall, so it takes its
					// wall's inset and its band lies as far in as the bands on the wall's sides.
					const auto capWidthMm = [&](std::size_t edge) {
						const std::size_t  segment = loops[loopIndex][edge].index;
						const std::int64_t own = insetsMm[loopIndex][edge];
						const std::int64_t inset = own > 0 ? own : segmentInsetMm[segment];
						return 2.0 * static_cast<double>(build.shape.geometrySegments[segment].halfThicknessMm) - 2.0 * static_cast<double>(inset);
					};
					for (std::size_t place = 0; place < standing.size(); ++place) {
						const std::size_t edge = standing[place];
						if (loops[loopIndex][edge].kind == geometry::RegionEdgeKind::Seam) {
							continue;
						}
						const glm::dvec2 normal = outwardNormal(loop.base[edge], loop.base[(edge + 1) % count]);
						if (glm::dot(normal, toLight) <= 0.0) {
							continue;
						}
						const std::size_t previous = standing[(place + standing.size() - 1) % standing.size()];
						const std::size_t next = standing[(place + 1) % standing.size()];
						const double	  width = capWidthMm(edge);
						// A cap narrower than the least band has no line on it to draw: the band would be the whole cap
						// (section 7.5). Tested on whole millimetres against the pixel key, as the line's limit is.
						if (width <= 0.0 ||
							width * static_cast<double>(build.pixelsPerMeter) < static_cast<double>(build.config.outlineMinimumPixels) * 1000.0) {
							continue;
						}
						const auto bandLine = [&](std::size_t of, double offset) {
							const glm::dvec2 from = toDouble(loop.capFrom[of]);
							const glm::dvec2 direction = glm::normalize(toDouble(loop.capTo[of]) - from);
							const glm::dvec2 inward{-direction.y, direction.x};
							return std::make_pair(from + inward * offset, direction);
						};
						const auto end = [&](double offset, std::size_t neighbour, bool atStart) {
							const auto [point, direction] = bandLine(edge, offset);
							const auto [neighbourPoint, neighbourDirection] = bandLine(neighbour, offset);
							if (neighbour != edge) {
								if (const std::optional<glm::dvec2> at = meet(point, direction, neighbourPoint, neighbourDirection)) {
									return *at;
								}
							}
							const glm::dvec2 capEnd = toDouble(atStart ? loop.capFrom[edge] : loop.capTo[edge]);
							return point + direction * glm::dot(capEnd - point, direction);
						};
						// No narrower than the stroke minimum, about the same centre (section 7.5).
						const double bandWidth = std::max(static_cast<double>(walls.highlightWidthFraction) * width, strokeMinimumMeters * 1000.0);
						const double centre = static_cast<double>(walls.highlightInsetFraction) * width;
						const double nearOffset = std::max(centre - bandWidth / 2.0, 0.0);
						const double farOffset = nearOffset + bandWidth;
						// Each of the band's two long edges is a ramp a feather wide (section 7.9), but for a near edge on
						// the cap's own edge, which the top stroke draws. The band is the strips between its profile's
						// lines, each clipped to the cap, so no ramp spills past a narrow one.
						const assets::FeatherProfile profile = assets::featherProfile(
							static_cast<float>(nearOffset),
							static_cast<float>(farOffset),
							static_cast<float>(featherMeters * 1000.0),
							nearOffset > 0.0
						);
						const glm::dvec2 along = toDouble(loop.capTo[edge]) - toDouble(loop.capFrom[edge]);
						strip.inward = glm::normalize(glm::dvec2{-along.y, along.x});
						strip.edge = glm::dvec2(onScreen(toDouble(loop.capFrom[edge]), build.shape.origin, liftMeters));
						// The band's strips, decided before any is drawn, so an edge's band is drawn whole or not at all.
						std::vector<std::vector<glm::dvec2>> strips;
						for (std::size_t line = 0; line + 1 < profile.count; ++line) {
							const float				outerOffset = profile.lines[line].offset;
							const float				innerOffset = profile.lines[line + 1].offset;
							std::vector<glm::dvec2> corners{
								end(outerOffset, previous, true), end(outerOffset, next, false), end(innerOffset, next, false), end(innerOffset, previous, true)
							};
							// A line the two ends' mitres cross before they reach it ends the band, at a join as at a free end
							// (section 7.3): nothing lies past the outer line, and short of the inner one the strip stops at
							// the mitres' meeting point, a triangle. Either way the piece is convex.
							if (glm::dot(corners[1] - corners[0], along) <= 0.0) {
								break;
							}
							if (glm::dot(corners[2] - corners[3], along) < 0.0) {
								const std::optional<glm::dvec2> apex = meet(corners[0], corners[3] - corners[0], corners[1], corners[2] - corners[1]);
								if (!apex.has_value()) {
									strips.clear();
									break;
								}
								corners = {corners[0], corners[1], *apex};
							}
							// On the screen at whole millimetres, as the cap's corners are.
							for (glm::dvec2& corner : corners) {
								corner = glm::dvec2(onScreen({std::round(corner.x), std::round(corner.y)}, build.shape.origin, liftMeters));
							}
							strips.push_back(std::move(corners));
						}
						for (std::size_t line = 0; line < strips.size(); ++line) {
							strip.outer = profile.lines[line];
							strip.inner = profile.lines[line + 1];
							piece = strips[line];
							drawPiece();
						}
					}
				}
			}

			/// The opening's clear width at the cap's lift, `halfMm` to each side of its wall's centreline.
			[[nodiscard]] std::array<cedar::Vec2, 4> onCap(const construction::WallNotchSpec& notch, double halfMm) const {
				const glm::dvec2				from = toDouble(notch.from);
				const glm::dvec2				to = toDouble(notch.to);
				const glm::dvec2				across = glm::dvec2{-(to - from).y, (to - from).x} / glm::length(to - from);
				const std::array<glm::dvec2, 4> corners{from - across * halfMm, to - across * halfMm, to + across * halfMm, from + across * halfMm};
				std::array<cedar::Vec2, 4>		footprint{};
				for (std::size_t corner = 0; corner < corners.size(); ++corner) {
					footprint[corner] = onScreen(corners[corner], build.shape.origin, liftMeters);
				}
				return footprint;
			}

			/// Section 7.4: the top of each built opening that reaches the cap, as its plan drawing. In a cut notch it
			/// is the leaf or glass at its own thickness, on the cap where it steps in; an opening as thick as the cap
			/// stands in the gap cut for it, a little proud; one with no notch at this level lies across the cap.
			void drawOpenings() {
				const construction::WallGraphShape& shape = build.shape;
				out.use(levelAt(liftMeters)); // on the cap
				for (std::size_t notchIndex = 0; notchIndex < shape.notches.size(); ++notchIndex) {
					const construction::WallNotchSpec& notch = shape.notches[notchIndex];
					const NotchPlan&				   plan = plans[notchIndex];
					if (!notch.built || plan.form == NotchForm::None || plan.form == NotchForm::Clear || !plan.reachesTheCap() ||
						!standsHere(plan.segment) || notch.from == notch.to) {
						continue;
					}
					const WallOpeningLook& look = build.openings[notchIndex];
					out.beginDoor(tagOfOpening(notchIndex));
					if (plan.form == NotchForm::Through) {
						// No cap lies under it: the leaf's own top from jamb to jamb, the jambs' lean included.
						std::vector<glm::vec2> top;
						for (const NotchSide& side : sides) {
							if (side.notch == notchIndex) {
								top.push_back(onScreen(toDouble(side.leafCapFrom), shape.origin, liftMeters));
								top.push_back(onScreen(toDouble(side.leafCapTo), shape.origin, liftMeters));
							}
						}
						appendFill(std::span<const std::vector<glm::vec2>>(&top, 1), look.color, out);
						for (std::size_t edge = 0; edge < top.size(); ++edge) {
							silhouetteSources.push_back(
								{.from = top[edge], .to = top[(edge + 1) % top.size()], .fromLift = liftMeters, .toLift = liftMeters}
							);
						}
						visibleFaces.push_back(std::move(top));
					}
					const double half =
						static_cast<double>(plan.cutsTheWall() ? notch.openingHalfMm : notch.wallHalfMm - segmentInsetMm[plan.segment]);
					const std::array<cedar::Vec2, 4> footprint = onCap(notch, half);
					cedar::TessellatedMesh			 mesh;
					appendOpeningPlan(
						{.footprint = footprint, .look = openingLookOf(notchIndex), .style = build.openingStyle, .pixelsPerMeter = build.pixelsPerMeter}, mesh
					);
					out.append(mesh, look.color);
				}
				out.beginDoor(kAlways);
			}

			/// Section 7.8: an unbuilt opening is its lines, over a standing wall drawn whole or in its wall's wireframe.
			/// On the cap, where its notch draws at this level, the notch's edges, and the outline of its whole width
			/// where it does not; on each face that shows, the outline of its elevation between its sill and its head.
			/// A face's outline is cut square at a sharp corner (appendBlueprintOutline). Where it would not read as an
			/// outline (oneLineOf: its long sides too near, or its corners spikes), as on the face of a wall that runs
			/// near north to south, it is one line along the face, and no line where the opening reaches the cap: its
			/// lines on the cap mark it, and one more along the face beside them, set off down the wall by half the
			/// lift, would read as their edge drawn twice.
			/// Section 8.2: each line is a stroke on the cap or on a face, sorted by the stretch of itself it runs along.
			/// One on a wireframe wall is drawn with the wireframe, at the wall's full height, and not with the wall
			/// rising inside it; there the wall's own lines are drawn already, and the opening adds only those of its
			/// lines that are not on them, so no line is drawn twice: across the cap at its two ends, up a face at its
			/// two sides, and along a sill or a head that is not the face's foot or the cap's edge.
			void drawBlueprintOpenings() {
				const construction::WallGraphShape& shape = build.shape;
				const auto line = [&](std::span<const glm::vec2> points, bool closed, const LiftPlane& plane) {
					appendBlueprintLine(points, closed, plane);
				};
				for (std::size_t notchIndex = 0; notchIndex < shape.notches.size(); ++notchIndex) {
					const construction::WallNotchSpec& notch = shape.notches[notchIndex];
					const NotchPlan&				   plan = plans[notchIndex];
					if (notch.built || plan.form == NotchForm::None || !standsHere(plan.segment) || notch.from == notch.to ||
						(!how.wireframe && forms.wireframe[plan.segment] != 0)) {
						continue;
					}
					if (plan.reachesTheCap()) {
						if (plan.cutsTheWall()) {
							// The notch as it will be cut: in from the cap's edge at each jamb, leaning back as the jambs
							// will, and along the leaf.
							const double	 inset = static_cast<double>(segmentInsetMm[plan.segment]);
							const glm::dvec2 from = toDouble(notch.from);
							const glm::dvec2 to = toDouble(notch.to);
							const glm::dvec2 along = glm::normalize(to - from);
							const glm::dvec2 left{-along.y, along.x};
							const double	 capHalf = std::max(static_cast<double>(notch.wallHalfMm) - inset, static_cast<double>(notch.openingHalfMm));
							for (const double sign : {1.0, -1.0}) {
								const glm::dvec2			   outward = left * sign;
								const std::array<glm::vec2, 4> edges{
									onScreen(from - along * inset + outward * capHalf, shape.origin, liftMeters),
									onScreen(from - along * inset + outward * static_cast<double>(notch.openingHalfMm), shape.origin, liftMeters),
									onScreen(to + along * inset + outward * static_cast<double>(notch.openingHalfMm), shape.origin, liftMeters),
									onScreen(to + along * inset + outward * capHalf, shape.origin, liftMeters),
								};
								line(edges, false, levelAt(liftMeters));
							}
						} else {
							const std::array<glm::vec2, 4> span = onCap(notch, static_cast<double>(notch.wallHalfMm - segmentInsetMm[plan.segment]));
							if (how.wireframe) {
								line(std::array<glm::vec2, 2>{span[1], span[2]}, false, levelAt(liftMeters));
								line(std::array<glm::vec2, 2>{span[3], span[0]}, false, levelAt(liftMeters));
							} else {
								line(span, true, levelAt(liftMeters));
							}
						}
					}
					for (const FaceUnder& under : facesUnder(notch)) {
						const std::array<glm::vec2, 4> onIt = onFace(under, plan.from, plan.to);
						const LiftPlane				   plane = planeOfFace(onIt, plan.from, plan.to);
						const bool					   sill = plan.from > 0.0;
						const bool					   head = plan.to < 1.0;
						if (const std::optional<std::array<glm::vec2, 2>> oneLine = oneLineOf(build, onIt)) {
							if (!plan.reachesTheCap()) {
								line(*oneLine, false, plane);
							}
						} else if (!how.wireframe || (sill && head)) {
							appendBlueprintOutline(build, onIt, plane, out);
						} else if (head) {
							line(std::array<glm::vec2, 4>{onIt[0], onIt[3], onIt[2], onIt[1]}, false, plane);
						} else if (sill) {
							line(std::array<glm::vec2, 4>{onIt[3], onIt[0], onIt[1], onIt[2]}, false, plane);
						} else {
							line(std::array<glm::vec2, 2>{onIt[1], onIt[2]}, false, plane);
							line(std::array<glm::vec2, 2>{onIt[3], onIt[0]}, false, plane);
						}
					}
				}
			}

			/// Section 7.2: the top stroke round every cap ring, then the silhouette round the cap and visible faces.
			void drawStrokes() {
				const assets::ViewConfig& config = build.config;
				// The top stroke runs along the cap's own edges, at the region's lift.
				out.beginPhase(Phase::OneColor);
				for (const std::vector<glm::vec2>& ring : capRings) {
					appendStroke(ring, config.outlineTopColor, strokeWidth(config.outlineTopWidthMeters), [this](glm::dvec2, glm::dvec2) {
						return levelAt(liftMeters);
					});
				}
				const auto toMm = [](const std::vector<glm::vec2>& ring) {
					geometry::Ring mm;
					for (const glm::vec2 point : ring) {
						mm.push_back({std::llround(static_cast<double>(point.x) * 1000.0), std::llround(static_cast<double>(point.y) * 1000.0)});
					}
					return mm;
				};
				// Two groups whatever the region's size, the cap's rings and every face: a group a face would make the
				// union's work grow with the faces times the edges. Each face ring is wound counter-clockwise, so one
				// group fills what each fills alone.
				std::vector<std::vector<geometry::Ring>> groups(2);
				for (const std::vector<glm::vec2>& ring : capRings) {
					groups[0].push_back(toMm(ring));
					work.booleanPoints += ring.size();
				}
				for (const std::vector<glm::vec2>& ring : visibleFaces) {
					geometry::Ring face = toMm(ring);
					const int	   turn = geometry::signedAreaDoubled(face).sign();
					if (turn == 0) {
						continue;
					}
					if (turn < 0) {
						std::reverse(face.begin(), face.end());
					}
					work.booleanPoints += face.size();
					groups[1].push_back(std::move(face));
				}
				const auto toMetres = [](const geometry::Ring& ring) {
					std::vector<glm::vec2> metres;
					for (const Vec2i64 point : ring) {
						metres.push_back({static_cast<float>(static_cast<double>(point.x) * 0.001), static_cast<float>(static_cast<double>(point.y) * 0.001)});
					}
					return metres;
				};
				// The silhouette runs along cap edges, face edges, and base edges, and takes the lifts of the one each of
				// its edges lies on.
				const SilhouetteSources sources(silhouetteSources);
				const auto				planeOf = [&](glm::dvec2 from, glm::dvec2 to) { return sources.planeOf(from, to, liftMeters); };
				const float				width = strokeWidth(config.outlineWidthMeters);
				out.beginPhase(Phase::OneColor);
				for (const geometry::RegionPolygon& piece : geometry::unionOfFills(groups)) {
					appendStroke(toMetres(piece.outer), config.outlineColor, width, planeOf);
					for (const geometry::Ring& hole : piece.holes) {
						appendStroke(toMetres(hole), config.outlineColor, width, planeOf);
					}
				}
			}

			/// A closed stroke with both its edges feathered (section 7.9). Section 8.2: each of its triangles is sorted by
			/// the ring edge it runs along, whose lift plane `planeOf(from, to)` gives.
			template <typename PlaneOf>
			void appendStroke(const std::vector<glm::vec2>& ring, cedar::Color color, float width, PlaneOf&& planeOf) {
				cedar::TessellatedMesh	   mesh;
				std::vector<std::uint32_t> edges;
				assets::appendFeatheredClosedStroke(ring, color, width, static_cast<float>(featherMeters), mesh, &edges);
				const auto base = static_cast<std::uint32_t>(out.positions.size());
				for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
					out.add(mesh.vertices[index], mesh.colors[index]);
				}
				std::vector<std::optional<LiftPlane>> planes(ring.size());
				for (std::size_t triangle = 0; triangle < edges.size(); ++triangle) {
					const std::uint32_t edge = edges[triangle];
					const glm::dvec2	from = ring[edge];
					const glm::dvec2	to = ring[(edge + 1) % ring.size()];
					if (!planes[edge].has_value()) {
						planes[edge] = planeOf(from, to);
					}
					out.useEdge(*planes[edge], from, to);
					for (std::size_t corner = 0; corner < 3; ++corner) {
						out.indices.push_back(base + mesh.indices[triangle * 3 + corner]);
					}
				}
			}

			/// Section 7.5: a stroke's width as drawn, held at the line minimum and, at a level that holds no lines, at
			/// most strokeWallFraction of the thinnest standing wall of the region.
			[[nodiscard]] float strokeWidth(float widthMeters) const {
				return std::min(build.config.heldWidthMeters(widthMeters, build.pixelsPerMeter), static_cast<float>(strokeMaximumMeters));
			}

			const WallBuild&					build;
			const WallForms&					forms;
			const geometry::WallRegionOutlines& outlines;
			std::size_t							region;
			std::span<const std::size_t>		standing;
			/// Per notch of the shape. One whose notch the outline could not hold is made Flush here.
			std::vector<NotchPlan>				plans;
			RegionDraw							how;
			WorkMesh&							out;
			WallBuildWork&						work;
			std::vector<construction::OpeningId>& flushed;

			double									 liftMeters = 0.0;
			double									 faceMinimum = 0.0; // faceMinimumPixels in metres at the level's density
			std::vector<std::int64_t>				 taperMm;			// per segment, at this region's height
			std::vector<NotchSide>					 sides;
			bool									 straightFacesShow = false; // the lift is a face's least width or more
			double									 strokeMinimumMeters = 0.0;
			double										   strokeMaximumMeters = std::numeric_limits<double>::infinity();
			double										   featherMeters = 0.0; // one pixel at the view's density (section 7.9)
			std::vector<std::int64_t>				 segmentInsetMm;
			std::vector<std::vector<geometry::RegionEdge>> loops;
			std::vector<std::vector<std::int64_t>>	 insetsMm;
			geometry::InsetOutline					 prism;
			std::vector<std::vector<geometry::RegionEdge>> facedLoops; // the faces', where `loops` is the cap's once it is drawn
			WallFaces																  faceRings;
			cedar::Color						 capColor;
			std::vector<std::vector<glm::vec2>>		 capRings;
			cedar::TessellatedMesh				 capMesh; // the cap as drawn
			std::vector<std::vector<glm::vec2>>		 visibleFaces;
			std::vector<SilhouetteSource>			 silhouetteSources; // every edge of the cap rings and the visible faces
		};

		/// A corner of a triangle being cut at band edges: a corner of the source triangle (`to` is kCorner), or a cut on
		/// the source edge between two of its corners.
		struct ClipVertex {
			glm::vec2	  position{0.0F};
			cedar::Color  color;
			std::uint8_t  from = 0;
			std::uint8_t  to = 0;
		};
		constexpr std::uint8_t kCorner = 3;

		/// Where the source edge between two corners crosses a band edge: cut from the edge with its ends in a fixed
		/// order, at exactly the line's x, so the strips either side of a band edge make the same vertex bit for bit and
		/// no hairline opens between them. Colours, alpha included, are kept along the cut, so a ramp crosses it unbroken.
		ClipVertex cutOnEdge(const std::array<ClipVertex, 3>& corners, std::uint8_t first, std::uint8_t second, float line) {
			const ClipVertex* low = &corners[first];
			const ClipVertex* high = &corners[second];
			if (high->position.x < low->position.x || (high->position.x == low->position.x && high->position.y < low->position.y)) {
				std::swap(low, high);
			}
			const double along = (static_cast<double>(line) - static_cast<double>(low->position.x)) /
								 (static_cast<double>(high->position.x) - static_cast<double>(low->position.x));
			const auto	 mix = [along](float from, float to) { return static_cast<float>(static_cast<double>(from) + static_cast<double>(to - from) * along); };
			return {
				.position = {line, mix(low->position.y, high->position.y)},
				.color = {mix(low->color.r, high->color.r), mix(low->color.g, high->color.g), mix(low->color.b, high->color.b), mix(low->color.a, high->color.a)},
				.from = first,
				.to = second,
			};
		}

		/// A triangle cut down to minX <= x <= maxX (an infinite bound cuts nothing). Every edge a band edge crosses
		/// lies along an edge of the triangle: the cuts lie on band edges, which never cross each other.
		void clipToBands(const std::array<ClipVertex, 3>& corners, float minX, float maxX, std::vector<ClipVertex>& polygon, std::vector<ClipVertex>& spare) {
			polygon.assign(corners.begin(), corners.end());
			for (const auto& [line, keepAbove] : {std::pair{minX, true}, std::pair{maxX, false}}) {
				if (!std::isfinite(line)) {
					continue;
				}
				spare.clear();
				for (std::size_t index = 0; index < polygon.size(); ++index) {
					const ClipVertex& current = polygon[index];
					const ClipVertex& following = polygon[(index + 1) % polygon.size()];
					const float		  currentSide = keepAbove ? current.position.x - line : line - current.position.x;
					const float		  followingSide = keepAbove ? following.position.x - line : line - following.position.x;
					if (currentSide >= 0.0F) {
						spare.push_back(current);
					}
					if ((currentSide > 0.0F && followingSide < 0.0F) || (currentSide < 0.0F && followingSide > 0.0F)) {
						const ClipVertex& cut = current.to != kCorner ? current : following;
						spare.push_back(cut.to != kCorner ? cutOnEdge(corners, cut.from, cut.to, line) : cutOnEdge(corners, current.from, following.from, line));
					}
				}
				std::swap(polygon, spare);
				if (polygon.size() < 3) {
					polygon.clear();
					return;
				}
			}
		}

		/// The y range of a triangle on the vertical line at x, which meets it.
		std::pair<double, double> triangleSpanAt(const std::array<ClipVertex, 3>& corners, double x) {
			double	   low = std::numeric_limits<double>::infinity();
			double	   high = -low;
			const auto take = [&](double y) {
				low = std::min(low, y);
				high = std::max(high, y);
			};
			for (std::size_t corner = 0; corner < 3; ++corner) {
				const glm::dvec2 from = corners[corner].position;
				const glm::dvec2 to = corners[(corner + 1) % 3].position;
				if (std::min(from.x, to.x) > x || std::max(from.x, to.x) < x) {
					continue;
				}
				if (from.x == to.x) {
					take(from.y);
					take(to.y);
				} else {
					take(from.y + (to.y - from.y) * (x - from.x) / (to.x - from.x));
				}
			}
			return {low, high};
		}

		/// A strip, and how far in y the point asked about lies outside the interval that holds it.
		struct StripFound {
			std::uint32_t strip = assets::kNoStrip;
			double		  outside = std::numeric_limits<double>::infinity();
		};

		/// The strip of a band a plan point goes to: the interval holding it, or the nearest one that holds a strip, the
		/// northern of two as near.
		StripFound stripAt(const assets::StripBand& band, double x, double planY) {
			const auto inBand = static_cast<float>(std::clamp(x, static_cast<double>(band.minX), static_cast<double>(band.maxX)));
			StripFound best;
			for (const assets::StripInterval& interval : band.intervals) {
				if (interval.strip == assets::kNoStrip) {
					continue;
				}
				const double outside =
					std::max({static_cast<double>(interval.north.yAt(inBand)) - planY, planY - static_cast<double>(interval.south.yAt(inBand)), 0.0});
				if (outside < best.outside) {
					best = {.strip = interval.strip, .outside = outside};
				}
			}
			return best;
		}

		/// The strip a stroke's piece about `point` goes to: its edge's. The nearest point of the edge is stepped a
		/// little to each side, set back down on the ground, and the side that lands in the footprint, or nearer it,
		/// names the strip: an edge of the footprint lies on a band's edge as often as not, with the wall in one band
		/// and half its stroke in the next. An edge with the footprint on both sides (a cap's edge, a wireframe's line
		/// over a cap, a line wall's centreline) has no side to choose, and a step to the side can land in the next
		/// band: where the edge's own ground lies in the footprint in the piece's band, that is its strip, the one the
		/// fill under the piece is in, so a line is never a strip behind the cap it crosses.
		StripFound stripBeside(const std::vector<assets::StripBand>& bands, const TriangleSource& source, glm::dvec2 point) {
			// Past the 2 mm an edge of the silhouette lies from its source, and well inside the thinnest wall's taper.
			constexpr double kStep = 0.005;
			const glm::dvec2 along = source.to - source.from;
			const double	 lengthSquared = glm::dot(along, along);
			if (lengthSquared <= 0.0) {
				return {};
			}
			const glm::dvec2 on = source.from + along * std::clamp(glm::dot(point - source.from, along) / lengthSquared, 0.0, 1.0);
			const glm::dvec2 across = glm::dvec2{-along.y, along.x} * (kStep / std::sqrt(lengthSquared));
			const auto		 bandAt = [&](double x) {
				  return std::upper_bound(bands.begin(), bands.end() - 1, x, [](double at, const assets::StripBand& candidate) {
					  return at < static_cast<double>(candidate.maxX);
				  });
			};
			StripFound best;
			bool	   insideOnBothSides = true;
			for (const glm::dvec2 beside : {on + across, on - across}) {
				const StripFound found = stripAt(*bandAt(beside.x), beside.x, beside.y + source.plane.at(beside));
				insideOnBothSides = insideOnBothSides && found.outside <= 0.0;
				if (found.outside < best.outside) {
					best = found;
				}
			}
			if (insideOnBothSides) {
				const StripFound under = stripAt(*bandAt(point.x), on.x, on.y + source.plane.at(on));
				if (under.outside <= 0.0) {
					return under;
				}
			}
			return best;
		}

		/// The lines two grounds are set apart by (section 8.4), as slopes down the screen for each step east: the
		/// screen's own east to west line first, then the lines along the graph's walls and square to them, the seams
		/// between two walls being square to one of them. A graph with more directions than this holds keeps the
		/// first of them, and two grounds only a line of another slope parts keep the built order.
		struct GroundSlopes {
			static constexpr std::size_t   kMost = 8;
			std::array<double, kMost> slope{};
			std::size_t					   count = 1;
		};

		GroundSlopes groundSlopes(const std::vector<geometry::WallSegment>& walls) {
			constexpr double kSame = 1.0e-6;
			constexpr double kSteepest = 1.0e3; // a line this near north to south parts nothing north from south
			GroundSlopes	 slopes;
			const auto		 take = [&](double east, double south) {
				  if (slopes.count == GroundSlopes::kMost || std::abs(south) >= kSteepest * std::abs(east)) {
					  return;
				  }
				  const double slope = south / east;
				  for (std::size_t index = 0; index < slopes.count; ++index) {
					  if (std::abs(slopes.slope[index] - slope) < kSame) {
						  return;
					  }
				  }
				  slopes.slope[slopes.count++] = slope;
			};
			for (const geometry::WallSegment& wall : walls) {
				const auto east = static_cast<double>(wall.b.x - wall.a.x);
				const auto south = static_cast<double>(wall.b.y - wall.a.y);
				take(east, south);
				take(-south, east);
			}
			return slopes;
		}

		constexpr std::size_t kNoLine = std::numeric_limits<std::size_t>::max();

		/// What of a view paints as one (section 8.4): a region's walls that stand, the line walls of a region that are
		/// joined at their ends, or a wireframe.
		struct PaintedPart {
			std::size_t region = 0; ///< into WallBuild::regions; a wireframe has none
			bool		wireframe = false;
			/// The lowest of the line walls it draws, kNoLine for a part that draws none. A region's line walls that
			/// share no end are joined by a seam closure's fill or by a wall that stands, and each such set is a part
			/// of its own.
			std::size_t firstLine = kNoLine;
		};

		/// One strip's triangles while the view is cut.
		struct StripMesh {
			std::vector<glm::vec2>	   positions;
			std::vector<cedar::Color>  colors;
			std::vector<std::uint32_t> indices;
			/// When each triangle is drawn. One drawn while a door shows open has its corners in the vertices below, so
			/// the strip's own are what it draws with every door shut.
			std::vector<DoorTag>	  tags;
			std::vector<glm::vec2>	  openPositions;
			std::vector<cedar::Color> openColors;

			/// A part's triangles in the strip, one run a part in the order built: where they start, the box of what they
			/// draw on the screen, and how far north and south their ground lies, measured from each line of GroundSlopes.
			struct Run {
				std::uint32_t part = 0;
				std::size_t	  firstIndex = 0;
				float		  minX = std::numeric_limits<float>::max();
				float		  maxX = std::numeric_limits<float>::lowest();
				float		  minY = std::numeric_limits<float>::max();
				float		  maxY = std::numeric_limits<float>::lowest();
				std::array<double, GroundSlopes::kMost> groundNorth = filled(std::numeric_limits<double>::max());
				std::array<double, GroundSlopes::kMost> groundSouth = filled(std::numeric_limits<double>::lowest());

				static std::array<double, GroundSlopes::kMost> filled(double value) {
					std::array<double, GroundSlopes::kMost> all{};
					all.fill(value);
					return all;
				}
			};
			std::vector<Run> runs;

			/// The next triangle is of `part`, drawn when `tag` says.
			void enter(std::uint32_t part, DoorTag tag) {
				if (runs.empty() || runs.back().part != part) {
					runs.push_back({.part = part, .firstIndex = indices.size()});
				}
				open = isOpenTag(tag);
			}

			std::uint32_t add(glm::vec2 position, cedar::Color color) {
				std::vector<glm::vec2>& into = open ? openPositions : positions;
				into.push_back(position);
				(open ? openColors : colors).push_back(color);
				return static_cast<std::uint32_t>(into.size() - 1);
			}

			/// A drawn point of the part entered that stands on `ground` (groundOf). What is drawn while a door shows open
			/// lies within what is while it shows shut, and is not measured: the order is the shut doors'.
			void hold(glm::vec2 position, glm::dvec2 ground, const GroundSlopes& slopes) {
				if (open) {
					return;
				}
				Run& run = runs.back();
				run.minX = std::min(run.minX, position.x);
				run.maxX = std::max(run.maxX, position.x);
				run.minY = std::min(run.minY, position.y);
				run.maxY = std::max(run.maxY, position.y);
				for (std::size_t line = 0; line < slopes.count; ++line) {
					const double south = ground.y - slopes.slope[line] * ground.x;
					run.groundNorth[line] = std::min(run.groundNorth[line], south);
					run.groundSouth[line] = std::max(run.groundSouth[line], south);
				}
			}

		  private:
			bool open = false; // the triangle entered
		};

		/// The point of a source's edge nearest `point`.
		glm::dvec2 nearestOnEdge(const TriangleSource& source, glm::dvec2 point) {
			const glm::dvec2 along = source.to - source.from;
			const double	 lengthSquared = glm::dot(along, along);
			return source.from + along * (lengthSquared > 0.0 ? std::clamp(glm::dot(point - source.from, along) / lengthSquared, 0.0, 1.0) : 0.0);
		}

		/// The ground under a drawn point: the point set back down by its lift plane, and for a stroke the point of its
		/// edge nearest it, since a stroke lies half outside what it outlines and its joins reach past the edge's ends.
		/// A line wall's face stands on the point of its wall's centre line nearest that (TriangleSource).
		glm::dvec2 groundOf(const TriangleSource& source, glm::dvec2 position) {
			if (source.alongEdge) {
				position = nearestOnEdge(source, position);
			}
			const glm::dvec2 ground{position.x, position.y + source.plane.at(position)};
			return source.onCentreLine ? nearestOnEdge(source, ground) : ground;
		}

		/// Section 8.4, the order within a strip. The parts come in the order built, lowest first, and stay in it where
		/// two of them meet and their grounds touch, so a step face and its strokes lie over the lower cap they stand
		/// on. Two sets of one region's line walls are ordered as two regions that meet are: a fill or a standing wall
		/// joins them, and back to back across a fill they share a strip along their whole length, where the nearer
		/// set's band is over the farther's face. Two that do not, and whose drawings overlap on the screen, one's ground wholly north of the
		/// other's across one of the lines of `slopes`, paint the northern one first whatever their heights: a low wall's cap,
		/// lifted onto the face of a taller wall behind it, is over that face. Wireframes follow every part that
		/// stands. Where the rules run in a ring, one rule of the ring goes, a meeting pair's before a nearer-over-farther
		/// one, and every other rule holds.
		void paintNearerLast(
			StripMesh&					  strip,
			std::span<const PaintedPart>  parts,
			std::span<const std::uint8_t> regionsMeet,
			std::size_t					  regionCount,
			const GroundSlopes&			  slopes
		) {
			std::size_t standing = 0;
			while (standing < strip.runs.size() && !parts[strip.runs[standing].part].wireframe) {
				++standing;
			}
			if (standing < 2) {
				return;
			}
			constexpr double kApart = 1.0e-4; // metres: under it two boxes only touch, and two grounds are the same line
			// Whether a line of `slopes` has all of `one`'s ground north of it and all of `other`'s south, the two no
			// nearer across it than `clear`.
			const auto northOf = [&](const StripMesh::Run& one, const StripMesh::Run& other, double clear) {
				for (std::size_t line = 0; line < slopes.count; ++line) {
					if (one.groundSouth[line] + clear <= other.groundNorth[line]) {
						return true;
					}
				}
				return false;
			};
			// Why one run paints before another, the rule soonest given up first: a ring of rules is opened at the one
			// of its rules soonest given up.
			enum class Rule : std::uint8_t {
				Beside,	   // neither is over the other, and the built order stands
				StandsOn,  // regions that meet, the lower first
				Nearer,	   // the farther first
				OneRegion, // parts of one region, in the order built
			};
			struct Wait {
				std::size_t earlier = 0;
				Rule		rule = Rule::Beside;
			};
			// before[later] holds each run that paints before `later`.
			std::vector<std::vector<Wait>> before(standing);
			bool								  moved = false;
			for (std::size_t first = 0; first < standing; ++first) {
				for (std::size_t second = first + 1; second < standing; ++second) {
					const StripMesh::Run& early = strip.runs[first];
					const StripMesh::Run& late = strip.runs[second];
					const std::size_t	  earlyRegion = parts[early.part].region;
					const std::size_t	  lateRegion = parts[late.part].region;
					// Two regions that meet stand one on the other's cap where their grounds touch. With ground of a
					// third between them in this strip they meet somewhere else, and here the nearer is over the farther.
					const bool meet = regionsMeet[earlyRegion * regionCount + lateRegion] != 0 && !northOf(early, late, kApart) && !northOf(late, early, kApart);
					const std::size_t earlyLine = parts[early.part].firstLine;
					const std::size_t lateLine = parts[late.part].firstLine;
					const bool		  oneRegion = earlyRegion == lateRegion && (earlyLine == kNoLine || lateLine == kNoLine || earlyLine == lateLine);
					if (oneRegion || meet) {
						before[second].push_back({first, oneRegion ? Rule::OneRegion : Rule::StandsOn});
						continue;
					}
					const bool overlap = static_cast<double>(std::min(early.maxX, late.maxX)) - static_cast<double>(std::max(early.minX, late.minX)) > kApart &&
										 static_cast<double>(std::min(early.maxY, late.maxY)) - static_cast<double>(std::max(early.minY, late.minY)) > kApart;
					if (!overlap) {
						continue;
					}
					// Two side by side are north of each other across one line and another, and neither is over the
					// other: the built order stands for them.
					const bool earlyIsNorth = northOf(early, late, -kApart);
					const bool lateIsNorth = northOf(late, early, -kApart);
					if (earlyIsNorth) {
						before[second].push_back({first, lateIsNorth ? Rule::Beside : Rule::Nearer});
					} else if (lateIsNorth) {
						before[first].push_back({second, Rule::Nearer});
						moved = true;
					}
				}
			}
			if (!moved) {
				return;
			}
			std::vector<std::size_t>  order;
			std::vector<std::uint8_t> painted(standing, 0);
			while (order.size() < standing) {
				std::size_t next = standing;
				for (std::size_t run = 0; run < standing && next == standing; ++run) {
					if (painted[run] == 0 &&
						std::all_of(before[run].begin(), before[run].end(), [&](const Wait& wait) { return painted[wait.earlier] != 0; })) {
						next = run;
					}
				}
				if (next == standing) {
					// Every run left waits for another, so some of them wait in a ring: from any one, back through a
					// run it waits for until one comes round again.
					std::vector<std::size_t> ring;
					std::vector<std::size_t> placeInRing(standing, standing);
					std::size_t				 at = static_cast<std::size_t>(std::find(painted.begin(), painted.end(), 0) - painted.begin());
					while (placeInRing[at] == standing) {
						placeInRing[at] = ring.size();
						ring.push_back(at);
						at = std::find_if(before[at].begin(), before[at].end(), [&](const Wait& wait) { return painted[wait.earlier] == 0; })->earlier;
					}
					ring.erase(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(placeInRing[at]));
					// Each run of the ring waits for the next. One of those rules goes: the soonest given up, and of
					// two alike the one whose waiting run is farther, or built earlier when as far, where the stroke
					// it loses is most likely under something nearer. The rest of the ring and all outside it hold.
					const auto waitAt = [&](std::size_t place) {
						std::vector<Wait>& waits = before[ring[place]];
						const std::size_t  next = ring[(place + 1) % ring.size()];
						return std::find_if(waits.begin(), waits.end(), [&](const Wait& wait) { return wait.earlier == next; });
					};
					const auto givenUp = [&](std::size_t place) {
						return std::tuple(waitAt(place)->rule, strip.runs[ring[place]].groundNorth[0], ring[place]);
					};
					std::size_t opened = 0;
					for (std::size_t place = 1; place < ring.size(); ++place) {
						if (givenUp(place) < givenUp(opened)) {
							opened = place;
						}
					}
					before[ring[opened]].erase(waitAt(opened));
					continue;
				}
				painted[next] = 1;
				order.push_back(next);
			}
			std::vector<std::uint32_t> indices;
			std::vector<DoorTag>	   tags;
			indices.reserve(strip.indices.size());
			tags.reserve(strip.tags.size());
			const auto endOf = [&](std::size_t run) { return run + 1 < strip.runs.size() ? strip.runs[run + 1].firstIndex : strip.indices.size(); };
			const auto take = [&](std::size_t from, std::size_t to) {
				indices.insert(
					indices.end(), strip.indices.begin() + static_cast<std::ptrdiff_t>(from), strip.indices.begin() + static_cast<std::ptrdiff_t>(to)
				);
				tags.insert(tags.end(), strip.tags.begin() + static_cast<std::ptrdiff_t>(from / 3), strip.tags.begin() + static_cast<std::ptrdiff_t>(to / 3));
			};
			for (const std::size_t run : order) {
				take(strip.runs[run].firstIndex, endOf(run));
			}
			take(endOf(standing - 1), strip.indices.size());
			strip.indices = std::move(indices);
			strip.tags = std::move(tags);
		}

		/// A built door's stretch of its wall (section 7.10): along it, all that is drawn otherwise while the door shows
		/// open, in metres from the graph's origin.
		struct DoorPlace {
			std::size_t notch = 0; ///< index into the shape's notches
			glm::dvec2	start{};   ///< its wall's first end
			glm::dvec2	along{};   ///< the wall's way from there, a unit long
			double		from = 0.0;
			double		to = 0.0;
			double		halfMeters = 0.0; ///< the wall's half thickness
			bool		underHead = false; ///< the cap runs whole over it, so nothing on the cap is the door's
			double		capLift = 0.0;

			[[nodiscard]] double alongOf(glm::dvec2 ground) const { return glm::dot(ground - start, along); }
			/// Whether ground in its stretch is its wall's, and not another's across the stretch's line.
			[[nodiscard]] bool isOfTheWall(glm::dvec2 ground) const { return std::abs(crossOf(along, ground - start)) <= acrossMeters(); }
			[[nodiscard]] double acrossMeters() const {
				constexpr double kRoundedMeters = 0.005;
				return halfMeters + kRoundedMeters;
			}
			/// A box round its stretch of its wall's ground.
			[[nodiscard]] geometry::TreeBox box() const {
				const glm::dvec2 across = glm::dvec2{-along.y, along.x} * acrossMeters();
				const glm::dvec2 first = start + along * from;
				const glm::dvec2 last = start + along * to;
				return CapTriangles::boxOf(std::array<glm::dvec2, 4>{first - across, first + across, last - across, last + across});
			}
			[[nodiscard]] bool mayHold(const LiftPlane& plane) const {
				return !underHead || plane.alongX != 0.0 || plane.alongY != 0.0 || std::abs(plane.atOrigin - capLift) > kNoWidthMeters;
			}
		};

		/// The stretches of the built doors on a region's walls that stand, `standing`, whose drawing at a height of
		/// `heightFraction` of a full wall's lifts its cap `liftMeters`.
		std::vector<DoorPlace> doorPlaces(
			const WallBuild& build, std::span<const std::size_t> standing, std::span<const NotchPlan> plans, double heightFraction, double liftMeters
		) {
			const construction::WallGraphShape& shape = build.shape;
			const double						density = static_cast<double>(build.pixelsPerMeter);
			std::vector<DoorPlace>				places;
			for (std::size_t index = 0; index < shape.notches.size(); ++index) {
				const construction::WallNotchSpec& notch = shape.notches[index];
				const NotchPlan&				   plan = plans[index];
				if (!notch.built || build.openings[index].window || plan.form == NotchForm::None || notch.from == notch.to ||
					!std::binary_search(standing.begin(), standing.end(), plan.segment)) {
					continue;
				}
				const geometry::WallSegment& wall = shape.geometrySegments[plan.segment];
				const glm::dvec2			 start = (toDouble(wall.a) - toDouble(shape.origin)) * 0.001;
				const glm::dvec2			 run = (toDouble(wall.b) - toDouble(wall.a)) * 0.001;
				const double				 length = glm::length(run);
				DoorPlace					 place{
										.notch = index,
										.start = start,
										.along = run / length,
										.halfMeters = static_cast<double>(wall.halfThicknessMm) * 0.001,
										.underHead = !plan.reachesTheCap(),
										.capLift = liftMeters,
				};
				const auto spanOf = [&](const construction::WallNotchSpec& of) {
					const double one = place.alongOf((toDouble(of.from) - toDouble(shape.origin)) * 0.001);
					const double other = place.alongOf((toDouble(of.to) - toDouble(shape.origin)) * 0.001);
					return std::minmax({one, other});
				};
				const auto [from, to] = spanOf(notch);
				// The wall's ends and its nearest openings, each of which has the half of the wall between that is its own.
				double before = static_cast<double>(shape.bands.trimAtA[plan.segment]) * 0.001;
				double after = length - static_cast<double>(shape.bands.trimAtB[plan.segment]) * 0.001;
				for (std::size_t other = 0; other < shape.notches.size(); ++other) {
					if (other == index || !shape.notches[other].built || plans[other].segment != plan.segment) {
						continue;
					}
					const auto [otherFrom, otherTo] = spanOf(shape.notches[other]);
					if (otherTo <= from) {
						before = std::max(before, otherTo);
					} else if (otherFrom >= to) {
						after = std::min(after, otherFrom);
					}
				}
				// Past the clear width the jambs lean back, and the strokes and the highlight turn along them.
				const double taper = static_cast<double>(shape.taperMm[plan.segment]) * 0.001 * heightFraction;
				const double jamb = std::max(taper, static_cast<double>(build.config.walls.faceMinimumPixels) / density);
				const double highlight =
					2.0 * place.halfMeters * static_cast<double>(build.config.walls.highlightInsetFraction + build.config.walls.highlightWidthFraction);
				const double reach = jamb + std::max(static_cast<double>(wallStrokeReachMeters(build.config, build.pixelsPerMeter)), highlight) + 1.0 / density;
				place.from = std::min(from, std::max(from - reach, (before + from) * 0.5));
				place.to = std::max(to, std::min(to + reach, (to + after) * 0.5));
				places.push_back(place);
			}
			return places;
		}

		/// A corner of a piece of a triangle, as ClipVertex, at a double's precision until it is drawn: pieces are joined
		/// where they meet to a tenth of a micrometre, finer than a float holds a few metres out.
		struct PieceVertex {
			glm::dvec2	 position{0.0};
			cedar::Color color;
			std::uint8_t from = 0;
			std::uint8_t to = 0;
			std::uint32_t vertex = 0; ///< of the drawing's, for a corner of the triangle
		};

		/// Section 7.10: hands a region's drawing on to the view, its triangles cut where a door's stretch of a wall
		/// starts and ends. Of the drawing with every door shut, what lies in a door's stretch is drawn while that door
		/// shows shut and the rest always. Of a drawing of one door's wall with its doorway clear, what lies in the
		/// stretch is drawn while the door shows open and the rest is dropped.
		class DoorShare {
		  public:
			DoorShare(const WorkMesh& drawn, std::span<const DoorPlace> doors, bool open, WorkMesh& out)
				: drawn(drawn),
				  doors(doors),
				  open(open),
				  out(out),
				  movedTo(drawn.positions.size(), kNotMoved) {
				std::vector<geometry::TreeBox> boxes;
				boxes.reserve(doors.size());
				for (const DoorPlace& door : doors) {
					boxes.push_back(door.box());
				}
				tree = geometry::BoxTree(std::move(boxes));
			}

			void copyFaces() { copy(0, capPhase()); }
			void copyTheRest() { copy(capPhase(), drawn.phases.size()); }

		  private:
			using Piece = std::vector<PieceVertex>;
			static constexpr std::uint32_t kNotMoved = std::numeric_limits<std::uint32_t>::max();
			/// PieceVertex::to of a cut across the triangle's inside, along no edge of it.
			static constexpr std::uint8_t kInside = 4;
			static inline const TriangleSource kNoSource{};

			[[nodiscard]] std::size_t capPhase() const {
				const auto cap = std::find_if(drawn.phases.begin(), drawn.phases.end(), [](const WorkMesh::PhaseStart& start) {
					return start.phase == Phase::Cap;
				});
				return static_cast<std::size_t>(cap - drawn.phases.begin());
			}

			void copy(std::size_t firstPhase, std::size_t pastPhase) {
				for (std::size_t phase = firstPhase; phase < pastPhase; ++phase) {
					const std::size_t first = drawn.phases[phase].firstIndex;
					const std::size_t past = phase + 1 < drawn.phases.size() ? drawn.phases[phase + 1].firstIndex : drawn.indices.size();
					if (first == past) {
						continue;
					}
					const Phase step = drawn.phases[phase].phase;
					anyOrder = step == Phase::Cap || step == Phase::OneColor;
					cutTo.clear();
					copyTriangles(first, past, step != Phase::BlueprintLines);
					drawHeld();
				}
				out.beginDoor(kAlways);
			}

			/// What the drawing tags as a door's own, its leaf, is the door's whole, its outline past the wall with it.
			void copyTriangles(std::size_t first, std::size_t past, bool ofDoors) {
				auto tagged = std::upper_bound(drawn.doors.begin(), drawn.doors.end(), first, [](std::size_t index, const WorkMesh::DoorStart& start) {
					return index < start.firstIndex;
				});
				auto at = std::upper_bound(drawn.sources.begin(), drawn.sources.end(), first, [](std::size_t index, const WorkMesh::SourceStart& start) {
					return index < start.firstIndex;
				});
				Piece whole;
				for (std::size_t index = first; index + 2 < past; index += 3) {
					while (at != drawn.sources.end() && at->firstIndex <= index) {
						++at;
					}
					while (tagged != drawn.doors.end() && tagged->firstIndex <= index) {
						++tagged;
					}
					source = at == drawn.sources.begin() ? &kNoSource : &std::prev(at)->source;
					const DoorTag tag = tagged == drawn.doors.begin() ? kAlways : std::prev(tagged)->tag;
					whole.clear();
					for (std::uint8_t corner = 0; corner < 3; ++corner) {
						vertices[corner] = drawn.indices[index + corner];
						corners[corner] = {
							.position = glm::dvec2(drawn.positions[vertices[corner]]), .color = drawn.colors[vertices[corner]], .from = corner, .to = kCorner, .vertex = vertices[corner]
						};
						whole.push_back(corners[corner]);
					}
					if (tag != kAlways && std::ranges::binary_search(doors, notchOf(tag), {}, &DoorPlace::notch)) {
						give(whole, tag, 0);
						continue;
					}
					nearDoors.clear();
					if (ofDoors) {
						findNear();
					}
					share(whole, 0, 0);
				}
				for (const auto& [place, pieces] : cutPieces) {
					for (const CutPiece& piece : pieces) {
						source = piece.source;
						appendFan(ringOf(piece.corners), piece.tag);
					}
				}
				cutPieces.clear();
			}

			/// The doors, ascending, that some part of the triangle may be given to: `nearDoors`.
			void findNear() {
				std::array<glm::dvec2, 3> set{};	///< its corners set down
				std::array<glm::dvec2, 3> ground{}; ///< and the ground each is sorted by, its edge's for a stroke
				double					  apart = 0.0;
				for (std::size_t corner = 0; corner < 3; ++corner) {
					const glm::dvec2 position = corners[corner].position;
					set[corner] = {position.x, position.y + source->plane.at(position)};
					ground[corner] = groundOf(*source, position);
					if (source->alongEdge) {
						apart = std::max(apart, glm::distance(position, nearestOnEdge(*source, position)));
					}
				}
				// How far a point set down can be from its edge's ground: as far as they are on the screen, and by the plane's rise
				// over that.
				apart *= 1.0 + std::hypot(source->plane.alongX, source->plane.alongY);
				geometry::TreeBox box = CapTriangles::boxOf(set);
				box = {box.lowX - apart, box.lowY - apart, box.highX + apart, box.highY + apart};
				tree.each(box, [&](std::size_t index) {
					const DoorPlace& door = doors[index];
					if (!door.mayHold(source->plane)) {
						return;
					}
					const auto [low, high] = std::minmax({door.alongOf(set[0]), door.alongOf(set[1]), door.alongOf(set[2])});
					const auto acrossOf = [&](std::size_t corner) { return crossOf(door.along, ground[corner] - door.start); };
					const auto [left, right] = std::minmax({acrossOf(0), acrossOf(1), acrossOf(2)});
					if (high > door.from + kNoWidthMeters && low < door.to - kNoWidthMeters && right >= -door.acrossMeters() && left <= door.acrossMeters()) {
						nearDoors.push_back(index);
					}
				});
				std::sort(nearDoors.begin(), nearDoors.end());
			}

			[[nodiscard]] double alongOf(const DoorPlace& door, glm::dvec2 position) const {
				return door.alongOf({position.x, position.y + source->plane.at(position)});
			}

			/// Gives `piece` of the triangle to the doors of `nearDoors` from `next` on whose stretches it lies in. `place` is where
			/// along the walls it was last cut to lie: before, in, or past a door's stretch.
			void share(const Piece& piece, std::size_t next, std::size_t place) {
				for (; next < nearDoors.size(); ++next) {
					const DoorPlace& door = doors[nearDoors[next]];
					double			 low = std::numeric_limits<double>::infinity();
					double			 high = -low;
					for (const PieceVertex& vertex : piece) {
						const double along = alongOf(door, vertex.position);
						low = std::min(low, along);
						high = std::max(high, along);
					}
					if (high <= door.from + kNoWidthMeters || low >= door.to - kNoWidthMeters) {
						continue;
					}
					const bool	before = low < door.from - kNoWidthMeters;
					const bool	after = high > door.to + kNoWidthMeters;
					const Piece fromStart = before ? cutAt(piece, door, door.from, true) : piece;
					const Piece within = after ? cutAt(fromStart, door, door.to, false) : fromStart;
					if (within.size() < 3) {
						continue;
					}
					glm::dvec2 middle{0.0};
					for (const PieceVertex& vertex : within) {
						middle += vertex.position / static_cast<double>(within.size());
					}
					if (!door.isOfTheWall(groundOf(*source, middle))) {
						continue;
					}
					const std::size_t doorsPlace = nearDoors[next] * 3;
					if (before) {
						share(cutAt(piece, door, door.from, false), next + 1, doorsPlace);
					}
					give(within, tagOf(door.notch, open), doorsPlace + 1);
					if (after) {
						share(cutAt(piece, door, door.to, true), next + 1, doorsPlace + 2);
					}
					return;
				}
				give(piece, kAlways, place);
			}

			/// The part of `piece` past `line` along the door's wall, or short of it.
			[[nodiscard]] Piece cutAt(const Piece& piece, const DoorPlace& door, double line, bool past) const {
				Piece kept;
				for (std::size_t index = 0; index < piece.size(); ++index) {
					const PieceVertex& current = piece[index];
					const PieceVertex& following = piece[(index + 1) % piece.size()];
					const double	   currentSide = (alongOf(door, current.position) - line) * (past ? 1.0 : -1.0);
					const double	   followingSide = (alongOf(door, following.position) - line) * (past ? 1.0 : -1.0);
					if (currentSide >= 0.0) {
						kept.push_back(current);
					}
					if ((currentSide > 0.0 && followingSide < 0.0) || (currentSide < 0.0 && followingSide > 0.0)) {
						kept.push_back(cutBetween(current, following, door, line));
					}
				}
				return kept;
			}

			/// Where the side between two corners of a piece crosses `line`. Along an edge of the triangle it is cut from
			/// the whole edge with its ends in a fixed order, as cutOnEdge does, so two triangles that share the edge on
			/// one plane have the point bit for bit.
			[[nodiscard]] PieceVertex cutBetween(const PieceVertex& current, const PieceVertex& following, const DoorPlace& door, double line) const {
				const PieceVertex& cut = current.to != kCorner ? current : following;
				const PieceVertex& other = &cut == &current ? following : current;
				const PieceVertex* low = &current;
				const PieceVertex* high = &following;
				std::uint8_t	   from = kInside;
				std::uint8_t	   to = kInside;
				if (cut.to == kCorner) {
					from = cut.from;
					to = other.from;
				} else if (cut.to != kInside && (other.to == kCorner ? other.from == cut.from || other.from == cut.to
																	 : std::minmax(other.from, other.to) == std::minmax(cut.from, cut.to))) {
					from = cut.from;
					to = cut.to;
				}
				if (to != kInside) {
					low = &corners[from];
					high = &corners[to];
				}
				if (high->position.x < low->position.x || (high->position.x == low->position.x && high->position.y < low->position.y)) {
					std::swap(low, high);
				}
				const double lowAlong = alongOf(door, low->position);
				const double portion = (line - lowAlong) / (alongOf(door, high->position) - lowAlong);
				const auto	 mix = [portion](float one, float two) {
					  return static_cast<float>(static_cast<double>(one) + (static_cast<double>(two) - static_cast<double>(one)) * portion);
				};
				return {
					.position = low->position + (high->position - low->position) * portion,
					.color = {mix(low->color.r, high->color.r), mix(low->color.g, high->color.g), mix(low->color.b, high->color.b), mix(low->color.a, high->color.a)},
					.from = from,
					.to = to,
				};
			}

			void give(const Piece& piece, DoorTag tag, std::size_t place) {
				if (piece.size() < 3 || (open && tag == kAlways)) {
					return;
				}
				const bool isCut = std::any_of(piece.begin(), piece.end(), [](const PieceVertex& vertex) { return vertex.to != kCorner; });
				if (anyOrder && isCut) {
					// A long wall is drawn in long thin triangles, each cut at every door it runs past.
					hold({.tag = tag, .source = source, .coverage = Coverage(corners), .corners = piece}, cutPieces[place]);
					return;
				}
				appendFan(ringOf(piece), tag);
			}

			/// A piece's corners as the view's vertices.
			std::vector<std::uint32_t> ringOf(const Piece& piece) {
				std::vector<std::uint32_t> ring;
				for (const PieceVertex& vertex : piece) {
					if (vertex.to != kCorner) {
						ring.push_back(cutVertex(vertex.position, vertex.color));
						continue;
					}
					std::uint32_t& moved = movedTo[vertex.vertex];
					if (moved == kNotMoved) {
						moved = out.add(glm::vec2(vertex.position), vertex.color);
					}
					ring.push_back(moved);
				}
				return ring;
			}

			/// The vertex of a cut, one for all the pieces of a phase that have it.
			std::uint32_t cutVertex(glm::dvec2 position, cedar::Color color) {
				const glm::vec2			   point(position);
				const std::array<float, 6> key{point.x, point.y, color.r, color.g, color.b, color.a};
				const auto [found, added] = cutTo.try_emplace(key, 0U);
				if (added) {
					found->second = out.add(point, color);
				}
				return found->second;
			}

			void appendFan(std::span<const std::uint32_t> ring, DoorTag tag) {
				for (std::size_t corner = 2; corner < ring.size(); ++corner) {
					const HeldTriangle triangle{.tag = tag, .source = source, .corners = {ring[0], ring[corner - 1], ring[corner]}};
					if (anyOrder) {
						held.push_back(triangle);
					} else {
						draw(triangle);
					}
				}
			}

			/// Draws what a phase held whose order is free. Each door's together, and the rest together, leave the fewest
			/// ranges to draw round a door that shows open, and fewer still with the ones like the last drawn first.
			void drawHeld() {
				const DoorTag before = lastTag;
				const auto	  turnOf = [before](const HeldTriangle& triangle) {
					   const bool last = before != kAlways && triangle.tag == kAlways;
					   return std::pair(triangle.tag == before ? 0 : last ? 2 : 1, triangle.tag);
				};
				std::ranges::stable_sort(held, {}, turnOf);
				for (const HeldTriangle& triangle : held) {
					draw(triangle);
				}
				held.clear();
			}

			struct HeldTriangle {
				DoorTag						 tag = kAlways;
				const TriangleSource*		 source = nullptr;
				std::array<std::uint32_t, 3> corners{};
			};

			void draw(const HeldTriangle& triangle) {
				lastTag = triangle.tag;
				out.use(*triangle.source);
				out.beginDoor(triangle.tag);
				out.indices.insert(out.indices.end(), triangle.corners.begin(), triangle.corners.end());
			}

			/// A triangle's coverage as it runs over the plane.
			struct Coverage {
				Coverage() = default;
				explicit Coverage(const std::array<PieceVertex, 3>& corners)
					: from(corners[0].position),
					  atFrom(static_cast<double>(corners[0].color.a)) {
					const glm::dvec2 one = corners[1].position - from;
					const glm::dvec2 other = corners[2].position - from;
					const double	 toOne = static_cast<double>(corners[1].color.a) - atFrom;
					const double	 toOther = static_cast<double>(corners[2].color.a) - atFrom;
					const double	 across = crossOf(one, other);
					if (across != 0.0) {
						slope = glm::dvec2{toOne * other.y - toOther * one.y, toOther * one.x - toOne * other.x} / across;
					}
				}
				/// Whether it is what is drawn at every corner of a piece, to a step of an eight-bit colour.
				[[nodiscard]] bool holds(const Piece& piece) const {
					return std::ranges::all_of(piece, [this](const PieceVertex& vertex) {
						return std::abs(atFrom + glm::dot(slope, vertex.position - from) - static_cast<double>(vertex.color.a)) < 1.0 / 255.0;
					});
				}

				glm::dvec2 from{0.0};
				double	   atFrom = 0.0;
				glm::dvec2 slope{0.0};
			};

			/// A convex piece of a phase whose order is free, cut to one place along the walls.
			struct CutPiece {
				DoorTag				  tag = kAlways;
				const TriangleSource* source = nullptr;
				Coverage			  coverage;
				Piece				  corners;
			};

			/// Adds a piece to those of its place, joined to every one there it can be: on one plane, with one coverage
			/// running through both.
			static void hold(CutPiece piece, std::vector<CutPiece>& pieces) {
				const auto pointsOf = [](const Piece& of) {
					std::vector<glm::dvec2> points;
					for (const PieceVertex& vertex : of) {
						points.push_back(vertex.position);
					}
					return points;
				};
				for (std::size_t other = 0; other < pieces.size();) {
					const CutPiece& beside = pieces[other];
					std::optional<std::vector<glm::dvec2>> joined;
					if (*beside.source == *piece.source && beside.coverage.holds(piece.corners) && piece.coverage.holds(beside.corners)) {
						joined = joinedAcrossSide(pointsOf(beside.corners), pointsOf(piece.corners));
					}
					if (!joined) {
						++other;
						continue;
					}
					Piece corners;
					for (const glm::dvec2 point : *joined) {
						const auto isThere = [point](const PieceVertex& vertex) { return vertex.position == point; };
						const auto mine = std::ranges::find_if(piece.corners, isThere);
						corners.push_back(mine != piece.corners.end() ? *mine : *std::ranges::find_if(beside.corners, isThere));
					}
					piece.corners = std::move(corners);
					pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(other));
					other = 0;
				}
				pieces.push_back(std::move(piece));
			}

			const WorkMesh&			   drawn;
			std::span<const DoorPlace> doors; // by notch, ascending
			geometry::BoxTree		   tree;  // of their boxes
			bool					   open;
			WorkMesh&				   out;
			std::vector<std::uint32_t> movedTo; // by vertex of `drawn`
			std::map<std::array<float, 6>, std::uint32_t> cutTo; // by place and colour
			std::map<std::size_t, std::vector<CutPiece>>  cutPieces; // by place
			std::vector<HeldTriangle>					  held;
			// The triangle being shared.
			const TriangleSource*		 source = &kNoSource;
			std::array<std::uint32_t, 3> vertices{};
			std::array<PieceVertex, 3>	 corners{};
			std::vector<std::size_t>	 nearDoors;
			bool						 anyOrder = false;
			DoorTag						 lastTag = kAlways;
		};

		/// Section 7.10: a door's wall drawn alone from end to end, uncut but for its doorway, clear from the ground to
		/// the head. `beside` has drawn the region the wall is in, `heightFraction` of a full wall tall. False when it
		/// cannot be drawn.
		bool drawClearDoorway(
			const WallBuild&	build,
			const DoorPlace&	door,
			const NotchPlan&	plan,
			std::uint16_t		heightSteps,
			double				heightFraction,
			const RegionDrawer& beside,
			WorkMesh&			out,
			WallBuildWork&		work
		) {
			const construction::WallGraphShape& shape = build.shape;
			const geometry::WallSegment&		wall = shape.geometrySegments[plan.segment];
			construction::WallNotchSpec			notch = shape.notches[door.notch];
			notch.openingHalfMm = 1; // nothing stands in it, and an outline cuts no opening of no thickness
			WallBuild alone;
			alone.shape.segments = {shape.segments[plan.segment]};
			alone.shape.geometrySegments = {wall};
			alone.shape.bands = geometry::resolveWallBands(alone.shape.geometrySegments, geometry::kDefaultMiterLimit);
			alone.shape.taperMm = {shape.taperMm[plan.segment]};
			alone.shape.notches = {notch};
			alone.shape.origin = shape.origin;
			alone.config = build.config;
			alone.look = build.look;
			alone.wallLift = build.wallLift;
			alone.pixelsPerMeter = build.pixelsPerMeter;
			alone.wallHeightMeters = build.wallHeightMeters;
			alone.fullHeightSteps = build.fullHeightSteps;
			alone.segmentColors = {build.segmentColors[plan.segment]};
			alone.openings = {build.openings[door.notch]};
			alone.openingStyle = build.openingStyle;
			WallForms forms;
			forms.heightSteps.assign(1, heightSteps);
			forms.line.assign(1, 0);
			forms.region.assign(1, 0);
			forms.wireframe.assign(1, 0);
			const std::vector<NotchPlan>					clear{{.form = NotchForm::Clear, .segment = 0, .from = 0.0, .to = plan.to}};
			const std::vector<std::size_t>					onlyWall{0};
			const std::vector<std::vector<geometry::WallGap>> gaps(1, {gapOf(wall, notch)});
			const geometry::WallRegionOutlines cutThrough = geometry::wallRegionOutlines(alone.shape.geometrySegments, gaps, alone.shape.bands, onlyWall, {});
			const geometry::WallRegionOutlines uncut = geometry::wallRegionOutlines(alone.shape.geometrySegments, {}, alone.shape.bands, onlyWall, {});
			std::vector<construction::OpeningId> flushed;
			RegionDrawer						 drawer(
				alone, forms, cutThrough, 0, onlyWall, clear, {.heightFraction = heightFraction, .pieceOf = &beside, .overHeads = &uncut}, out, work, flushed
			);
			return drawer.draw() && flushed.empty();
		}

		/// Which band edges each triangle of a view is cut at. A triangle is cut where its strip changes, and where one it
		/// shares a side with is cut across that side: both have the point there, so no piece's corner lies along
		/// another's uncut side. A band edge that only parts strips elsewhere cuts nothing: beside a wall a hair off north
		/// to south, whose bands are a thousandth of their width, the walls it meets would be cut a thousand times.
		class BandCuts {
		  public:
			using Corners = std::array<ClipVertex, 3>;

			/// The next triangle, cut nowhere yet. `edges` are the band edges it may be cut at, ascending.
			void add(const Corners& corners, std::span<const std::size_t> edges) {
				const std::size_t triangle = firstEdge.size() - 1;
				bandEdges.insert(bandEdges.end(), edges.begin(), edges.end());
				firstEdge.push_back(bandEdges.size());
				if (edges.empty()) {
					return;
				}
				for (std::size_t side = 0; side < 3; ++side) {
					sides.push_back({keyOf(corners[side].position, corners[(side + 1) % 3].position), triangle, side});
				}
			}
			/// Finds which triangles share their sides, after the last is added.
			void join() {
				std::sort(sides.begin(), sides.end(), [](const Side& left, const Side& right) { return left.ends < right.ends; });
				sharing.assign((firstEdge.size() - 1) * 3, {});
				for (std::size_t first = 0, past = 0; first < sides.size(); first = past) {
					while (past < sides.size() && sides[past].ends == sides[first].ends) {
						++past;
					}
					for (std::size_t side = first; side < past; ++side) {
						sharing[sides[side].triangle * 3 + sides[side].side] = {first, past};
					}
				}
				cuts.assign(bandEdges.size(), 0);
			}
			/// Cuts the triangle at the band edge `edge`, whose x is `line`, and whatever shares a side with it there.
			void cut(std::size_t triangle, std::size_t edge, float line) {
				waiting.push_back(triangle);
				while (!waiting.empty()) {
					const std::size_t next = waiting.back();
					waiting.pop_back();
					const auto last = bandEdges.begin() + static_cast<std::ptrdiff_t>(firstEdge[next + 1]);
					const auto found = std::lower_bound(bandEdges.begin() + static_cast<std::ptrdiff_t>(firstEdge[next]), last, edge);
					if (found == last || *found != edge) {
						continue;
					}
					std::uint8_t& isCut = cuts[static_cast<std::size_t>(found - bandEdges.begin())];
					if (isCut != 0) {
						continue;
					}
					isCut = 1;
					for (std::size_t side = 0; side < 3; ++side) {
						const auto [first, past] = sharing[next * 3 + side];
						const std::array<float, 4>& ends = sides[first].ends;
						if ((ends[0] - line) * (ends[2] - line) < 0.0F) {
							for (std::size_t other = first; other < past; ++other) {
								waiting.push_back(sides[other].triangle);
							}
						}
					}
				}
			}
			/// Appends the band edges the triangle is cut at, ascending.
			void appendTo(std::vector<std::size_t>& edges, std::size_t triangle) const {
				for (std::size_t edge = firstEdge[triangle]; edge < firstEdge[triangle + 1]; ++edge) {
					if (cuts[edge] != 0) {
						edges.push_back(bandEdges[edge]);
					}
				}
			}

		  private:
			struct Side {
				std::array<float, 4> ends{}; // in one order whichever triangle it is of
				std::size_t			 triangle = 0;
				std::size_t			 side = 0;
			};
			static std::array<float, 4> keyOf(glm::vec2 from, glm::vec2 to) {
				return from.x < to.x || (from.x == to.x && from.y < to.y) ? std::array{from.x, from.y, to.x, to.y}
																		  : std::array{to.x, to.y, from.x, from.y};
			}

			std::vector<std::size_t>						 bandEdges; // every triangle's, in order
			std::vector<std::size_t>						 firstEdge{0};
			std::vector<std::uint8_t>						 cuts; // whether each is cut there
			std::vector<Side>								 sides;
			std::vector<std::pair<std::size_t, std::size_t>> sharing; // by triangle and side, the run of `sides` alike
			std::vector<std::size_t>						 waiting;
		};

		/// Section 8.2: every triangle to the strip its unlifted source lies in. A triangle is cut at the band edges its
		/// strip changes across (BandCuts); between two cuts its piece goes whole to the strip under its middle, set back
		/// down by its lift plane, or for a stroke to its edge's strip. A wall square to the screen is one strip and
		/// keeps its triangles whole. Each strip is left in the order its parts paint in (paintNearerLast). False when a
		/// band holds no strip to take a piece.
		bool cutIntoStrips(
			const WorkMesh&				  whole,
			const assets::StripCut&		  cut,
			std::span<const PaintedPart>  parts,
			std::span<const std::uint8_t> regionsMeet,
			std::size_t					  regionCount,
			const GroundSlopes&			  slopes,
			std::vector<StripMesh>&		  strips
		) {
			const std::vector<assets::StripBand>& bands = cut.bands;
			strips.assign(cut.strips.size(), {});
			if (whole.indices.empty()) {
				return true;
			}
			if (bands.empty()) {
				return false;
			}
			constexpr std::uint32_t kNowhere = std::numeric_limits<std::uint32_t>::max();
			constexpr float			kUnbounded = std::numeric_limits<float>::infinity();
			// Whether the strips of a band, north to south, are other than the next band's.
			std::vector<std::uint8_t> cutAfter(bands.size(), 0);
			for (std::size_t band = 0; band + 1 < bands.size(); ++band) {
				const auto held = [](const assets::StripInterval& interval) { return interval.strip != assets::kNoStrip; };
				auto	   here = std::find_if(bands[band].intervals.begin(), bands[band].intervals.end(), held);
				auto	   next = std::find_if(bands[band + 1].intervals.begin(), bands[band + 1].intervals.end(), held);
				while (here != bands[band].intervals.end() && next != bands[band + 1].intervals.end() && here->strip == next->strip) {
					here = std::find_if(here + 1, bands[band].intervals.end(), held);
					next = std::find_if(next + 1, bands[band + 1].intervals.end(), held);
				}
				cutAfter[band] = here != bands[band].intervals.end() || next != bands[band + 1].intervals.end() ? 1 : 0;
			}
			/// A triangle as it is cut: its corners, the bands it has area in, and its x range.
			struct Spanning {
				std::array<std::uint32_t, 3> vertices{};
				std::array<ClipVertex, 3>	 corners{};
				std::size_t					 first = 0;
				std::size_t					 last = 0;
				float						 lowest = std::numeric_limits<float>::infinity();
				float						 highest = -std::numeric_limits<float>::infinity();
			};
			const auto spanningOf = [&](std::size_t triangle) {
				Spanning spanning{.vertices = {whole.indices[triangle], whole.indices[triangle + 1], whole.indices[triangle + 2]}};
				for (std::uint8_t corner = 0; corner < 3; ++corner) {
					const std::uint32_t vertex = spanning.vertices[corner];
					spanning.corners[corner] = {
						.position = whole.positions[vertex], .color = whole.colors[vertex], .from = corner, .to = kCorner
					};
					spanning.lowest = std::min(spanning.lowest, whole.positions[vertex].x);
					spanning.highest = std::max(spanning.highest, whole.positions[vertex].x);
				}
				// The first band reaches left of the collider and the last right of it.
				spanning.first = static_cast<std::size_t>(
					std::upper_bound(
						bands.begin(),
						bands.end() - 1,
						spanning.lowest,
						[](float x, const assets::StripBand& band) { return x < band.maxX; }
					) -
					bands.begin()
				);
				spanning.last = std::max(
					spanning.first,
					static_cast<std::size_t>(
						std::lower_bound(
							bands.begin(),
							bands.end() - 1,
							spanning.highest,
							[](const assets::StripBand& band, float x) { return band.maxX < x; }
						) -
						bands.begin()
					)
				);
				return spanning;
			};
			/// The bands from one place the strips change to the next, ending at `to`, and the triangle's strip in them.
			struct Stretch {
				std::size_t	  to = 0;
				std::uint32_t strip = 0;
			};
			std::vector<Stretch>	 stretches;		// every triangle's, in order
			std::vector<std::size_t> stretchesFrom; // where each triangle's start
			std::vector<std::size_t> edges;
			BandCuts				 cuts;
			std::size_t				 sourceAt = 0;
			for (std::size_t triangle = 0; triangle + 2 < whole.indices.size(); triangle += 3) {
				while (sourceAt + 1 < whole.sources.size() && whole.sources[sourceAt + 1].firstIndex <= triangle) {
					++sourceAt;
				}
				const TriangleSource source = whole.sources.empty() ? TriangleSource{} : whole.sources[sourceAt].source;
				const Spanning		 spanning = spanningOf(triangle);
				stretchesFrom.push_back(stretches.size());
				for (std::size_t from = spanning.first, to = spanning.first; to <= spanning.last; ++to) {
					if (to != spanning.last && cutAfter[to] == 0) {
						continue;
					}
					const double left = from == spanning.first ? spanning.lowest : std::max(spanning.lowest, bands[from - 1].maxX);
					const double right = to == spanning.last ? spanning.highest : std::min(spanning.highest, bands[to].maxX);
					const double x = (left + right) * 0.5;
					std::size_t	 under = from;
					while (under < to && static_cast<double>(bands[under].maxX) < x) {
						++under;
					}
					const auto [top, bottom] = triangleSpanAt(spanning.corners, x);
					const double		y = (top + bottom) * 0.5;
					const std::uint32_t strip =
						(source.alongEdge ? stripBeside(bands, source, {x, y}) : stripAt(bands[under], x, y + source.plane.at(glm::dvec2{x, y}))).strip;
					if (strip == assets::kNoStrip) {
						return false;
					}
					stretches.push_back({.to = to, .strip = strip});
					from = to + 1;
				}
				edges.clear();
				for (std::size_t at = stretchesFrom.back(); at + 1 < stretches.size(); ++at) {
					edges.push_back(stretches[at].to);
				}
				cuts.add(spanning.corners, edges);
			}
			stretchesFrom.push_back(stretches.size());
			cuts.join();
			for (std::size_t triangle = 0; triangle + 2 < whole.indices.size(); triangle += 3) {
				for (std::size_t at = stretchesFrom[triangle / 3]; at + 1 < stretchesFrom[triangle / 3 + 1]; ++at) {
					if (stretches[at].strip != stretches[at + 1].strip) {
						cuts.cut(triangle / 3, stretches[at].to, bands[stretches[at].to].maxX);
					}
				}
			}

			// A source vertex is shared by the whole triangles of one strip; the last strip it went to is the one its
			// next triangle most often goes to.
			std::vector<std::uint32_t> keptStrip(whole.positions.size(), kNowhere);
			std::vector<std::uint32_t> keptIndex(whole.positions.size(), 0);
			std::vector<ClipVertex>	   polygon;
			std::vector<ClipVertex>	   spare;
			std::size_t				   partAt = 0;
			std::size_t				   doorAt = 0; // past the last that starts by the triangle
			sourceAt = 0;
			for (std::size_t triangle = 0; triangle + 2 < whole.indices.size(); triangle += 3) {
				while (sourceAt + 1 < whole.sources.size() && whole.sources[sourceAt + 1].firstIndex <= triangle) {
					++sourceAt;
				}
				while (partAt + 1 < whole.parts.size() && whole.parts[partAt + 1].firstIndex <= triangle) {
					++partAt;
				}
				while (doorAt < whole.doors.size() && whole.doors[doorAt].firstIndex <= triangle) {
					++doorAt;
				}
				const DoorTag			 tag = doorAt == 0 ? kAlways : whole.doors[doorAt - 1].tag;
				const std::uint32_t		 part = whole.parts[partAt].part;
				const TriangleSource	 source = whole.sources.empty() ? TriangleSource{} : whole.sources[sourceAt].source;
				const Spanning			 spanning = spanningOf(triangle);
				std::size_t				 stretch = stretchesFrom[triangle / 3];
				edges.clear();
				cuts.appendTo(edges, triangle / 3);
				edges.push_back(spanning.last);
				std::size_t from = spanning.first;
				for (const std::size_t to : edges) {
					while (stretches[stretch].to < to) {
						++stretch;
					}
					const std::uint32_t strip = stretches[stretch].strip;
					StripMesh&			out = strips[strip];
					if (edges.size() == 1) {
						out.enter(part, tag);
						for (const std::uint32_t corner : spanning.vertices) {
							out.hold(whole.positions[corner], groundOf(source, glm::dvec2(whole.positions[corner])), slopes);
							if (keptStrip[corner] != strip) {
								keptStrip[corner] = strip;
								keptIndex[corner] = out.add(whole.positions[corner], whole.colors[corner]);
							}
							out.indices.push_back(keptIndex[corner]);
						}
						out.tags.push_back(tag);
					} else {
						clipToBands(
							spanning.corners,
							from == spanning.first ? -kUnbounded : bands[from - 1].maxX,
							to == spanning.last ? kUnbounded : bands[to].maxX,
							polygon,
							spare
						);
						if (polygon.size() >= 3) {
							out.enter(part, tag);
							std::uint32_t last = 0;
							for (const ClipVertex& vertex : polygon) {
								out.hold(vertex.position, groundOf(source, glm::dvec2(vertex.position)), slopes);
								last = out.add(vertex.position, vertex.color);
							}
							const std::uint32_t base = last + 1 - static_cast<std::uint32_t>(polygon.size());
							for (std::uint32_t corner = 2; corner < polygon.size(); ++corner) {
								out.indices.insert(out.indices.end(), {base, base + corner - 1, base + corner});
								out.tags.push_back(tag);
							}
						}
					}
					from = to + 1;
				}
			}
			for (StripMesh& strip : strips) {
				paintNearerLast(strip, parts, regionsMeet, regionCount, slopes);
			}
			return true;
		}

		cedar::TessellatedMesh toMesh(std::vector<glm::vec2>&& positions, std::vector<cedar::Color>&& colors, std::span<const std::uint32_t> indices) {
			cedar::TessellatedMesh mesh;
			mesh.vertices = std::move(positions);
			mesh.colors = std::move(colors);
			mesh.indices.reserve(indices.size());
			for (const std::uint32_t index : indices) {
				mesh.indices.push_back(static_cast<std::uint16_t>(index));
			}
			return mesh;
		}

		/// Section 7.7: a strip with more vertices than a chunk may hold, in either of its meshes (7.10), hands its last triangles on to the empty strip
		/// after it at its anchor, one of those wallStripCut leaves it.
		void handOn(std::vector<StripMesh>& strips, const assets::StripCut& cut, std::uint32_t limit) {
			constexpr std::uint32_t kNotMoved = std::numeric_limits<std::uint32_t>::max();
			for (std::size_t strip = 0; strip + 1 < strips.size(); ++strip) {
				StripMesh& next = strips[strip + 1];
				if (std::max(strips[strip].positions.size(), strips[strip].openPositions.size()) <= limit || !next.indices.empty() || cut.strips[strip + 1].anchorLocalY != cut.strips[strip].anchorLocalY) {
					continue;
				}
				const StripMesh			   full = std::exchange(strips[strip], {});
				std::vector<std::uint32_t> movedTo(full.positions.size(), kNotMoved);
				std::vector<std::uint32_t> openMovedTo(full.openPositions.size(), kNotMoved);
				StripMesh*				   to = &strips[strip];
				for (std::size_t triangle = 0; triangle + 2 < full.indices.size(); triangle += 3) {
					if (to != &next && std::max(to->positions.size(), to->openPositions.size()) + 3 > limit) {
						to = &next;
						std::fill(movedTo.begin(), movedTo.end(), kNotMoved);
						std::fill(openMovedTo.begin(), openMovedTo.end(), kNotMoved);
					}
					const DoorTag tag = full.tags[triangle / 3];
					const bool	  open = isOpenTag(tag);
					to->enter(0, tag); // the runs are done with: the order is settled
					for (std::size_t corner = triangle; corner < triangle + 3; ++corner) {
						const std::uint32_t vertex = full.indices[corner];
						std::uint32_t&		moved = (open ? openMovedTo : movedTo)[vertex];
						if (moved == kNotMoved) {
							moved = open ? to->add(full.openPositions[vertex], full.openColors[vertex]) : to->add(full.positions[vertex], full.colors[vertex]);
						}
						to->indices.push_back(moved);
					}
					to->tags.push_back(tag);
				}
			}
		}

		/// Sections 7.7 and 8.2: the strips in their order, each one contiguous index range of its chunk with the box of
		/// what it draws, a chunk started before a strip would take it past the budget. Section 7.10: what is drawn while a
		/// door shows open is in the chunk's other mesh, and each strip lists its doors' pieces by where they are drawn.
		void packChunks(
			std::vector<StripMesh>&& strips, const assets::StripCut& cut, std::span<const construction::WallNotchSpec> notches, std::uint32_t budget, WallView& view
		) {
			StripMesh				   held;
			std::vector<std::uint32_t> openIndices;
			const auto				   close = [&]() {
				view.vertexCount += static_cast<std::uint32_t>(held.positions.size());
				view.openVertexCount += static_cast<std::uint32_t>(held.openPositions.size());
				view.chunks.push_back(
					{.mesh = toMesh(std::move(held.positions), std::move(held.colors), held.indices),
					 .whenOpen = toMesh(std::move(held.openPositions), std::move(held.openColors), openIndices)}
				);
				held = StripMesh{};
				openIndices.clear();
			};
			view.strips.reserve(strips.size());
			for (std::size_t strip = 0; strip < strips.size(); ++strip) {
				const StripMesh& piece = strips[strip];
				if ((!held.positions.empty() || !held.openPositions.empty()) &&
					std::max(held.positions.size() + piece.positions.size(), held.openPositions.size() + piece.openPositions.size()) > budget) {
					close();
				}
				assets::ViewStrip range{
					.firstIndex = static_cast<std::uint32_t>(held.indices.size()),
					.indexCount = 0,
					.anchorLocalY = cut.strips[strip].anchorLocalY,
					.minX = std::numeric_limits<float>::max(),
					.maxX = std::numeric_limits<float>::lowest(),
					.minY = std::numeric_limits<float>::max(),
					.maxY = std::numeric_limits<float>::lowest(),
				};
				const auto base = static_cast<std::uint32_t>(held.positions.size());
				for (const glm::vec2 position : piece.positions.empty() ? piece.openPositions : piece.positions) {
					range.minX = std::min(range.minX, position.x);
					range.maxX = std::max(range.maxX, position.x);
					range.minY = std::min(range.minY, position.y);
					range.maxY = std::max(range.maxY, position.y);
				}
				held.positions.insert(held.positions.end(), piece.positions.begin(), piece.positions.end());
				held.colors.insert(held.colors.end(), piece.colors.begin(), piece.colors.end());
				const auto openBase = static_cast<std::uint32_t>(held.openPositions.size());
				held.openPositions.insert(held.openPositions.end(), piece.openPositions.begin(), piece.openPositions.end());
				held.openColors.insert(held.openColors.end(), piece.openColors.begin(), piece.openColors.end());
				const auto	 firstDoorPiece = static_cast<std::uint32_t>(view.doorPieces.size());
				std::uint32_t drawnAlways = 0; // of the strip's own indices, the shut doors' too
				for (std::size_t triangle = 0; triangle < piece.tags.size(); ++triangle) {
					const DoorTag				tag = piece.tags[triangle];
					const bool					open = isOpenTag(tag);
					std::vector<std::uint32_t>& into = open ? openIndices : held.indices;
					if (tag != kAlways) {
						const construction::OpeningId door = notches[notchOf(tag)].opening;
						const auto					  at = static_cast<std::uint32_t>(held.indices.size());
						const auto					  first = static_cast<std::uint32_t>(into.size());
						const bool					  goesOn = view.doorPieces.size() > firstDoorPiece && view.doorPieces.back().door == door &&
											view.doorPieces.back().open == open &&
											view.doorPieces.back().firstIndex + view.doorPieces.back().indexCount == first &&
											(!open || view.doorPieces.back().at == at);
						if (!goesOn) {
							view.doorPieces.push_back({.door = door, .open = open, .firstIndex = first, .indexCount = 0, .at = at});
						}
						view.doorPieces.back().indexCount += 3;
					}
					for (std::size_t corner = triangle * 3; corner < triangle * 3 + 3; ++corner) {
						into.push_back((open ? openBase : base) + piece.indices[corner]);
					}
					drawnAlways += open ? 0U : 3U;
				}
				range.indexCount = drawnAlways;
				view.strips.push_back(
					{.chunk = static_cast<std::uint16_t>(view.chunks.size()),
					 .range = range,
					 .firstDoorPiece = firstDoorPiece,
					 .doorPieceCount = static_cast<std::uint32_t>(view.doorPieces.size()) - firstDoorPiece}
				);
			}
			if (!held.positions.empty() || !held.openPositions.empty()) {
				close();
			}
		}

	} // namespace

	WallLook nextWallLook(WallLook look) {
		const auto shown = std::find(kWallLooks.begin(), kWallLooks.end(), look);
		return shown == kWallLooks.end() || std::next(shown) == kWallLooks.end() ? kWallLooks.front() : *std::next(shown);
	}

	const char* wallViewName(WallLook look) {
		switch (look) {
			case WallLook::ShortWalls:
				return "short";
			case WallLook::FullHeight:
				return "full";
		}
		return "";
	}

	float wallLiftFor(WallLook look, const assets::ViewConfig& config) {
		return look == WallLook::ShortWalls ? config.walls.shortLift : config.heightRatio;
	}

	float wallStrokeReachMeters(const assets::ViewConfig& config, float pixelsPerMeter) {
		const float width =
			std::max({config.outlineWidthMeters, config.outlineTopWidthMeters, config.lineMinimumMeters(pixelsPerMeter)});
		return assets::kFeatherMitreLimit * (width + 1.0F / pixelsPerMeter) * 0.5F;
	}

	assets::StripCut wallStripCut(const construction::WallGraphShape& shape, const assets::ViewConfig& config) {
		// The footprint's loops come one after another, each closed: an edge that ends where its loop started ends it.
		std::vector<std::vector<glm::vec2>> rings;
		bool								open = false;
		Vec2i64								start;
		for (const geometry::OutlineEdge& edge : shape.footprint) {
			if (!open) {
				rings.emplace_back();
				start = edge.from;
				open = true;
			}
			rings.back().push_back(onScreen(toDouble(edge.from), shape.origin, 0.0));
			open = !(edge.to == start);
		}
		assets::StripCut cut = assets::cutDepthStrips(rings, config);

		// A side a few millimetres off north to south has a strip a millimetre or two wide beside its own at the same
		// anchor, with its lines partly in each: as one strip they keep the building's own order.
		std::vector<std::uint32_t>		joinedTo;
		std::vector<assets::DepthStrip> joined;
		for (const assets::DepthStrip& strip : cut.strips) {
			if (!joined.empty() && joined.back().anchorLocalY == strip.anchorLocalY && joined.back().bandMaxX == strip.bandMinX &&
				std::min(joined.back().maxX - joined.back().minX, strip.maxX - strip.minX) <= config.depthStripMergeMeters) {
				assets::DepthStrip& wider = joined.back();
				wider.maxX = strip.maxX;
				wider.bandMaxX = strip.bandMaxX;
				wider.backLocalY = std::max(wider.backLocalY, strip.backLocalY);
				wider.minY = std::min(wider.minY, strip.minY);
				wider.maxY = std::max(wider.maxY, strip.maxY);
			} else {
				joined.push_back(strip);
			}
			joinedTo.push_back(static_cast<std::uint32_t>(joined.size() - 1));
		}

		// Section 7.7: a strip is drawn from one chunk, and only openings can fill one: a wall is a few triangles however
		// long it is, and a door or a window up to some three hundred vertices. A strip with room for many is followed by
		// empty ones at its anchor, which take what its chunk has no room for (handOn). By its walls' length and not by
		// the openings there are, since a graph keeps its cut when one is added: the length its area is at the thinnest
		// wall's thickness, never less than there is.
		constexpr double kWallAStripMeters = 100.0;
		std::int64_t	 thinnestMm = std::numeric_limits<std::int64_t>::max();
		for (const geometry::WallSegment& segment : shape.geometrySegments) {
			thinnestMm = std::min<std::int64_t>(thinnestMm, 2 * segment.halfThicknessMm);
		}
		std::vector<double> squareMeters(joined.size(), 0.0);
		for (assets::StripBand& band : cut.bands) {
			const float middle = (band.minX + band.maxX) * 0.5F;
			for (assets::StripInterval& interval : band.intervals) {
				interval.strip = joinedTo[interval.strip];
				squareMeters[interval.strip] += static_cast<double>(band.maxX - band.minX) * (interval.south.yAt(middle) - interval.north.yAt(middle));
			}
		}
		std::vector<std::uint32_t> placeOf;
		cut.strips.clear();
		for (std::size_t strip = 0; strip < joined.size(); ++strip) {
			placeOf.push_back(static_cast<std::uint32_t>(cut.strips.size()));
			const double wallMeters = squareMeters[strip] * 1000.0 / static_cast<double>(thinnestMm);
			cut.strips.insert(cut.strips.end(), 1 + static_cast<std::size_t>(wallMeters / kWallAStripMeters), joined[strip]);
		}
		for (assets::StripBand& band : cut.bands) {
			for (assets::StripInterval& interval : band.intervals) {
				interval.strip = placeOf[interval.strip];
			}
		}
		return cut;
	}

	WallPrism wallPrism(
		const construction::WallGraphShape& shape, std::vector<std::vector<geometry::RegionEdge>> loops, std::span<const std::int64_t> taperMm,
		double liftMeters, double faceMinimum
	) {
		WallPrism prism;
		prism.loops = std::move(loops);
		std::vector<std::vector<std::int64_t>> tapers = geometry::edgeTapersMm(shape.geometrySegments, shape.bands, prism.loops, taperMm);
		std::vector<std::vector<Vec2i64>>	   points;
		prism.insetsMm.resize(prism.loops.size());
		for (std::size_t loop = 0; loop < prism.loops.size(); ++loop) {
			geometry::joinCollinearEdges(prism.loops[loop], tapers[loop]);
			points.push_back(geometry::loopPoints(prism.loops[loop]));
			for (std::size_t edge = 0; edge < prism.loops[loop].size(); ++edge) {
				const double normalY = outwardNormal(prism.loops[loop][edge].from, prism.loops[loop][edge].to).y;
				prism.insetsMm[loop].push_back(heldInsetMm(normalY, tapers[loop][edge], liftMeters, faceMinimum));
			}
		}
		prism.outline = geometry::insetOutline(points, prism.insetsMm);
		prism.segmentInsetMm.assign(taperMm.begin(), taperMm.end());
		if (!prism.outline.simple) {
			for (std::size_t loop = 0; loop < prism.loops.size(); ++loop) {
				if (prism.outline.loops[loop].collapsed) {
					prism.insetsMm[loop].assign(prism.loops[loop].size(), 0);
					for (const geometry::RegionEdge& edge : prism.loops[loop]) {
						prism.segmentInsetMm[edge.index] = 0;
					}
				}
			}
			prism.outline = geometry::insetOutline(points, prism.insetsMm);
		}
		for (std::size_t loop = 0; loop < prism.loops.size(); ++loop) {
			for (std::size_t edge = 0; edge < prism.loops[loop].size(); ++edge) {
				// An opening spans the cap as drawn: its wall's largest inset, the held one included.
				if (prism.loops[loop][edge].kind != geometry::RegionEdgeKind::Seam) {
					std::int64_t& held = prism.segmentInsetMm[prism.loops[loop][edge].index];
					held = std::max(held, prism.insetsMm[loop][edge]);
				}
			}
		}
		return prism;
	}

	WallFaces wallFaces(const WallPrism& prism) {
		WallFaces faces(prism.loops.size());
		for (std::size_t loop = 0; loop < prism.loops.size(); ++loop) {
			for (std::size_t edge = 0; edge < prism.loops[loop].size(); ++edge) {
				const std::int64_t								 insetMm = prism.insetsMm[loop][edge];
				std::vector<std::vector<geometry::RaisedPoint>>& rings = faces[loop].emplace_back();
				// A face with no inset has no ground of its own: it stands on its edge's line (section 5.4).
				if (insetMm <= 0) {
					rings = prism.outline.upright[loop][edge];
					continue;
				}
				for (const geometry::Ring& ring : prism.outline.faces[loop][edge]) {
					std::vector<geometry::RaisedPoint>& raised = rings.emplace_back();
					for (const Vec2i64 point : ring) {
						raised.push_back({.point = point, .raise = faceRaise(point, prism.outline.loops[loop], edge, static_cast<double>(insetMm))});
					}
				}
			}
		}
		return faces;
	}

	void wallDrawRanges(
		std::span<const WallViewStrip>					strips,
		std::span<const WallDoorPiece>					doorPieces,
		const std::unordered_set<construction::OpeningId>& openDoors,
		std::vector<WallDrawRange>&						out
	) {
		out.clear();
		if (strips.empty()) {
			return;
		}
		const auto add = [&](bool open, std::uint32_t from, std::uint32_t to) {
			if (from >= to) {
				return;
			}
			if (!out.empty() && out.back().open == open && out.back().firstIndex + out.back().indexCount == from) {
				out.back().indexCount += to - from;
				return;
			}
			out.push_back({.open = open, .firstIndex = from, .indexCount = to - from});
		};
		std::uint32_t at = strips.front().range.firstIndex;
		if (!openDoors.empty()) {
			for (const WallViewStrip& strip : strips) {
				for (const WallDoorPiece& piece : doorPieces.subspan(strip.firstDoorPiece, strip.doorPieceCount)) {
					if (!openDoors.contains(piece.door)) {
						continue;
					}
					add(false, at, piece.at);
					if (piece.open) {
						add(true, piece.firstIndex, piece.firstIndex + piece.indexCount);
						at = piece.at;
					} else {
						at = piece.at + piece.indexCount;
					}
				}
			}
		}
		add(false, at, strips.back().range.firstIndex + strips.back().range.indexCount);
	}

	WallView buildWallView(const WallBuild& build) {
		WallView							view;
		const construction::WallGraphShape& shape = build.shape;
		if (shape.footprint.empty()) {
			return view;
		}
		assert(build.pixelsPerMeter > 0.0F && "a wall view is built at a level's density, and every level is over zero");

		// Section 7.5: a region's walls that stand are outlined together; its line walls are drawn from their
		// centrelines, so every line's band and the junctions drawn with a line go to one region nothing is drawn from.
		const WallForms						  forms = wallForms(build);
		const std::size_t					  lineRegion = build.regions.size();
		std::vector<std::size_t>			  regionOf(shape.segments.size(), 0);
		std::vector<std::vector<std::size_t>> standing(build.regions.size());
		for (std::size_t region = 0; region < build.regions.size(); ++region) {
			for (const std::size_t member : build.regions[region].members) {
				regionOf[member] = forms.line[member] != 0 ? lineRegion : region;
				if (forms.line[member] == 0) {
					standing[region].push_back(member);
				}
			}
		}
		std::vector<std::size_t> owners;
		owners.reserve(shape.bands.junctionSegments.size());
		for (const std::vector<std::size_t>& meeting : shape.bands.junctionSegments) {
			owners.push_back(junctionOwner(meeting, forms));
		}
		std::vector<std::size_t> fillOwners;
		fillOwners.reserve(shape.fills.size());
		for (std::size_t fill = 0; fill < shape.fills.size(); ++fill) {
			fillOwners.push_back(fillOwner(shape, fill, forms));
		}
		const LineSeams seams = lineSeams(shape, forms, fillOwners);
		const auto heightFractionOf = [&](std::size_t region) {
			return static_cast<double>(build.regions[region].heightSteps) / static_cast<double>(build.fullHeightSteps);
		};
		// Section 5.2: a built opening as thick as the cap beside it is a gap in its wall, from one face to the other.
		const std::vector<NotchPlan>					plans = notchPlans(build, forms);
		std::vector<std::vector<geometry::WallGap>> gaps;
		for (std::size_t notch = 0; notch < shape.notches.size(); ++notch) {
			if (shape.notches[notch].built && plans[notch].form == NotchForm::Through) {
				gaps.resize(shape.segments.size());
				gaps[plans[notch].segment].push_back(gapOf(shape.geometrySegments[plans[notch].segment], shape.notches[notch]));
			}
		}
		const geometry::WallRegionOutlines outlines =
			geometry::wallRegionOutlines(shape.geometrySegments, gaps, shape.bands, regionOf, owners, shape.fills, fillOwners);

		std::vector<std::size_t> order;
		for (std::size_t region = 0; region < build.regions.size(); ++region) {
			if (build.regions[region].heightSteps > 0) {
				order.push_back(region);
			}
		}
		std::stable_sort(order.begin(), order.end(), [&](std::size_t first, std::size_t second) {
			return build.regions[first].heightSteps < build.regions[second].heightSteps;
		});

		// Sections 5.3 and 7.7: a graph with any region that cannot be drawn is not drawn with height at all; the
		// committed pass draws it as bare lines. Every region's problem is named.
		const std::string graphName = "Wall graph from segment " + std::to_string(shape.segments.front());
		std::vector<std::string>			 problems;
		std::vector<construction::OpeningId> flushed;
		WorkMesh							 whole;
		// Section 8.4: what paints as one, and the regions that meet at a point, which keep the order built.
		std::vector<PaintedPart>  parts;
		const auto				  beginPart = [&](const PaintedPart& part) {
			   whole.beginPart(static_cast<std::uint32_t>(parts.size()));
			   parts.push_back(part);
		};
		const std::size_t		  regionCount = build.regions.size();
		std::vector<std::size_t>  drawnRegionOf(shape.segments.size(), 0);
		for (std::size_t region = 0; region < regionCount; ++region) {
			for (const std::size_t member : build.regions[region].members) {
				drawnRegionOf[member] = region;
			}
		}
		std::vector<std::uint8_t> regionsMeet(regionCount * regionCount, 0);
		for (const geometry::WallSegment& wall : shape.geometrySegments) {
			for (const Vec2i64 point : {wall.a, wall.b}) {
				const std::vector<std::size_t> meeting = forms.meetingAt(point);
				for (const std::size_t one : meeting) {
					for (const std::size_t other : meeting) {
						regionsMeet[drawnRegionOf[one] * regionCount + drawnRegionOf[other]] = 1;
					}
				}
			}
		}
		for (const geometry::WallFill& fill : shape.fills) {
			for (const std::size_t one : fill.segments) {
				for (const std::size_t other : fill.segments) {
					regionsMeet[drawnRegionOf[one] * regionCount + drawnRegionOf[other]] = 1;
				}
			}
		}
		// Height by height, lowest first, as the regions paint. A line is a wall's top, in front of any face as tall that
		// it crosses, so a height's lines follow its standing walls; a taller wall paints over both.
		for (std::size_t from = 0; from < order.size();) {
			std::size_t to = from;
			while (to < order.size() && build.regions[order[to]].heightSteps == build.regions[order[from]].heightSteps) {
				++to;
			}
			for (std::size_t index = from; index < to; ++index) {
				const std::size_t region = order[index];
				if (standing[region].empty()) {
					continue;
				}
				beginPart({.region = region});
				const double heightFraction = heightFractionOf(region);
				const double lift = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters) * heightFraction;
				const std::vector<DoorPlace> doors = doorPlaces(build, standing[region], plans, heightFraction, lift);
				WorkMesh					 withDoors;
				RegionDrawer				 drawer(
					build, forms, outlines, region, standing[region], plans, {.heightFraction = heightFraction}, doors.empty() ? whole : withDoors, view.work, flushed
				);
				if (!drawer.draw()) {
					problems.push_back(
						"the region from segment " + std::to_string(shape.segments[standing[region].front()]) +
						" insets away to fewer than three edges"
					);
					continue;
				}
				if (doors.empty()) {
					continue;
				}
				// Section 7.10: a door whose wall cannot be drawn with it open is drawn shut whatever it shows.
				std::vector<DoorPlace> opening;
				std::vector<WorkMesh>  clear;
				for (const DoorPlace& door : doors) {
					WorkMesh doorway;
					if (drawClearDoorway(build, door, plans[door.notch], build.regions[region].heightSteps, heightFraction, drawer, doorway, view.work)) {
						opening.push_back(door);
						clear.push_back(std::move(doorway));
					}
				}
				std::vector<DoorShare> open;
				open.reserve(opening.size());
				for (std::size_t door = 0; door < opening.size(); ++door) {
					open.emplace_back(clear[door], std::span<const DoorPlace>(&opening[door], 1), true, whole);
				}
				DoorShare shut(withDoors, opening, false, whole);
				for (DoorShare& doorway : open) {
					doorway.copyFaces();
				}
				shut.copyFaces();
				for (DoorShare& doorway : open) {
					doorway.copyTheRest();
				}
				shut.copyTheRest();
			}
			for (std::size_t index = from; index < to; ++index) {
				const std::size_t region = order[index];
				// Its line walls, one set for each run of them joined at their ends, a part each. Two sets of a region
				// share no end: a seam closure's fill joins them, or a wall of the region that stands does (a Heavy wall
				// between two Light ones, at a level where it stands and they are lines). Where a strip holds two sets,
				// as it does the length of two walls back to back across a fill, the nearer is painted over the farther.
				std::vector<std::size_t> setOf(shape.segments.size(), kNoLine);
				std::vector<std::size_t> joined;
				for (const std::size_t first : build.regions[region].members) {
					if (forms.line[first] == 0 || setOf[first] != kNoLine) {
						continue;
					}
					joined.assign(1, first);
					setOf[first] = first;
					for (std::size_t next = 0; next < joined.size(); ++next) {
						const geometry::WallSegment& wall = shape.geometrySegments[joined[next]];
						for (const Vec2i64 point : {wall.a, wall.b}) {
							for (const std::size_t other : forms.meetingAt(point)) {
								if (forms.line[other] != 0 && forms.region[other] == region && setOf[other] == kNoLine) {
									setOf[other] = first;
									joined.push_back(other);
								}
							}
						}
					}
					std::sort(joined.begin(), joined.end());
					beginPart({.region = region, .firstLine = first});
					drawLines(
						build,
						forms,
						{.members = joined, .runOf = forms.region, .run = region, .heightFraction = heightFractionOf(region), .seams = &seams},
						[&](std::span<const std::size_t> meeting) { return junctionOwner(meeting, forms); },
						whole
					);
				}
			}
			from = to;
		}

		// Section 7.8: the wireframes, after every wall that stands, so a wall under work shows its own over it.
		// Blueprints that meet, at a point or across a fill, are one wireframe whatever their steps: built, they will
		// be one wall.
		if (std::find(forms.wireframe.begin(), forms.wireframe.end(), 1) != forms.wireframe.end()) {
			static constexpr std::size_t kUngrouped = std::numeric_limits<std::size_t>::max();
			const WallForms				 finished = finishedForms(build, forms);
			std::vector<std::size_t>	 groupOf(shape.segments.size(), kUngrouped);
			std::vector<std::vector<std::size_t>> groups;
			for (std::size_t seed = 0; seed < shape.segments.size(); ++seed) {
				if (forms.wireframe[seed] == 0 || groupOf[seed] != kUngrouped) {
					continue;
				}
				std::vector<std::size_t> members{seed};
				groupOf[seed] = groups.size();
				for (std::size_t next = 0; next < members.size(); ++next) {
					const geometry::WallSegment& wall = shape.geometrySegments[members[next]];
					for (const Vec2i64 point : {wall.a, wall.b}) {
						for (const std::size_t other : forms.meetingAt(point)) {
							if (forms.wireframe[other] != 0 && groupOf[other] == kUngrouped) {
								groupOf[other] = groups.size();
								members.push_back(other);
							}
						}
					}
					for (const geometry::WallFill& fill : shape.fills) {
						if (std::find(fill.segments.begin(), fill.segments.end(), members[next]) == fill.segments.end()) {
							continue;
						}
						for (const std::size_t other : fill.segments) {
							if (forms.wireframe[other] != 0 && groupOf[other] == kUngrouped) {
								groupOf[other] = groups.size();
								members.push_back(other);
							}
						}
					}
				}
				std::sort(members.begin(), members.end());
				groups.push_back(std::move(members));
			}
			// A wireframe's line walls go to one region nothing is drawn from, as the standing drawing's do, and the
			// walls that are no wireframe to another.
			const std::size_t		 wireLines = groups.size();
			const std::size_t		 notWire = groups.size() + 1;
			std::vector<std::size_t> wireRegionOf(shape.segments.size(), notWire);
			std::vector<std::vector<std::size_t>> wireStanding(groups.size());
			for (std::size_t group = 0; group < groups.size(); ++group) {
				for (const std::size_t member : groups[group]) {
					wireRegionOf[member] = finished.line[member] != 0 ? wireLines : group;
					if (finished.line[member] == 0) {
						wireStanding[group].push_back(member);
					}
				}
			}
			const auto wireOwner = [&](std::span<const std::size_t> meeting) { return wireframeJunctionOwner(meeting, forms, finished); };
			std::vector<std::size_t> wireOwners;
			wireOwners.reserve(shape.bands.junctionSegments.size());
			for (const std::vector<std::size_t>& meeting : shape.bands.junctionSegments) {
				wireOwners.push_back(wireOwner(meeting));
			}
			std::vector<std::size_t> wireFillOwners;
			wireFillOwners.reserve(shape.fills.size());
			for (std::size_t fill = 0; fill < shape.fills.size(); ++fill) {
				wireFillOwners.push_back(wireframeFillOwner(shape, fill, forms, finished));
			}
			const LineSeams					   wireSeams = lineSeams(shape, finished, wireFillOwners);
			const std::vector<NotchPlan>	   wirePlans = notchPlans(build, finished);
			const geometry::WallRegionOutlines wireOutlines = geometry::wallRegionOutlines(
				shape.geometrySegments, gaps, shape.bands, wireRegionOf, wireOwners, shape.fills, wireFillOwners
			);
			for (std::size_t group = 0; group < groups.size(); ++group) {
				beginPart({.wireframe = true});
				if (!wireStanding[group].empty()) {
					RegionDrawer drawer(
						build, finished, wireOutlines, group, wireStanding[group], wirePlans, {.wireframe = true}, whole, view.work, flushed
					);
					if (!drawer.draw()) {
						problems.push_back(
							"the wireframe from segment " + std::to_string(shape.segments[wireStanding[group].front()]) +
							" insets away to fewer than three edges"
						);
					}
				}
				drawWireframeLines(
					build, finished, {.members = groups[group], .runOf = groupOf, .run = group, .seams = &wireSeams}, wireOwner, whole
				);
			}
		}
		assert(build.strips != nullptr && "a wall view is built with its graph's strip cut");
		if (problems.empty()) {
			std::vector<StripMesh> strips;
			if (cutIntoStrips(whole, *build.strips, parts, regionsMeet, regionCount, groundSlopes(shape.geometrySegments), strips)) {
				handOn(strips, *build.strips, build.chunkVertexLimit);
				packChunks(std::move(strips), *build.strips, shape.notches, build.chunkVertexBudget, view);
			} else {
				problems.emplace_back("a band of its footprint holds no depth strip");
			}
			for (const WallViewChunk& chunk : view.chunks) {
				const std::size_t vertices = std::max(chunk.mesh.vertices.size(), chunk.whenOpen.vertices.size());
				if (vertices > build.chunkVertexLimit) {
					problems.push_back("a chunk holds " + std::to_string(vertices) + " vertices, past the " + std::to_string(build.chunkVertexLimit) + " limit");
				}
			}
		}
		if (!flushed.empty()) {
			view.warning = graphName + " draws " + std::to_string(flushed.size()) + " opening(s) flush on the wall, the notch not fitting its outline: opening";
			for (const construction::OpeningId opening : flushed) {
				view.warning += " " + std::to_string(opening);
			}
		}
		if (!problems.empty()) {
			view.chunks.clear();
			view.strips.clear();
			view.doorPieces.clear();
			view.vertexCount = 0;
			view.openVertexCount = 0;
			view.error = graphName + " is drawn as bare lines:";
			for (std::size_t index = 0; index < problems.size(); ++index) {
				view.error += (index == 0 ? " " : "; ") + problems[index];
			}
		}
		return view;
	}

} // namespace worldview
