#include "world/rendering/FloorView.h"

#include "world/rendering/ColorShades.h"

#include <assets/FaceTone.h>
#include <assets/StrokeBands.h>
#include <offset/WallPrism.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>
#include <predicates/Predicates.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace worldview {

	namespace {

		using geometry::Vec2i64;

		/// A face narrower than this across its edge, in millimetres, has no area to draw.
		constexpr double kNoWidthMm = 0.5;

		glm::vec2 fromOrigin(Vec2i64 point, Vec2i64 origin) {
			return {
				static_cast<float>(static_cast<double>(point.x - origin.x) * 0.001),
				static_cast<float>(static_cast<double>(point.y - origin.y) * 0.001),
			};
		}

		cedar::Color toned(cedar::Color color, float tone) {
			return {std::min(color.r * tone, 1.0F), std::min(color.g * tone, 1.0F), std::min(color.b * tone, 1.0F), 1.0F};
		}

		std::vector<geometry::Ring> loopsOf(const std::vector<geometry::RegionPolygon>& pieces) {
			std::vector<geometry::Ring> loops;
			for (const geometry::RegionPolygon& piece : pieces) {
				loops.push_back(piece.outer);
				loops.insert(loops.end(), piece.holes.begin(), piece.holes.end());
			}
			return loops;
		}

		/// Where a face's ramp over the floor ends a feather in from `corner`, an end of the face's edge: square in
		/// from the edge, or, where the floor's next edge (to `next`) makes a corner under 90 degrees with it, along
		/// that edge, so the ramp stays on the floor. `along` is the edge's unit direction away from the corner and
		/// `inward` its unit normal into the floor.
		glm::vec2 rampEnd(glm::vec2 corner, glm::vec2 next, glm::vec2 along, glm::vec2 inward, float feather) {
			const glm::vec2 edge = next - corner;
			const float		length = glm::length(edge);
			if (length > 0.0F) {
				const glm::vec2 toward = edge / length;
				const float		depth = glm::dot(toward, inward);
				if (glm::dot(toward, along) > 0.0F && depth > 0.0F) {
					return corner + toward * std::min({feather / depth, feather * assets::kFeatherMitreLimit, length});
				}
			}
			return corner + inward * feather;
		}

		/// The ramp a face has over the floor along the edge they share (section 7.9's rule for two tones on one
		/// edge): the face's colour, whole on the edge and clear a feather in.
		void appendFaceRamp(const FloorFace& face, Vec2i64 origin, cedar::Color color, float feather, FloorMesh& out) {
			const glm::vec2 from = fromOrigin(face.from, origin);
			const glm::vec2 to = fromOrigin(face.to, origin);
			const float		length = glm::distance(from, to);
			if (!(length > 0.0F)) {
				return;
			}
			const glm::vec2	   along = (to - from) / length;
			const glm::vec2	   inward{-static_cast<float>(face.outward.x), -static_cast<float>(face.outward.y)};
			const cedar::Color clear{color.r, color.g, color.b, 0.0F};
			const auto		   base = static_cast<std::uint32_t>(out.positions.size());
			out.positions.insert(
				out.positions.end(),
				{from, to, rampEnd(to, fromOrigin(face.after, origin), -along, inward, feather),
				 rampEnd(from, fromOrigin(face.before, origin), along, inward, feather)}
			);
			out.colors.insert(out.colors.end(), {color, color, clear, clear});
			out.indices.insert(out.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
		}

		/// Which member an edge of the group's floor belongs to: the first whose outline its middle lies on.
		std::size_t memberOf(const construction::FloorGroup& group, Vec2i64 from, Vec2i64 to) {
			const Vec2i64 middle{from.x + (to.x - from.x) / 2, from.y + (to.y - from.y) / 2};
			for (std::size_t member = 0; member < group.members.size(); ++member) {
				const construction::FloorMember& floor = group.members[member];
				if (geometry::vertexTouchesRegion(middle, {floor.ring, floor.holes}, construction::kFoundationTouchToleranceMm + 1)) {
					return member;
				}
			}
			return 0;
		}

		/// A loop with each of `cuts` that lies inside one of its edges (within the touch tolerance, and no nearer an
		/// end of it) put in as a corner there.
		geometry::Ring cutAt(const geometry::Ring& loop, const std::vector<Vec2i64>& cuts) {
			if (cuts.empty()) {
				return loop;
			}
			constexpr std::int64_t kOnEdgeMm = construction::kFoundationTouchToleranceMm;
			const auto			   apart = [](const Vec2i64& first, const Vec2i64& second) {
				return std::max(std::llabs(first.x - second.x), std::llabs(first.y - second.y)) > construction::kFoundationTouchToleranceMm;
			};
			geometry::Ring cut;
			for (std::size_t index = 0; index < loop.size(); ++index) {
				const Vec2i64& from = loop[index];
				const Vec2i64& to = loop[(index + 1) % loop.size()];
				cut.push_back(from);
				std::vector<Vec2i64> inside;
				for (const Vec2i64& point : cuts) {
					if (apart(point, from) && apart(point, to) && geometry::withinDistanceOfSegment(point, from, to, kOnEdgeMm) &&
						std::none_of(inside.begin(), inside.end(), [&](const Vec2i64& kept) { return !apart(kept, point); })) {
						inside.push_back(point);
					}
				}
				std::sort(inside.begin(), inside.end(), [&](const Vec2i64& first, const Vec2i64& second) {
					return geometry::dot(first - from, to - from) < geometry::dot(second - from, to - from);
				});
				cut.insert(cut.end(), inside.begin(), inside.end());
			}
			return cut;
		}

		bool sameRgb(const cedar::Color& first, const cedar::Color& second) {
			return first.r == second.r && first.g == second.g && first.b == second.b;
		}

		/// Section 17.8's line round a floor at a level that draws no face: each loop of `loops` stroked `width` wide in
		/// its member's colour, lineOutlineMix of the way to the outline's. A loop in one colour is one closed stroke.
		/// One that passes from a member's floor to another's of another colour is cut there (`colorCuts`) and each
		/// stretch of one colour is an open stroke, its ends square.
		void appendFloorLine(
			const FloorBuild&				   build,
			const std::vector<geometry::Ring>& loops,
			const std::vector<Vec2i64>&		   colorCuts,
			float							   width,
			float							   feather,
			FloorMesh&						   out
		) {
			const construction::FloorGroup& group = *build.group;
			const assets::ViewConfig&		config = *build.config;
			const auto						lineColor = [&](const cedar::Color& color) {
				 return mixed(color, config.outlineColor, config.walls.lineOutlineMix);
			};
			for (const geometry::Ring& loop : loops) {
				const geometry::Ring	  ring = cutAt(loop, colorCuts);
				const std::size_t		  count = ring.size();
				std::vector<cedar::Color> colors(count, build.colors.front());
				if (!colorCuts.empty()) {
					for (std::size_t edge = 0; edge < count; ++edge) {
						colors[edge] = build.colors[memberOf(group, ring[edge], ring[(edge + 1) % count])];
					}
				}
				// The first edge of a stretch: one whose colour is not the edge's before it.
				std::size_t first = count;
				for (std::size_t edge = 0; edge < count && first == count; ++edge) {
					if (!sameRgb(colors[edge], colors[(edge + count - 1) % count])) {
						first = edge;
					}
				}
				cedar::TessellatedMesh stroke;
				std::vector<glm::vec2> points;
				if (first == count) {
					for (const Vec2i64& point : ring) {
						points.push_back(fromOrigin(point, group.origin));
					}
					assets::appendFeatheredClosedStroke(points, lineColor(colors.front()), width, feather, stroke);
				} else {
					for (std::size_t step = 0; step < count; ++step) {
						const std::size_t edge = (first + step) % count;
						points.push_back(fromOrigin(ring[edge], group.origin));
						if (step + 1 == count || !sameRgb(colors[edge], colors[(edge + 1) % count])) {
							points.push_back(fromOrigin(ring[(edge + 1) % count], group.origin));
							assets::appendOpenStroke(points, lineColor(colors[edge]), width, feather, stroke);
							points.clear();
						}
					}
				}
				appendMesh(stroke, out);
			}
		}

		/// One stretch of the view's mesh that stays in one chunk where it fits: a foundation, or the faces and strokes.
		struct Unit {
			std::uint32_t firstVertex = 0;
			std::uint32_t firstIndex = 0;
		};

		/// The mesh cut into chunks in drawing order. A chunk is closed before a unit that would take it past the
		/// budget; a unit too large for one chunk's 16-bit indices is cut between its triangles.
		std::vector<cedar::TessellatedMesh> cutChunks(const FloorMesh& whole, const std::vector<Unit>& units, std::uint32_t budget, std::uint32_t limit) {
			std::vector<cedar::TessellatedMesh> chunks;
			cedar::TessellatedMesh				 chunk;
			const auto							 close = [&]() {
				  if (!chunk.vertices.empty()) {
					  chunks.push_back(std::move(chunk));
				  }
				  chunk = cedar::TessellatedMesh{};
			};
			for (std::size_t unit = 0; unit < units.size(); ++unit) {
				const std::uint32_t firstVertex = units[unit].firstVertex;
				const std::uint32_t firstIndex = units[unit].firstIndex;
				const auto			endVertex = unit + 1 < units.size() ? units[unit + 1].firstVertex : static_cast<std::uint32_t>(whole.positions.size());
				const auto			endIndex = unit + 1 < units.size() ? units[unit + 1].firstIndex : static_cast<std::uint32_t>(whole.indices.size());
				const std::uint32_t vertices = endVertex - firstVertex;
				if (!chunk.vertices.empty() && chunk.vertices.size() + vertices > budget) {
					close();
				}
				if (chunk.vertices.size() + vertices <= limit) {
					const auto base = static_cast<std::uint32_t>(chunk.vertices.size());
					chunk.vertices.insert(chunk.vertices.end(), whole.positions.begin() + firstVertex, whole.positions.begin() + endVertex);
					chunk.colors.insert(chunk.colors.end(), whole.colors.begin() + firstVertex, whole.colors.begin() + endVertex);
					for (std::uint32_t index = firstIndex; index < endIndex; ++index) {
						chunk.indices.push_back(static_cast<std::uint16_t>(whole.indices[index] - firstVertex + base));
					}
					continue;
				}
				close();
				std::unordered_map<std::uint32_t, std::uint16_t> placed;
				for (std::uint32_t triangle = firstIndex; triangle + 2 < endIndex; triangle += 3) {
					if (chunk.vertices.size() + 3 > limit) {
						close();
						placed.clear();
					}
					for (std::uint32_t corner = 0; corner < 3; ++corner) {
						const std::uint32_t vertex = whole.indices[triangle + corner];
						auto				found = placed.find(vertex);
						if (found == placed.end()) {
							found = placed.emplace(vertex, static_cast<std::uint16_t>(chunk.vertices.size())).first;
							chunk.vertices.push_back(whole.positions[vertex]);
							chunk.colors.push_back(whole.colors[vertex]);
						}
						chunk.indices.push_back(found->second);
					}
				}
				close();
			}
			close();
			return chunks;
		}

	} // namespace

	std::int64_t floorLiftMicrometers(float foundationHeightMeters, const assets::ViewConfig& config) {
		const std::int64_t heightMm = std::llround(static_cast<double>(foundationHeightMeters) * 1000.0);
		const std::int64_t ratioThousandths = std::llround(static_cast<double>(config.heightRatio) * 1000.0);
		return heightMm * ratioThousandths;
	}

	std::int64_t floorFaceLiftMm(std::int64_t liftMicrometers, const assets::ViewConfig& config, float pixelsPerMeter) {
		const double density = static_cast<double>(pixelsPerMeter);
		const double minimumPixels = static_cast<double>(config.walls.faceMinimumPixels);
		if (!(static_cast<double>(liftMicrometers) * 1.0e-6 * density >= minimumPixels - 0.5)) {
			return 0;
		}
		const std::int64_t heldMicrometers = std::llround(minimumPixels * 1.0e6 / density);
		return (std::max(liftMicrometers, heldMicrometers) + 500) / 1000;
	}

	float floorJointMeters(const assets::FloorboardsLook& look, const assets::ViewConfig& config, float pixelsPerMeter) {
		if (!(look.boardWidthMeters * pixelsPerMeter >= config.floors.boardMinimumPixels)) {
			return 0.0F;
		}
		return config.heldWidthMeters(look.jointWidthMeters, pixelsPerMeter);
	}

	std::int64_t floorFaceReachMm(std::int64_t liftMicrometers, const assets::ViewConfig& config) {
		std::int64_t deepest = 0;
		for (const float density : config.walls.detailLevels) {
			deepest = std::max(deepest, floorFaceLiftMm(liftMicrometers, config, density));
		}
		return deepest;
	}

	std::vector<FloorFace> floorFaces(
		const std::vector<geometry::RegionPolygon>& floor, std::int64_t liftMm, const std::vector<geometry::RegionPolygon>& covered,
		const std::vector<Vec2i64>& cuts
	) {
		std::vector<FloorFace> faces;
		if (liftMm <= 0) {
			return faces;
		}
		const std::vector<geometry::Ring>		 loops = loopsOf(floor);
		std::vector<std::vector<geometry::Ring>> without;
		without.reserve(covered.size() + 1);
		without.push_back(loops);
		for (const geometry::RegionPolygon& other : covered) {
			without.push_back(loopsOf({other}));
		}
		for (const geometry::Ring& loop : loops) {
			const geometry::Ring joined = cutAt(geometry::joinCollinearEdges(loop), cuts);
			for (std::size_t index = 0; index < joined.size(); ++index) {
				const Vec2i64&	 from = joined[index];
				const Vec2i64&	 to = joined[(index + 1) % joined.size()];
				const Vec2i64&	 before = joined[(index + joined.size() - 1) % joined.size()];
				const Vec2i64&	 after = joined[(index + 2) % joined.size()];
				const glm::dvec2 along{static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y)};
				const double	 length = glm::length(along);
				if (!(length > 0.0)) {
					continue;
				}
				// The floor is on the edge's left, so its outward normal is on the right.
				const glm::dvec2 outward{along.y / length, -along.x / length};
				if (!(outward.y * static_cast<double>(liftMm) >= kNoWidthMm)) {
					continue;
				}
				const Vec2i64						 drop{0, liftMm};
				const geometry::Ring				 quad{from, to, to + drop, from + drop};
				std::vector<geometry::RegionPolygon> pieces = geometry::regionOfFills({{quad}}, without);
				if (!pieces.empty()) {
					faces.push_back({.from = from, .to = to, .before = before, .after = after, .outward = outward, .pieces = std::move(pieces)});
				}
			}
		}
		return faces;
	}

	FloorView buildFloorView(const FloorBuild& build) {
		FloorView						view;
		const construction::FloorGroup& group = *build.group;
		const assets::ViewConfig&		config = *build.config;
		if (group.members.empty() || group.floor.empty()) {
			return view;
		}
		assert(build.pixelsPerMeter > 0.0F && "a floor view is built at a level's density, and every level is over zero");
		assert(build.patterns.size() == group.members.size() && build.colors.size() == group.members.size());
		const float feather = 1.0F / build.pixelsPerMeter;
		const float strokeMinimum = config.lineMinimumMeters(build.pixelsPerMeter);
		// Section 17.7: under this level the floor gives up its dark edge, as a wall does (7.5).
		const bool thin = !config.holdsLines(build.pixelsPerMeter);

		// Whole foundations in ascending x, so a group past one chunk is cut between them.
		std::vector<std::size_t>  order(group.members.size());
		std::vector<std::int64_t> leastX(group.members.size(), 0);
		std::iota(order.begin(), order.end(), std::size_t{0});
		for (std::size_t member = 0; member < group.members.size(); ++member) {
			const geometry::Ring& ring = group.members[member].ring;
			leastX[member] = std::min_element(ring.begin(), ring.end())->x;
		}
		std::stable_sort(order.begin(), order.end(), [&](std::size_t first, std::size_t second) { return leastX[first] < leastX[second]; });

		FloorMesh		  whole;
		std::vector<Unit> units;
		const auto		  startUnit = [&]() {
			   units.push_back({.firstVertex = static_cast<std::uint32_t>(whole.positions.size()), .firstIndex = static_cast<std::uint32_t>(whole.indices.size())});
		};
		for (const std::size_t member : order) {
			startUnit();
			const assets::PatternDef& pattern = build.patterns[member];
			const float jointMeters = pattern.floorboards.has_value() ? floorJointMeters(*pattern.floorboards, config, build.pixelsPerMeter) : 0.0F;
			const FloorboardCounts counts =
				appendFloorboards(
					group.members[member], pattern, build.colors[member], static_cast<double>(jointMeters), static_cast<double>(feather), group.origin,
					whole
				);
			view.joints += counts.rowJoints + counts.endJoints;
		}

		startUnit();
		// Where two members' colours differ, an edge of the floor changes colour at an end of their seam.
		std::vector<Vec2i64> colorCuts;
		const cedar::Color&	 firstColor = build.colors.front();
		const bool			 oneColor = std::all_of(build.colors.begin(), build.colors.end(), [&](const cedar::Color& color) {
			  return color.r == firstColor.r && color.g == firstColor.g && color.b == firstColor.b;
		  });
		if (!oneColor) {
			for (const std::array<Vec2i64, 2>& seam : group.seams) {
				colorCuts.insert(colorCuts.end(), seam.begin(), seam.end());
			}
		}
		const std::vector<geometry::Ring>		 floorLoops = loopsOf(group.floor);
		std::vector<std::vector<geometry::Ring>> outline{floorLoops};
		const std::int64_t						 liftMm = floorFaceLiftMm(build.floorLiftMicrometers, config, build.pixelsPerMeter);
		for (const FloorFace& face : floorFaces(group.floor, liftMm, group.neighbours, colorCuts)) {
			const glm::vec2	   outward{static_cast<float>(face.outward.x), static_cast<float>(face.outward.y)};
			const cedar::Color own = build.colors[memberOf(group, face.from, face.to)];
			cedar::Color	   color = toned(own, assets::faceTone(outward, config));
			if (thin) {
				// No darker than the line the floor's edge is where no face draws.
				const cedar::Color line = mixed(own, config.outlineColor, config.walls.lineOutlineMix);
				color = {std::max(color.r, line.r), std::max(color.g, line.g), std::max(color.b, line.b), 1.0F};
			}
			for (const geometry::RegionPolygon& piece : face.pieces) {
				std::vector<geometry::Ring> rings{piece.outer};
				rings.insert(rings.end(), piece.holes.begin(), piece.holes.end());
				appendFloorFill(rings, group.origin, color, whole);
				outline.push_back(std::move(rings));
			}
			appendFaceRamp(face, group.origin, color, feather, whole);
			++view.faceEdges;
		}

		const float topWidth = thin ? config.outlineTopWidthMeters : std::max(config.outlineTopWidthMeters, strokeMinimum);
		for (const std::array<Vec2i64, 2>& seam : group.seams) {
			const std::array<glm::vec2, 2> points{fromOrigin(seam[0], group.origin), fromOrigin(seam[1], group.origin)};
			cedar::TessellatedMesh		   stroke;
			assets::appendOpenStroke(points, config.outlineTopColor, topWidth, feather, stroke);
			appendMesh(stroke, whole);
			++view.seams;
		}

		const float held = std::max(config.outlineWidthMeters, strokeMinimum);
		if (thin && liftMm == 0) {
			appendFloorLine(build, floorLoops, colorCuts, held, feather, whole);
		} else {
			// The silhouette runs round the floor and its faces together, so there is no stroke between a floor and its
			// own faces. Under the thin level it is at most strokeWallFraction of the face's height, with no hold.
			const float width = thin ? std::min(held, config.walls.strokeWallFraction * static_cast<float>(liftMm) * 0.001F) : held;
			for (const geometry::RegionPolygon& piece : geometry::unionOfFills(outline)) {
				std::vector<geometry::Ring> rings{piece.outer};
				rings.insert(rings.end(), piece.holes.begin(), piece.holes.end());
				for (const geometry::Ring& ring : rings) {
					std::vector<glm::vec2> points;
					points.reserve(ring.size());
					for (const Vec2i64& point : ring) {
						points.push_back(fromOrigin(point, group.origin));
					}
					cedar::TessellatedMesh stroke;
					assets::appendFeatheredClosedStroke(points, config.outlineColor, width, feather, stroke);
					appendMesh(stroke, whole);
				}
			}
		}

		view.chunks = cutChunks(whole, units, build.chunkVertexBudget, build.chunkVertexLimit);
		for (const cedar::TessellatedMesh& chunk : view.chunks) {
			view.vertexCount += static_cast<std::uint32_t>(chunk.vertices.size());
		}
		return view;
	}

} // namespace worldview
