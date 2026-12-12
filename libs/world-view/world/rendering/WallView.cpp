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
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <span>
#include <string>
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
		/// where its edge does, not where its own triangles fall.
		struct TriangleSource {
			LiftPlane  plane;
			bool	   alongEdge = false;
			glm::dvec2 from{};
			glm::dvec2 to{};

			bool operator==(const TriangleSource&) const = default;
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

		struct FaceDraw {
			double						   southMm = 0.0; // the base edge's largest plan y: southern faces paint later
			std::vector<std::vector<geometry::RaisedPoint>> rings;		   // on the ground, each point with how far up it is
			cedar::Color			   color;
		};

		/// One built region drawn: faces, cap, highlight, openings, top stroke, silhouette (section 7.1).
		class RegionDrawer {
		  public:
			RegionDrawer(const WallBuild& build, const geometry::WallRegionOutlines& outlines, std::size_t region, WorkMesh& out, WallBuildWork& work)
				: build(build),
				  outlines(outlines),
				  region(region),
				  out(out),
				  work(work) {}

			/// False when the region's outline insets away to a defect.
			bool draw() {
				const construction::WallGraphShape& shape = build.shape;
				const construction::WallRegion&		wallRegion = build.regions[region];
				const double						heightFraction = static_cast<double>(wallRegion.heightSteps) / static_cast<double>(build.fullHeightSteps);
				liftMeters = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters) * heightFraction;

				// Section 7.5's ranges are decided on whole millimetres against the pixel keys, so a wall exactly at a limit
				// is on its upper side whatever the density's bits: a prism at the prism's least width, straight faces at a
				// lift of a face's least width.
				const double density = static_cast<double>(build.pixelsPerMeter);
				const auto	 atLeastPixels = [density](std::int64_t millimetres, double pixels) {
					  return static_cast<double>(millimetres) * density >= pixels * 1000.0;
				};
				const double			  facePixels = static_cast<double>(build.config.walls.faceMinimumPixels);
				const double			  prismPixels = 2.0 * facePixels + static_cast<double>(build.config.walls.capMinimumPixels);
				const double			  faceMinimum = facePixels / density;
				straightFacesShow = atLeastPixels(std::llround(liftMeters * 1000.0), facePixels);
				std::vector<std::int64_t> taperMm(shape.segments.size(), 0);
				for (std::size_t segment = 0; segment < shape.segments.size(); ++segment) {
					if (atLeastPixels(2 * shape.geometrySegments[segment].halfThicknessMm, prismPixels)) {
						taperMm[segment] = std::llround(static_cast<double>(shape.taperMm[segment]) * heightFraction);
					}
				}

				loops = outlines.regions[region];
				std::vector<std::vector<std::int64_t>> tapers = geometry::edgeTapersMm(shape.geometrySegments, shape.bands, loops, taperMm);
				std::vector<std::vector<Vec2i64>>	   points;
				insetsMm.assign(loops.size(), {});
				for (std::size_t loop = 0; loop < loops.size(); ++loop) {
					geometry::joinCollinearEdges(loops[loop], tapers[loop]);
					points.push_back(geometry::loopPoints(loops[loop]));
					for (std::size_t edge = 0; edge < loops[loop].size(); ++edge) {
						insetsMm[loop].push_back(heldInsetMm(loops[loop][edge], tapers[loop][edge], faceMinimum));
					}
				}
				// An opening spans the cap as drawn: its wall's largest inset, the held one included.
				segmentInsetMm = taperMm;
				for (std::size_t loop = 0; loop < loops.size(); ++loop) {
					for (std::size_t edge = 0; edge < loops[loop].size(); ++edge) {
						if (loops[loop][edge].kind != geometry::RegionEdgeKind::Seam) {
							std::int64_t& inset = segmentInsetMm[loops[loop][edge].index];
							inset = std::max(inset, insetsMm[loop][edge]);
						}
					}
				}
				strokeMinimumMeters = static_cast<double>(build.config.walls.strokeMinimumPixels) / density;
				featherMeters = 1.0 / density;
				prism = geometry::insetOutline(points, insetsMm);
				work.booleanPoints += prism.booleanPoints;
				if (!prism.simple) {
					return false;
				}
				capColor = build.segmentColors[wallRegion.members.front()];

				drawFaces();
				drawCap();
				drawHighlight();
				drawOpenings();
				drawStrokes();
				return true;
			}

		  private:
			/// Section 7.5: a visible face narrower than faceMinimumPixels is held at it by raising its inset.
			[[nodiscard]] std::int64_t heldInsetMm(const geometry::RegionEdge& edge, std::int64_t taper, double faceMinimum) const {
				if (taper <= 0) {
					return 0;
				}
				const double inset = static_cast<double>(taper) * 0.001;
				const double normalY = outwardNormal(edge.from, edge.to).y;
				const double width = inset + liftMeters * normalY;
				if (width > kNoWidthMeters && width < faceMinimum) {
					return std::llround((faceMinimum - liftMeters * normalY) * 1000.0);
				}
				return taper;
			}

			/// How far up edge `edge`'s face a plan point on it is: the fraction of the inset it lies in from the base edge.
			[[nodiscard]] static double faceRaise(Vec2i64 point, const geometry::InsetLoop& loop, std::size_t edge, double insetMm) {
				const Vec2i64	 from = loop.base[edge];
				const Vec2i64	 to = loop.base[(edge + 1) % loop.base.size()];
				const glm::dvec2 normal = outwardNormal(from, to);
				const double	 inward = -glm::dot(toDouble(point) - toDouble(from), normal);
				return std::clamp(inward / insetMm, 0.0, 1.0);
			}

			[[nodiscard]] glm::vec2 raised(const geometry::RaisedPoint& point) const {
				return onScreen(toDouble(point.point), build.shape.origin, liftMeters * point.raise);
			}

			void drawFaces() {
				std::vector<FaceDraw> faces;
				for (std::size_t loopIndex = 0; loopIndex < prism.loops.size(); ++loopIndex) {
					const geometry::InsetLoop& loop = prism.loops[loopIndex];
					for (std::size_t edge = 0; edge < loop.base.size(); ++edge) {
						const auto		 insetMm = static_cast<double>(insetsMm[loopIndex][edge]);
						const bool		 straight = insetMm <= 0.0;
						const Vec2i64	 from = loop.base[edge];
						const Vec2i64	 to = loop.base[(edge + 1) % loop.base.size()];
						const glm::dvec2 normal = outwardNormal(from, to);
						if (straight && (loops[loopIndex][edge].kind != geometry::RegionEdgeKind::Wall || !straightFacesShow)) {
							continue;
						}
						if (insetMm * 0.001 + liftMeters * normal.y <= kNoWidthMeters) {
							continue;
						}
						FaceDraw face;
						face.southMm = static_cast<double>(std::max(from.y, to.y));
						const float tone = assets::faceTone({static_cast<float>(normal.x), static_cast<float>(normal.y)}, build.config);
						face.color = toned(build.segmentColors[loops[loopIndex][edge].index], tone);
						if (straight) {
							// A face with no inset has no ground of its own: it stands on its edge's line (section 5.4).
							face.rings = prism.upright[loopIndex][edge];
						} else {
							for (const geometry::Ring& ring : prism.faces[loopIndex][edge]) {
								std::vector<geometry::RaisedPoint> points;
								for (const Vec2i64 point : ring) {
									points.push_back({.point = point, .raise = faceRaise(point, loop, edge, insetMm)});
								}
								face.rings.push_back(std::move(points));
							}
						}
						if (!face.rings.empty()) {
							faces.push_back(std::move(face));
						}
					}
				}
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
					for (std::size_t ringIndex = 0; ringIndex < faces[face].rings.size(); ++ringIndex) {
						std::vector<glm::vec2> ring;
						for (const geometry::RaisedPoint& point : faces[face].rings[ringIndex]) {
							ring.push_back(raised(point));
						}
						out.use(planes[face][ringIndex]);
						appendFill(std::span<const std::vector<glm::vec2>>(&ring, 1), faces[face].color, out);
					}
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
				std::vector<glm::dvec2> clipped;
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
				// A convex piece of a strip, on the screen, drawn where the cap's triangles hold it.
				const auto drawPiece = [&]() {
					cap.tree.each(CapTriangles::boxOf(piece), [&](std::size_t triangle) {
						++work.highlightClips;
						clipped = piece;
						clipToTriangle(clipped, cap.triangles[triangle], spare);
						// A fan from the first corner, less the triangles with no area; a corner is added when a triangle
						// first needs it.
						std::optional<std::uint32_t> first;
						std::size_t					 previousCorner = 0;
						std::uint32_t				 previous = 0;
						for (std::size_t index = 1; index + 1 < clipped.size(); ++index) {
							if (std::abs(crossOf(clipped[index] - clipped[0], clipped[index + 1] - clipped[0])) < kNoAreaSquareMeters) {
								continue;
							}
							if (!first.has_value()) {
								first = out.add(glm::vec2(clipped[0]), colorAt(clipped[0]));
							}
							const std::uint32_t from = previousCorner == index ? previous : out.add(glm::vec2(clipped[index]), colorAt(clipped[index]));
							previous = out.add(glm::vec2(clipped[index + 1]), colorAt(clipped[index + 1]));
							previousCorner = index + 1;
							out.indices.insert(out.indices.end(), {*first, from, previous});
						}
					});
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
						// (section 7.5). Tested on whole millimetres against the pixel key, as the ranges are.
						if (width <= 0.0 ||
							width * static_cast<double>(build.pixelsPerMeter) < static_cast<double>(walls.strokeMinimumPixels) * 1000.0) {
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

			/// Section 7.4 at this slice: every opening on the region's walls drawn across the cap's width, a built one
			/// as itself and an unbuilt one as its ghost.
			void drawOpenings() {
				const construction::WallGraphShape& shape = build.shape;
				const construction::WallRegion&		wallRegion = build.regions[region];
				out.use(levelAt(liftMeters)); // on the cap
				for (std::size_t notchIndex = 0; notchIndex < shape.notches.size(); ++notchIndex) {
					const construction::WallNotchSpec& notch = shape.notches[notchIndex];
					const std::size_t				   segment = segmentIndexOf(shape, notch.segment);
					if (!std::binary_search(wallRegion.members.begin(), wallRegion.members.end(), segment)) {
						continue;
					}
					const glm::dvec2 from = toDouble(notch.from);
					const glm::dvec2 to = toDouble(notch.to);
					const double	 length = glm::length(to - from);
					if (length <= 0.0) {
						continue;
					}
					const glm::dvec2 across = glm::dvec2{-(to - from).y, (to - from).x} / length;
					const double	 half = static_cast<double>(notch.wallHalfMm - segmentInsetMm[segment]);
					const std::array<glm::dvec2, 4> corners{from - across * half, to - across * half, to + across * half, from + across * half};
					std::array<cedar::Vec2, 4> footprint{};
					for (std::size_t corner = 0; corner < corners.size(); ++corner) {
						footprint[corner] = onScreen(corners[corner], shape.origin, liftMeters);
					}
					const WallOpeningLook&	  look = build.openings[notchIndex];
					const assets::OpeningStyle& style = build.openingStyle;
					cedar::TessellatedMesh	mesh;
					appendOpeningPlan(
						{
							.footprint = footprint,
							.look =
								{
									.kind = look.window ? OpeningKind::Window : OpeningKind::Door,
									.color = look.color,
									.alpha = notch.built ? 1.0F : style.ghostAlpha,
									.outlineWidthPixels = style.outlineWidthBuilt,
								},
							.style = style,
							.pixelsPerMeter = build.pixelsPerMeter,
						},
						mesh
					);
					out.append(mesh, look.color);
				}
			}

			/// Section 7.2: the top stroke round every cap ring, then the silhouette round the cap and visible faces.
			void drawStrokes() {
				const assets::ViewConfig& config = build.config;
				// The top stroke runs along the cap's own edges, at the region's lift.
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

			[[nodiscard]] float strokeWidth(float widthMeters) const { return std::max(widthMeters, static_cast<float>(strokeMinimumMeters)); }

			const WallBuild&					build;
			const geometry::WallRegionOutlines& outlines;
			std::size_t							region;
			WorkMesh&							out;
			WallBuildWork&						work;

			double									 liftMeters = 0.0;
			bool									 straightFacesShow = false; // the lift is a face's least width or more
			double									 strokeMinimumMeters = 0.0;
			double										   featherMeters = 0.0; // one pixel at the view's density (section 7.9)
			std::vector<std::int64_t>				 segmentInsetMm;
			std::vector<std::vector<geometry::RegionEdge>> loops;
			std::vector<std::vector<std::int64_t>>	 insetsMm;
			geometry::InsetOutline					 prism;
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
		/// and half its stroke in the next.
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
			StripFound		 best;
			for (const glm::dvec2 beside : {on + across, on - across}) {
				const auto band = std::upper_bound(bands.begin(), bands.end() - 1, beside.x, [](double x, const assets::StripBand& candidate) {
					return x < static_cast<double>(candidate.maxX);
				});
				const StripFound found = stripAt(*band, beside.x, beside.y + source.plane.at(beside));
				if (found.outside < best.outside) {
					best = found;
				}
			}
			return best;
		}

		/// One strip's triangles while the view is cut.
		struct StripMesh {
			std::vector<glm::vec2>	   positions;
			std::vector<cedar::Color>  colors;
			std::vector<std::uint32_t> indices;
		};

		/// Section 8.2: every triangle to the strip its unlifted source lies in. The view is cut at each band edge the
		/// strips change across, every triangle that crosses one at the same points, so no piece's corner lies along
		/// another's uncut edge; between two cuts a triangle's piece goes whole to the strip under its middle, set back
		/// down by its lift plane, or for a stroke to its edge's strip. A wall square to the screen is one strip and
		/// keeps its triangles whole. False when a band holds no strip to take a piece.
		bool cutIntoStrips(const WorkMesh& whole, const assets::StripCut& cut, std::vector<StripMesh>& strips) {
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
			// A source vertex is shared by the whole triangles of one strip; the last strip it went to is the one its
			// next triangle most often goes to.
			std::vector<std::uint32_t> keptStrip(whole.positions.size(), kNowhere);
			std::vector<std::uint32_t> keptIndex(whole.positions.size(), 0);
			std::vector<ClipVertex>	   polygon;
			std::vector<ClipVertex>	   spare;
			std::size_t				   sourceAt = 0;
			for (std::size_t triangle = 0; triangle + 2 < whole.indices.size(); triangle += 3) {
				while (sourceAt + 1 < whole.sources.size() && whole.sources[sourceAt + 1].firstIndex <= triangle) {
					++sourceAt;
				}
				const TriangleSource			   source = whole.sources.empty() ? TriangleSource{} : whole.sources[sourceAt].source;
				const std::array<std::uint32_t, 3> vertices{whole.indices[triangle], whole.indices[triangle + 1], whole.indices[triangle + 2]};
				std::array<ClipVertex, 3>		   corners{};
				float							   lowest = kUnbounded;
				float							   highest = -kUnbounded;
				for (std::uint8_t corner = 0; corner < 3; ++corner) {
					corners[corner] = {.position = whole.positions[vertices[corner]], .color = whole.colors[vertices[corner]], .from = corner, .to = kCorner};
					lowest = std::min(lowest, corners[corner].position.x);
					highest = std::max(highest, corners[corner].position.x);
				}
				// The bands it has area in: the first band reaches left of the collider and the last right of it.
				const auto first = static_cast<std::size_t>(
					std::upper_bound(bands.begin(), bands.end() - 1, lowest, [](float x, const assets::StripBand& band) { return x < band.maxX; }) - bands.begin()
				);
				const auto last = std::max(
					first,
					static_cast<std::size_t>(
						std::lower_bound(bands.begin(), bands.end() - 1, highest, [](const assets::StripBand& band, float x) { return band.maxX < x; }) - bands.begin()
					)
				);
				for (std::size_t from = first, to = first; to <= last; ++to) {
					if (to != last && cutAfter[to] == 0) {
						continue;
					}
					// What it covers between the cuts either side of bands `from` to `to`.
					const double left = from == first ? lowest : std::max(lowest, bands[from - 1].maxX);
					const double right = to == last ? highest : std::min(highest, bands[to].maxX);
					const double x = (left + right) * 0.5;
					std::size_t	 under = from;
					while (under < to && static_cast<double>(bands[under].maxX) < x) {
						++under;
					}
					const auto [top, bottom] = triangleSpanAt(corners, x);
					const double		y = (top + bottom) * 0.5;
					const std::uint32_t strip =
						(source.alongEdge ? stripBeside(bands, source, {x, y}) : stripAt(bands[under], x, y + source.plane.at(glm::dvec2{x, y}))).strip;
					if (strip == assets::kNoStrip) {
						return false;
					}
					StripMesh& out = strips[strip];
					if (from == first && to == last) {
						for (const std::uint32_t corner : vertices) {
							if (keptStrip[corner] != strip) {
								keptStrip[corner] = strip;
								keptIndex[corner] = static_cast<std::uint32_t>(out.positions.size());
								out.positions.push_back(whole.positions[corner]);
								out.colors.push_back(whole.colors[corner]);
							}
							out.indices.push_back(keptIndex[corner]);
						}
					} else {
						clipToBands(corners, from == first ? -kUnbounded : bands[from - 1].maxX, to == last ? kUnbounded : bands[to].maxX, polygon, spare);
						if (polygon.size() >= 3) {
							const auto base = static_cast<std::uint32_t>(out.positions.size());
							for (const ClipVertex& vertex : polygon) {
								out.positions.push_back(vertex.position);
								out.colors.push_back(vertex.color);
							}
							for (std::uint32_t corner = 2; corner < polygon.size(); ++corner) {
								out.indices.insert(out.indices.end(), {base, base + corner - 1, base + corner});
							}
						}
					}
					from = to + 1;
				}
			}
			return true;
		}

		cedar::TessellatedMesh toMesh(StripMesh&& work) {
			cedar::TessellatedMesh mesh;
			mesh.vertices = std::move(work.positions);
			mesh.colors = std::move(work.colors);
			mesh.indices.reserve(work.indices.size());
			for (const std::uint32_t index : work.indices) {
				mesh.indices.push_back(static_cast<std::uint16_t>(index));
			}
			return mesh;
		}

		/// Sections 7.7 and 8.2: the strips in their order, each one contiguous index range of its chunk with the box of
		/// what it draws, a chunk started before a strip would take it past the budget.
		void packChunks(std::vector<StripMesh>&& strips, const assets::StripCut& cut, std::uint32_t budget, WallView& view) {
			StripMesh held;
			const auto close = [&]() {
				view.vertexCount += static_cast<std::uint32_t>(held.positions.size());
				view.chunks.push_back({.mesh = toMesh(std::move(held))});
				held = StripMesh{};
			};
			view.strips.reserve(strips.size());
			for (std::size_t strip = 0; strip < strips.size(); ++strip) {
				const StripMesh& piece = strips[strip];
				if (!held.positions.empty() && held.positions.size() + piece.positions.size() > budget) {
					close();
				}
				assets::ViewStrip range{
					.firstIndex = static_cast<std::uint32_t>(held.indices.size()),
					.indexCount = static_cast<std::uint32_t>(piece.indices.size()),
					.anchorLocalY = cut.strips[strip].anchorLocalY,
					.minX = std::numeric_limits<float>::max(),
					.maxX = std::numeric_limits<float>::lowest(),
					.minY = std::numeric_limits<float>::max(),
					.maxY = std::numeric_limits<float>::lowest(),
				};
				const auto base = static_cast<std::uint32_t>(held.positions.size());
				for (const glm::vec2 position : piece.positions) {
					range.minX = std::min(range.minX, position.x);
					range.maxX = std::max(range.maxX, position.x);
					range.minY = std::min(range.minY, position.y);
					range.maxY = std::max(range.maxY, position.y);
				}
				held.positions.insert(held.positions.end(), piece.positions.begin(), piece.positions.end());
				held.colors.insert(held.colors.end(), piece.colors.begin(), piece.colors.end());
				for (const std::uint32_t index : piece.indices) {
					held.indices.push_back(base + index);
				}
				view.strips.push_back({.chunk = static_cast<std::uint16_t>(view.chunks.size()), .range = range});
			}
			if (!held.positions.empty() || view.chunks.empty()) {
				close();
			}
		}

	} // namespace

	float wallLiftFor(WallLook look, const assets::ViewConfig& config) {
		return look == WallLook::ShortWalls ? config.walls.shortLift : config.heightRatio;
	}

	float wallStrokeReachMeters(const assets::ViewConfig& config, float pixelsPerMeter) {
		const float width =
			std::max({config.outlineWidthMeters, config.outlineTopWidthMeters, config.walls.strokeMinimumPixels / pixelsPerMeter});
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
		return assets::cutDepthStrips(rings, config);
	}

	WallView buildWallView(const WallBuild& build) {
		WallView							view;
		const construction::WallGraphShape& shape = build.shape;
		if (!shape.accepted() || shape.footprint.empty()) {
			return view;
		}
		assert(build.pixelsPerMeter > 0.0F && "a wall view is built at a level's density, and every level is over zero");

		std::vector<std::size_t>   regionOf(shape.segments.size(), 0);
		std::vector<std::uint32_t> rank(shape.segments.size(), 0);
		for (std::size_t region = 0; region < build.regions.size(); ++region) {
			for (const std::size_t member : build.regions[region].members) {
				regionOf[member] = region;
				rank[member] = build.regions[region].heightSteps;
			}
		}
		const geometry::WallRegionOutlines outlines = geometry::wallRegionOutlines(shape.geometrySegments, {}, shape.bands, regionOf, rank);

		std::vector<std::size_t> order;
		for (std::size_t region = 0; region < build.regions.size(); ++region) {
			if (build.regions[region].heightSteps > 0) {
				order.push_back(region);
			}
		}
		std::stable_sort(order.begin(), order.end(), [&](std::size_t first, std::size_t second) {
			return build.regions[first].heightSteps < build.regions[second].heightSteps;
		});

		// Sections 5.3 and 7.7: a graph with any region that cannot be drawn is not drawn with height at all; the flat
		// pass draws it as a rejected graph. Every region's problem is named.
		const std::string graphName = "Wall graph from segment " + std::to_string(shape.segments.front());
		std::vector<std::string> problems;
		WorkMesh				 whole;
		for (const std::size_t region : order) {
			RegionDrawer drawer(build, outlines, region, whole, view.work);
			if (!drawer.draw()) {
				problems.push_back("the region from segment " + std::to_string(shape.segments[build.regions[region].members.front()]) +
								   " insets away to fewer than three edges");
			}
		}
		assert(build.strips != nullptr && "a wall view is built with its graph's strip cut");
		if (problems.empty()) {
			std::vector<StripMesh> strips;
			if (cutIntoStrips(whole, *build.strips, strips)) {
				packChunks(std::move(strips), *build.strips, build.chunkVertexBudget, view);
			} else {
				problems.emplace_back("a band of its footprint holds no depth strip");
			}
			for (const WallViewChunk& chunk : view.chunks) {
				if (chunk.mesh.vertices.size() > build.chunkVertexLimit) {
					problems.push_back("a chunk holds " + std::to_string(chunk.mesh.vertices.size()) + " vertices, past the " + std::to_string(build.chunkVertexLimit) + " limit");
				}
			}
		}
		if (!problems.empty()) {
			view.chunks.clear();
			view.strips.clear();
			view.vertexCount = 0;
			view.error = graphName + " is drawn as a rejected graph:";
			for (std::size_t index = 0; index < problems.size(); ++index) {
				view.error += (index == 0 ? " " : "; ") + problems[index];
			}
		}
		return view;
	}

} // namespace worldview
