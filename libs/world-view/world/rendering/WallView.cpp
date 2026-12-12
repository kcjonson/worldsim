#include "world/rendering/WallView.h"

#include "world/rendering/ColorShades.h"
#include "world/rendering/OpeningDrawing.h"

#include <assets/FaceTone.h>
#include <assets/StrokeBands.h>
#include <boolean/RingBoolean.h>
#include <core/BoxTree.h>
#include <offset/WallPrism.h>
#include <vector/Tessellator.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>

namespace worldview {

	namespace {

		using geometry::Vec2i64;

		/// A face narrower than this, in metres on the screen, does not show.
		constexpr double kNoWidthMeters = 1.0e-6;

		/// A piece of highlight under this much doubled area, a thousandth of a square millimetre, is not drawn.
		constexpr double kNoAreaSquareMeters = 2.0e-9;

		/// Triangles with 32-bit indices while a view is put together; chunks make them 16-bit at the end.
		struct WorkMesh {
			std::vector<glm::vec2>		   positions;
			std::vector<Foundation::Color> colors;
			std::vector<std::uint32_t>	   indices;

			std::uint32_t add(glm::vec2 position, Foundation::Color color) {
				positions.push_back(position);
				colors.push_back(color);
				return static_cast<std::uint32_t>(positions.size() - 1);
			}

			/// A mesh's triangles, coloured `color` where it has no colours of its own.
			void append(const renderer::TessellatedMesh& mesh, Foundation::Color color) {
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

		Foundation::Color toned(Foundation::Color color, float tone) {
			return {std::min(color.r * tone, 1.0F), std::min(color.g * tone, 1.0F), std::min(color.b * tone, 1.0F), color.a};
		}

		/// Rings filled together by the nonzero rule, as triangles; empty when they fill nothing.
		renderer::TessellatedMesh filled(std::span<const std::vector<glm::vec2>> rings) {
			std::vector<renderer::VectorPath> contours;
			for (const std::vector<glm::vec2>& ring : rings) {
				if (ring.size() >= 3) {
					contours.emplace_back(ring, true);
				}
			}
			renderer::TessellatedMesh mesh;
			if (contours.empty()) {
				return mesh;
			}
			renderer::Tessellator tessellator;
			if (!tessellator.Tessellate(std::span<const renderer::VectorPath>(contours), mesh, renderer::TessellatorOptions{.useNonZeroFillRule = true})) {
				mesh.clear();
			}
			return mesh;
		}

		/// Fills rings together by the nonzero rule.
		void appendFill(std::span<const std::vector<glm::vec2>> rings, Foundation::Color color, WorkMesh& out) {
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

			explicit CapTriangles(const renderer::TessellatedMesh& mesh) {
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

		void appendStroke(const std::vector<glm::vec2>& ring, Foundation::Color color, float width, WorkMesh& out) {
			if (ring.size() < 2 || width <= 0.0F) {
				return;
			}
			renderer::TessellatedMesh mesh;
			assets::appendClosedStroke(ring, color, width, mesh);
			out.append(mesh, color);
		}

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

		struct FaceDraw {
			double						   southMm = 0.0; // the base edge's largest plan y: southern faces paint later
			std::vector<std::vector<glm::vec2>> rings;	   // on the screen
			Foundation::Color			   color;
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

			/// A plan point on edge `edge`'s face, raised by the fraction of the inset it lies in from the base edge.
			[[nodiscard]] glm::vec2 facePoint(Vec2i64 point, const geometry::InsetLoop& loop, std::size_t edge, double insetMm) const {
				const Vec2i64	 from = loop.base[edge];
				const Vec2i64	 to = loop.base[(edge + 1) % loop.base.size()];
				const glm::dvec2 normal = outwardNormal(from, to);
				const double	 inward = -glm::dot(toDouble(point) - toDouble(from), normal);
				const double	 fraction = std::clamp(inward / insetMm, 0.0, 1.0);
				return onScreen(toDouble(point), build.shape.origin, liftMeters * fraction);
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
							for (const std::vector<geometry::RaisedPoint>& ring : prism.upright[loopIndex][edge]) {
								std::vector<glm::vec2> screen;
								for (const geometry::RaisedPoint& raised : ring) {
									screen.push_back(onScreen(toDouble(raised.point), build.shape.origin, liftMeters * raised.raise));
								}
								face.rings.push_back(std::move(screen));
							}
						} else {
							for (const geometry::Ring& ring : prism.faces[loopIndex][edge]) {
								std::vector<glm::vec2> screen;
								for (const Vec2i64 point : ring) {
									screen.push_back(facePoint(point, loop, edge, insetMm));
								}
								face.rings.push_back(std::move(screen));
							}
						}
						if (!face.rings.empty()) {
							faces.push_back(std::move(face));
						}
					}
				}
				std::stable_sort(faces.begin(), faces.end(), [](const FaceDraw& first, const FaceDraw& second) { return first.southMm < second.southMm; });
				for (const FaceDraw& face : faces) {
					for (const std::vector<glm::vec2>& ring : face.rings) {
						appendFill(std::span<const std::vector<glm::vec2>>(&ring, 1), face.color, out);
						visibleFaces.push_back(ring);
					}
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
				}
				capMesh = filled(capRings);
				out.append(capMesh, capColor);
			}

			/// Section 7.3: a band on each cap edge facing the light, a fraction of the cap's width in from it, clipped to
			/// the cap. Each band is cut against the cap's own triangles near it, found through a tree over their boxes,
			/// so a band's cost does not grow with the region: a boolean of each band against the whole cap made the
			/// build quadratic in a graph's walls.
			void drawHighlight() {
				const assets::WallViewConfig& walls = build.config.walls;
				const double				  azimuth = static_cast<double>(build.config.lightAzimuthDegrees) * std::numbers::pi / 180.0;
				const glm::dvec2			  toLight{std::sin(azimuth), -std::cos(azimuth)};
				const Foundation::Color		  color = lighten(capColor, walls.highlightLighten);
				const CapTriangles			  cap(capMesh);
				std::vector<glm::dvec2>		  piece;
				std::vector<glm::dvec2>		  clipped;
				std::vector<glm::dvec2>		  spare;
				// A convex piece of a band, on the screen, drawn where the cap's triangles hold it.
				const auto drawPiece = [&]() {
					cap.tree.each(CapTriangles::boxOf(piece), [&](std::size_t triangle) {
						++work.highlightClips;
						clipped = piece;
						clipToTriangle(clipped, cap.triangles[triangle], spare);
						double doubledArea = 0.0;
						for (std::size_t index = 1; index + 1 < clipped.size(); ++index) {
							doubledArea += crossOf(clipped[index] - clipped[0], clipped[index + 1] - clipped[0]);
						}
						if (std::abs(doubledArea) < kNoAreaSquareMeters) {
							return;
						}
						const std::uint32_t first = out.add(glm::vec2(clipped[0]), color);
						std::uint32_t		previous = out.add(glm::vec2(clipped[1]), color);
						for (std::size_t index = 2; index < clipped.size(); ++index) {
							const std::uint32_t current = out.add(glm::vec2(clipped[index]), color);
							out.indices.insert(out.indices.end(), {first, previous, current});
							previous = current;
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
					const auto capWidthMm = [&](std::size_t edge) {
						const std::size_t segment = loops[loopIndex][edge].index;
						return 2.0 * static_cast<double>(build.shape.geometrySegments[segment].halfThicknessMm) - 2.0 * static_cast<double>(insetsMm[loopIndex][edge]);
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
						if (width <= 0.0) {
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
						// The band's corners on the screen, at whole millimetres as the cap's are: along the near line, then
						// back along the far one. Its near and far sides are parallel, so it is convex unless its two ends
						// cross, where the edge is shorter than the mitres at its ends reach; the nonzero rule fills the
						// triangle either side of the crossing, and each is drawn.
						std::array<glm::dvec2, 4> band{end(nearOffset, previous, true), end(nearOffset, next, false), end(farOffset, next, false), end(farOffset, previous, true)};
						for (glm::dvec2& corner : band) {
							const glm::vec2 placed = onScreen({std::round(corner.x), std::round(corner.y)}, build.shape.origin, liftMeters);
							corner = {static_cast<double>(placed.x), static_cast<double>(placed.y)};
						}
						const glm::dvec2 endSide = band[2] - band[1];
						const glm::dvec2 startSide = band[0] - band[3];
						const double	 startBefore = crossOf(endSide, band[3] - band[1]);
						const double	 startAfter = crossOf(endSide, band[0] - band[1]);
						const double	 endBefore = crossOf(startSide, band[1] - band[3]);
						const double	 endAfter = crossOf(startSide, band[2] - band[3]);
						if (startBefore * startAfter < 0.0 && endBefore * endAfter < 0.0) {
							const glm::dvec2 crossing = band[3] + startSide * (startBefore / (startBefore - startAfter));
							piece = {band[0], band[1], crossing};
							drawPiece();
							piece = {crossing, band[2], band[3]};
							drawPiece();
						} else {
							piece.assign(band.begin(), band.end());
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
					std::array<Foundation::Vec2, 4> footprint{};
					for (std::size_t corner = 0; corner < corners.size(); ++corner) {
						footprint[corner] = onScreen(corners[corner], shape.origin, liftMeters);
					}
					const WallOpeningLook&	  look = build.openings[notchIndex];
					const assets::OpeningStyle& style = build.openingStyle;
					renderer::TessellatedMesh	mesh;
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
				for (const std::vector<glm::vec2>& ring : capRings) {
					appendStroke(ring, config.outlineTopColor, strokeWidth(config.outlineTopWidthMeters), out);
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
				for (const geometry::RegionPolygon& piece : geometry::unionOfFills(groups)) {
					appendStroke(toMetres(piece.outer), config.outlineColor, strokeWidth(config.outlineWidthMeters), out);
					for (const geometry::Ring& hole : piece.holes) {
						appendStroke(toMetres(hole), config.outlineColor, strokeWidth(config.outlineWidthMeters), out);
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
			std::vector<std::int64_t>				 segmentInsetMm;
			std::vector<std::vector<geometry::RegionEdge>> loops;
			std::vector<std::vector<std::int64_t>>	 insetsMm;
			geometry::InsetOutline					 prism;
			Foundation::Color						 capColor;
			std::vector<std::vector<glm::vec2>>		 capRings;
			renderer::TessellatedMesh				 capMesh; // the cap as drawn
			std::vector<std::vector<glm::vec2>>		 visibleFaces;
		};

		/// A triangle vertex being clipped to a chunk's x range.
		struct ClipVertex {
			glm::vec2		  position{0.0F};
			Foundation::Color color;
		};

		/// Appends the triangles of `source` clipped to minX <= x <= maxX (an infinite bound clips nothing).
		void clipToRange(const WorkMesh& source, float minX, float maxX, WorkMesh& out) {
			std::vector<std::uint32_t> kept(source.positions.size(), std::numeric_limits<std::uint32_t>::max());
			std::vector<ClipVertex>	   polygon;
			std::vector<ClipVertex>	   next;
			const auto				   mixed = [](const ClipVertex& from, const ClipVertex& to, float along) {
				  const auto mix = [along](float first, float second) { return first + (second - first) * along; };
				  return ClipVertex{
					  from.position + (to.position - from.position) * along,
					  {mix(from.color.r, to.color.r), mix(from.color.g, to.color.g), mix(from.color.b, to.color.b), mix(from.color.a, to.color.a)},
				  };
			};
			for (std::size_t triangle = 0; triangle + 2 < source.indices.size(); triangle += 3) {
				const std::array<std::uint32_t, 3> corners{source.indices[triangle], source.indices[triangle + 1], source.indices[triangle + 2]};
				float							   lowest = std::numeric_limits<float>::infinity();
				float							   highest = -std::numeric_limits<float>::infinity();
				for (const std::uint32_t corner : corners) {
					lowest = std::min(lowest, source.positions[corner].x);
					highest = std::max(highest, source.positions[corner].x);
				}
				if (highest <= minX || lowest >= maxX) {
					continue;
				}
				if (lowest >= minX && highest <= maxX) {
					for (const std::uint32_t corner : corners) {
						if (kept[corner] == std::numeric_limits<std::uint32_t>::max()) {
							kept[corner] = out.add(source.positions[corner], source.colors[corner]);
						}
						out.indices.push_back(kept[corner]);
					}
					continue;
				}
				polygon.clear();
				for (const std::uint32_t corner : corners) {
					polygon.push_back({source.positions[corner], source.colors[corner]});
				}
				for (const auto& [line, keepAbove] : {std::pair{minX, true}, std::pair{maxX, false}}) {
					if (!std::isfinite(line)) {
						continue;
					}
					next.clear();
					for (std::size_t index = 0; index < polygon.size(); ++index) {
						const ClipVertex& current = polygon[index];
						const ClipVertex& following = polygon[(index + 1) % polygon.size()];
						const float		  currentSide = keepAbove ? current.position.x - line : line - current.position.x;
						const float		  followingSide = keepAbove ? following.position.x - line : line - following.position.x;
						if (currentSide >= 0.0F) {
							next.push_back(current);
						}
						if ((currentSide > 0.0F && followingSide < 0.0F) || (currentSide < 0.0F && followingSide > 0.0F)) {
							ClipVertex cut = mixed(current, following, currentSide / (currentSide - followingSide));
							cut.position.x = line;
							next.push_back(cut);
						}
					}
					std::swap(polygon, next);
					if (polygon.size() < 3) {
						break;
					}
				}
				if (polygon.size() < 3) {
					continue;
				}
				const std::uint32_t first = out.add(polygon[0].position, polygon[0].color);
				std::uint32_t		previous = out.add(polygon[1].position, polygon[1].color);
				for (std::size_t index = 2; index < polygon.size(); ++index) {
					const std::uint32_t current = out.add(polygon[index].position, polygon[index].color);
					out.indices.insert(out.indices.end(), {first, previous, current});
					previous = current;
				}
			}
		}

		renderer::TessellatedMesh toMesh(WorkMesh&& work) {
			renderer::TessellatedMesh mesh;
			mesh.vertices = std::move(work.positions);
			mesh.colors = std::move(work.colors);
			mesh.indices.reserve(work.indices.size());
			for (const std::uint32_t index : work.indices) {
				mesh.indices.push_back(static_cast<std::uint16_t>(index));
			}
			return mesh;
		}

		/// Section 7.7: chunks cut at footprint vertex x values, each started before a span would take it past the budget.
		std::vector<WallViewChunk> cutChunks(WorkMesh&& whole, const construction::WallGraphShape& shape, std::uint32_t budget) {
			constexpr float kUnbounded = std::numeric_limits<float>::infinity();
			if (whole.positions.size() <= budget) {
				return {WallViewChunk{.mesh = toMesh(std::move(whole)), .minX = -kUnbounded, .maxX = kUnbounded}};
			}
			std::vector<float> cuts;
			for (const geometry::OutlineEdge& edge : shape.footprint) {
				cuts.push_back(static_cast<float>(static_cast<double>(edge.from.x - shape.origin.x) * 0.001));
			}
			std::sort(cuts.begin(), cuts.end());
			cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

			// Vertices a span holds, counted by the triangles whose lowest x lies in it, three each, a cut piece's
			// share included.
			std::vector<std::uint32_t> spanVertices(cuts.size() + 1, 0);
			for (std::size_t triangle = 0; triangle + 2 < whole.indices.size(); triangle += 3) {
				float lowest = kUnbounded;
				for (std::size_t corner = 0; corner < 3; ++corner) {
					lowest = std::min(lowest, whole.positions[whole.indices[triangle + corner]].x);
				}
				const auto span = static_cast<std::size_t>(std::upper_bound(cuts.begin(), cuts.end(), lowest) - cuts.begin());
				spanVertices[span] += 3;
			}
			std::vector<WallViewChunk> chunks;
			float					   chunkMin = -kUnbounded;
			std::uint32_t			   held = 0;
			for (std::size_t span = 0; span < spanVertices.size(); ++span) {
				if (held > 0 && held + spanVertices[span] > budget) {
					WorkMesh piece;
					clipToRange(whole, chunkMin, cuts[span - 1], piece);
					chunks.push_back({.mesh = toMesh(std::move(piece)), .minX = chunkMin, .maxX = cuts[span - 1]});
					chunkMin = cuts[span - 1];
					held = 0;
				}
				held += spanVertices[span];
			}
			WorkMesh last;
			clipToRange(whole, chunkMin, kUnbounded, last);
			chunks.push_back({.mesh = toMesh(std::move(last)), .minX = chunkMin, .maxX = kUnbounded});
			return chunks;
		}

	} // namespace

	float wallLiftFor(WallLook look, const assets::ViewConfig& config) {
		return look == WallLook::ShortWalls ? config.walls.shortLift : config.heightRatio;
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
		if (problems.empty()) {
			view.chunks = cutChunks(std::move(whole), shape, build.chunkVertexBudget);
			for (const WallViewChunk& chunk : view.chunks) {
				view.vertexCount += static_cast<std::uint32_t>(chunk.mesh.vertices.size());
				if (chunk.mesh.vertices.size() > build.chunkVertexLimit) {
					problems.push_back("a chunk holds " + std::to_string(chunk.mesh.vertices.size()) + " vertices, past the " + std::to_string(build.chunkVertexLimit) + " limit");
				}
			}
		}
		if (!problems.empty()) {
			view.chunks.clear();
			view.vertexCount = 0;
			view.error = graphName + " is drawn as a rejected graph:";
			for (std::size_t index = 0; index < problems.size(); ++index) {
				view.error += (index == 0 ? " " : "; ") + problems[index];
			}
		}
		return view;
	}

} // namespace worldview
