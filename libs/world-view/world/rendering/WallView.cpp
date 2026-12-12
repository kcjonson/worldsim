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

namespace worldview {

	namespace {

		using geometry::Vec2i64;

		/// A face narrower than this, in metres on the screen, does not show.
		constexpr double kNoWidthMeters = 1.0e-6;

		/// A piece of highlight under this much doubled area, a tenth of a square millimetre, is not drawn: cutting a
		/// band against the cap's triangles leaves such slivers along their edges, and at the finest level a pixel is 39
		/// square millimetres.
		constexpr double kNoAreaSquareMeters = 2.0e-7;

		/// Triangles with 32-bit indices while a view is put together; chunks make them 16-bit at the end.
		struct WorkMesh {
			std::vector<glm::vec2>		   positions;
			std::vector<cedar::Color> colors;
			std::vector<std::uint32_t>	   indices;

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

		/// A closed stroke with both its edges feathered (section 7.9).
		void appendStroke(const std::vector<glm::vec2>& ring, cedar::Color color, float width, float feather, WorkMesh& out) {
			cedar::TessellatedMesh mesh;
			assets::appendFeatheredClosedStroke(ring, color, width, feather, mesh);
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

		/// Section 7.5: how each of a graph's walls is drawn at the build's level.
		struct WallForms {
			std::vector<std::uint16_t> heightSteps; // per segment; 0 for a wall drawn flat by the committed pass
			std::vector<char>		   line;		// per segment: built, and too narrow on screen to stand as a prism
			std::vector<std::size_t>   region;		// per segment: its region in the build
			/// Each end of each segment by its point, sorted: the walls that meet at a point are one run.
			struct End {
				Vec2i64		point;
				std::size_t segment = 0;
			};
			std::vector<End> ends;

			[[nodiscard]] std::vector<std::size_t> meetingAt(Vec2i64 point) const {
				const auto before = [](const End& end, Vec2i64 at) {
					return end.point.x != at.x ? end.point.x < at.x : end.point.y < at.y;
				};
				std::vector<std::size_t> segments;
				for (auto end = std::lower_bound(ends.begin(), ends.end(), point, before); end != ends.end() && end->point == point;
					 ++end) {
					segments.push_back(end->segment);
				}
				return segments;
			}
		};

		/// A line wall's width in millimetres: its wall's, and strokeMinimumPixels at the least, in whole millimetres at
		/// the level's density as the other held widths are.
		double lineWidthMm(const WallBuild& build, std::size_t segment) {
			const double least =
				std::ceil(static_cast<double>(build.config.walls.strokeMinimumPixels) * 1000.0 / static_cast<double>(build.pixelsPerMeter));
			return std::max(2.0 * static_cast<double>(build.shape.geometrySegments[segment].halfThicknessMm), least);
		}

		WallForms wallForms(const WallBuild& build) {
			const construction::WallGraphShape& shape = build.shape;
			WallForms							forms;
			forms.heightSteps.assign(shape.segments.size(), 0);
			forms.line.assign(shape.segments.size(), 0);
			forms.region.assign(shape.segments.size(), build.regions.size());
			// Decided on whole millimetres against the pixel keys, so a wall exactly a prism's least width stands
			// whatever the density's bits.
			const double prismPixels =
				2.0 * static_cast<double>(build.config.walls.faceMinimumPixels) + static_cast<double>(build.config.walls.capMinimumPixels);
			for (std::size_t regionIndex = 0; regionIndex < build.regions.size(); ++regionIndex) {
				const construction::WallRegion& region = build.regions[regionIndex];
				for (const std::size_t member : region.members) {
					forms.region[member] = regionIndex;
					forms.heightSteps[member] = region.heightSteps;
					const double widthMm = 2.0 * static_cast<double>(shape.geometrySegments[member].halfThicknessMm);
					forms.line[member] =
						region.heightSteps > 0 && widthMm * static_cast<double>(build.pixelsPerMeter) < prismPixels * 1000.0 ? 1 : 0;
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

		/// Section 7.5: a region's line walls. Each is a band along its centreline at the region's lift, as wide as
		/// lineWidthMm, in its material's colour lineOutlineMix of the way to the outline colour, its two long edges
		/// feathered. Where two of the region's lines meet with no other wall, as wide and of one colour and at a
		/// corner the mitre limit allows, they are one stroke, mitred at the point as a stroke is. Every other end is
		/// cut square. An end no other wall reaches is the wall's end. An end at a junction a standing wall is drawn
		/// with stops where the wall's own band does, against that wall. At any other shared end the band runs on past
		/// the point as far as the walls it meets reach across it (their half widths, by the sine of the angle
		/// between), so a junction a standing wall ends at is covered. A built opening is a break in the band, filled
		/// by a band as wide in the door's colour or the glass's; one not built draws nothing.
		void drawLines(const WallBuild& build, const WallForms& forms, std::size_t regionIndex, WorkMesh& out) {
			static constexpr std::size_t		kNone = std::numeric_limits<std::size_t>::max();
			const construction::WallGraphShape& shape = build.shape;
			const construction::WallRegion&		region = build.regions[regionIndex];
			const double heightFraction = static_cast<double>(region.heightSteps) / static_cast<double>(build.fullHeightSteps);
			const double liftMeters = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters) * heightFraction;
			const auto	 featherMeters = 1.0F / build.pixelsPerMeter;
			const auto	 pointOn = [&](std::size_t member, double along) {
				  const glm::dvec2 start = toDouble(shape.geometrySegments[member].a);
				  const glm::dvec2 run = toDouble(shape.geometrySegments[member].b) - start;
				  return onScreen(start + run * (along / glm::length(run)), shape.origin, liftMeters);
			};

			// A wall's unit direction away from the end of it at `point`.
			const auto awayFrom = [&](std::size_t member, Vec2i64 point) {
				const geometry::WallSegment& wall = shape.geometrySegments[member];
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
				const bool			alike = forms.line[other] != 0 && forms.region[other] == regionIndex &&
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
			};
			std::vector<Piece> pieces;
			std::vector<Break> breaks;
			// Per segment and end, the line it is mitred to there and its piece that reaches the point.
			struct Mitre {
				std::size_t other = kNone;
				std::size_t piece = kNone;
			};
			std::vector<std::array<Mitre, 2>> mitres(shape.segments.size());

			for (const std::size_t member : region.members) {
				if (forms.line[member] == 0) {
					continue;
				}
				const geometry::WallSegment& segment = shape.geometrySegments[member];
				const double				 length = glm::length(toDouble(segment.b) - toDouble(segment.a));
				if (length <= 0.0) {
					continue;
				}
				const glm::dvec2 along = (toDouble(segment.b) - toDouble(segment.a)) / length;
				// How far past its point a square end runs: under zero where it stops short, at its band's end.
				const auto reach = [&](Vec2i64 point, std::int64_t trimMm) {
					const std::vector<std::size_t> meeting = forms.meetingAt(point);
					if (meeting.size() < 2) {
						return 0.0;
					}
					if (forms.line[junctionOwner(meeting, forms)] == 0) {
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
				for (std::size_t notchIndex = 0; notchIndex < shape.notches.size(); ++notchIndex) {
					const construction::WallNotchSpec& notch = shape.notches[notchIndex];
					if (!notch.built || segmentIndexOf(shape, notch.segment) != member) {
						continue;
					}
					const double			  from = glm::dot(toDouble(notch.from) - toDouble(segment.a), along);
					const double			  to = glm::dot(toDouble(notch.to) - toDouble(segment.a), along);
					const WallOpeningLook&	  look = build.openings[notchIndex];
					const assets::StyleColor& glass = build.openingStyle.glassColor;
					breaks.push_back({
						.from = std::clamp(std::min(from, to), first, last),
						.to = std::clamp(std::max(from, to), first, last),
						.color = look.window ? cedar::Color{glass.r, glass.g, glass.b, glass.a} : look.color,
					});
				}
				std::sort(breaks.begin(), breaks.end(), [](const Break& left, const Break& right) { return left.from < right.from; });
				const auto width = static_cast<float>(lineWidthMm(build, member) * 0.001);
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
				double at = first;
				for (const Break& opening : breaks) {
					piece(at, opening.from);
					if (opening.to > std::max(at, opening.from)) {
						cedar::TessellatedMesh mesh;
						assets::appendFeatheredLine(
							pointOn(member, std::max(at, opening.from)),
							pointOn(member, opening.to),
							opening.color,
							width,
							featherMeters,
							mesh
						);
						out.append(mesh, opening.color);
					}
					at = std::max(at, opening.to);
				}
				piece(at, last);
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
			std::vector<glm::vec2> points;
			const auto			   stroke = [&](std::size_t piece, bool fromLast) {
				const std::size_t member = pieces[piece].member;
				bool			  closed = false;
				points.clear();
				while (true) {
					pieces[piece].drawn = true;
					points.push_back(pointOn(pieces[piece].member, fromLast ? pieces[piece].to : pieces[piece].from));
					const Across next = across(piece, !fromLast);
					if (next.piece == kNone) {
						points.push_back(pointOn(pieces[piece].member, fromLast ? pieces[piece].from : pieces[piece].to));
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
				const auto		   width = static_cast<float>(lineWidthMm(build, member) * 0.001);
				cedar::TessellatedMesh mesh;
				if (closed) {
					assets::appendFeatheredClosedStroke(points, color, width, featherMeters, mesh);
				} else {
					assets::appendOpenStroke(points, color, width, featherMeters, mesh);
				}
				out.append(mesh, color);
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

		struct FaceDraw {
			double						   southMm = 0.0; // the base edge's largest plan y: southern faces paint later
			std::vector<std::vector<geometry::RaisedPoint>> rings;		   // on the ground, each point with how far up it is
			cedar::Color			   color;
		};

		/// One built region's standing walls drawn: faces, cap, highlight, openings, top stroke, silhouette (section 7.1).
		class RegionDrawer {
		  public:
			/// `standing` is the region's walls that stand, ascending.
			RegionDrawer(
				const WallBuild&					build,
				const WallForms&					forms,
				const geometry::WallRegionOutlines& outlines,
				std::size_t							region,
				std::span<const std::size_t>		standing,
				WorkMesh&							out,
				WallBuildWork&						work
			)
				: build(build),
				  forms(forms),
				  outlines(outlines),
				  region(region),
				  standing(standing),
				  out(out),
				  work(work) {}

			/// False when the region's outline insets away to a defect.
			bool draw() {
				const construction::WallGraphShape& shape = build.shape;
				const double						heightFraction =
					static_cast<double>(build.regions[region].heightSteps) / static_cast<double>(build.fullHeightSteps);
				liftMeters = static_cast<double>(build.wallLift) * static_cast<double>(build.wallHeightMeters) * heightFraction;

				// Decided on whole millimetres against the pixel key, so a lift exactly a face's least width shows its
				// straight faces whatever the density's bits.
				const double density = static_cast<double>(build.pixelsPerMeter);
				const double facePixels = static_cast<double>(build.config.walls.faceMinimumPixels);
				const double faceMinimum = facePixels / density;
				straightFacesShow = static_cast<double>(std::llround(liftMeters * 1000.0)) * density >= facePixels * 1000.0;
				// A line wall's edge on a junction drawn here has no taper: the line has none to meet.
				std::vector<std::int64_t> taperMm(shape.segments.size(), 0);
				for (std::size_t segment = 0; segment < shape.segments.size(); ++segment) {
					if (forms.line[segment] == 0) {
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
				if (density < static_cast<double>(build.config.walls.strokeThinBelowPixelsPerMeter)) {
					std::int64_t thinnestMm = std::numeric_limits<std::int64_t>::max();
					for (const std::size_t member : standing) {
						thinnestMm = std::min(thinnestMm, 2 * shape.geometrySegments[member].halfThicknessMm);
					}
					strokeMaximumMeters =
						static_cast<double>(build.config.walls.strokeWallFraction) * static_cast<double>(thinnestMm) * 0.001;
				}
				featherMeters = 1.0 / density;
				prism = geometry::insetOutline(points, insetsMm);
				work.booleanPoints += prism.booleanPoints;
				if (!prism.simple) {
					return false;
				}
				capColor = build.segmentColors[standing.front()];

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
				for (std::size_t face = 0; face < faces.size(); ++face) {
					for (const std::vector<geometry::RaisedPoint>& points : faces[face].rings) {
						std::vector<glm::vec2> ring;
						for (const geometry::RaisedPoint& point : points) {
							ring.push_back(raised(point));
						}
						appendFill(std::span<const std::vector<glm::vec2>>(&ring, 1), faces[face].color, out);
						visibleFaces.push_back(std::move(ring));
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
				}
				capMesh = filled(capRings);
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
						// (section 7.5). Tested on whole millimetres against the pixel key, as the line's limit is.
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
				for (std::size_t notchIndex = 0; notchIndex < shape.notches.size(); ++notchIndex) {
					const construction::WallNotchSpec& notch = shape.notches[notchIndex];
					const std::size_t				   segment = segmentIndexOf(shape, notch.segment);
					if (!std::binary_search(standing.begin(), standing.end(), segment)) {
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
				for (const std::vector<glm::vec2>& ring : capRings) {
					appendStroke(
						ring, config.outlineTopColor, strokeWidth(config.outlineTopWidthMeters), static_cast<float>(featherMeters), out
					);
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
					appendStroke(
						toMetres(piece.outer),
						config.outlineColor,
						strokeWidth(config.outlineWidthMeters),
						static_cast<float>(featherMeters),
						out
					);
					for (const geometry::Ring& hole : piece.holes) {
						appendStroke(
							toMetres(hole),
							config.outlineColor,
							strokeWidth(config.outlineWidthMeters),
							static_cast<float>(featherMeters),
							out
						);
					}
				}
			}

			/// Section 7.5: a stroke's width as drawn, held at strokeMinimumPixels and, at a level under
			/// strokeThinBelowPixelsPerMeter, at most strokeWallFraction of the thinnest standing wall of the region.
			[[nodiscard]] float strokeWidth(float widthMeters) const {
				return std::min(std::max(widthMeters, static_cast<float>(strokeMinimumMeters)), static_cast<float>(strokeMaximumMeters));
			}

			const WallBuild&					build;
			const WallForms&					forms;
			const geometry::WallRegionOutlines& outlines;
			std::size_t							region;
			std::span<const std::size_t>		standing;
			WorkMesh&							out;
			WallBuildWork&						work;

			double									 liftMeters = 0.0;
			bool									 straightFacesShow = false; // the lift is a face's least width or more
			double									 strokeMinimumMeters = 0.0;
			double										   strokeMaximumMeters = std::numeric_limits<double>::infinity();
			double										   featherMeters = 0.0; // one pixel at the view's density (section 7.9)
			std::vector<std::int64_t>				 segmentInsetMm;
			std::vector<std::vector<geometry::RegionEdge>> loops;
			std::vector<std::vector<std::int64_t>>	 insetsMm;
			geometry::InsetOutline					 prism;
			cedar::Color						 capColor;
			std::vector<std::vector<glm::vec2>>		 capRings;
			cedar::TessellatedMesh				 capMesh; // the cap as drawn
			std::vector<std::vector<glm::vec2>>		 visibleFaces;
		};

		/// A triangle vertex being clipped to a chunk's x range.
		struct ClipVertex {
			glm::vec2		  position{0.0F};
			cedar::Color color;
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

		cedar::TessellatedMesh toMesh(WorkMesh&& work) {
			cedar::TessellatedMesh mesh;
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

	float wallStrokeReachMeters(const assets::ViewConfig& config, float pixelsPerMeter) {
		const float width =
			std::max({config.outlineWidthMeters, config.outlineTopWidthMeters, config.walls.strokeMinimumPixels / pixelsPerMeter});
		return assets::kFeatherMitreLimit * (width + 1.0F / pixelsPerMeter) * 0.5F;
	}

	WallView buildWallView(const WallBuild& build) {
		WallView							view;
		const construction::WallGraphShape& shape = build.shape;
		if (!shape.accepted() || shape.footprint.empty()) {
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
		const geometry::WallRegionOutlines outlines =
			geometry::wallRegionOutlines(shape.geometrySegments, {}, shape.bands, regionOf, owners);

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
				RegionDrawer drawer(build, forms, outlines, region, standing[region], whole, view.work);
				if (!drawer.draw()) {
					problems.push_back(
						"the region from segment " + std::to_string(shape.segments[standing[region].front()]) +
						" insets away to fewer than three edges"
					);
				}
			}
			for (std::size_t index = from; index < to; ++index) {
				drawLines(build, forms, order[index], whole);
			}
			from = to;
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
