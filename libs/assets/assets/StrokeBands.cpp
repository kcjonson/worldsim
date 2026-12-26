#include "assets/StrokeBands.h"

#include <cedar/vector/SVGLoader.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace assets {

	namespace {

		// Ring points closer than this, in the ring's units, are one point.
		constexpr float kSamePoint = 1.0e-6F;

		cedar::Color covered(cedar::Color color, float coverage) {
			return {color.r, color.g, color.b, color.a * coverage};
		}

		float crossOf(glm::vec2 first, glm::vec2 second) {
			return first.x * second.y - first.y * second.x;
		}

		/// Where two lines meet, each a point and a direction; nothing for parallel lines.
		std::optional<glm::vec2> meetOf(glm::vec2 firstPoint, glm::vec2 firstDirection, glm::vec2 secondPoint, glm::vec2 secondDirection) {
			const float turn = crossOf(firstDirection, secondDirection);
			if (std::abs(turn) <= 1.0e-6F * glm::length(firstDirection) * glm::length(secondDirection)) {
				return std::nullopt;
			}
			return firstPoint + firstDirection * (crossOf(secondPoint - firstPoint, secondDirection) / turn);
		}

		float distanceToSegment(glm::vec2 point, glm::vec2 start, glm::vec2 end) {
			const glm::vec2 along = end - start;
			const float		lengthSquared = glm::dot(along, along);
			const float		part = lengthSquared > 0.0F ? std::clamp(glm::dot(point - start, along) / lengthSquared, 0.0F, 1.0F) : 0.0F;
			return glm::distance(point, start + along * part);
		}

		/// A profile's coverage at an offset: linear between its lines, nothing outside them.
		float coverageAt(const FeatherProfile& profile, float offset) {
			if (profile.count == 0 || offset < profile.lines[0].offset || offset > profile.lines[profile.count - 1].offset) {
				return 0.0F;
			}
			for (std::size_t line = 0; line + 1 < profile.count; ++line) {
				const FeatherLine& near = profile.lines[line];
				const FeatherLine& far = profile.lines[line + 1];
				if (offset <= far.offset) {
					const float span = far.offset - near.offset;
					return span > 0.0F ? near.coverage + (far.coverage - near.coverage) * ((offset - near.offset) / span) : far.coverage;
				}
			}
			return profile.lines[profile.count - 1].coverage;
		}

		/// The quads between each line of the profile and the next, between two cross-sections whose vertices are
		/// `first + line` and `second + line`.
		void appendSpan(std::size_t first, std::size_t second, std::size_t lines, cedar::TessellatedMesh& out) {
			for (std::size_t line = 0; line + 1 < lines; ++line) {
				const auto nearFirst = static_cast<std::uint16_t>(first + line);
				const auto nearSecond = static_cast<std::uint16_t>(second + line);
				const auto farFirst = static_cast<std::uint16_t>(first + line + 1);
				const auto farSecond = static_cast<std::uint16_t>(second + line + 1);
				out.indices.insert(out.indices.end(), {nearFirst, nearSecond, farSecond, nearFirst, farSecond, farFirst});
			}
		}

	} // namespace

	void appendClosedStroke(std::span<const glm::vec2> ring, cedar::Color color, float width, cedar::TessellatedMesh& out) {
		cedar::LoadedSVGShape shape;
		shape.paths.emplace_back(std::vector<glm::vec2>(ring.begin(), ring.end()), true);
		shape.hasFill = false;
		shape.hasStroke = true;
		shape.strokeColor = color;
		shape.strokeWidth = width;
		cedar::appendShapeMesh(shape, out);
		out.parts.clear();
	}

	FeatherProfile featherProfile(float nearOffset, float farOffset, float feather, bool featherNear) {
		FeatherProfile profile;
		const auto	   add = [&profile](float offset, float coverage) {
			profile.lines[profile.count++] = {offset, coverage};
		};
		const float width = farOffset - nearOffset;
		if (!(feather > 0.0F)) {
			add(nearOffset, 1.0F);
			add(farOffset, 1.0F);
			return profile;
		}
		const float half = feather * 0.5F;
		if (!featherNear) {
			// Whole from the hard edge to half a feather short of the far one. A band under half a feather wide has no
			// whole part: it starts as far down as makes a transect sum to its width.
			add(nearOffset, width >= half ? 1.0F : 2.0F * width / (width + half));
			if (width > half) {
				add(farOffset - half, 1.0F);
			}
			add(farOffset + half, 0.0F);
			return profile;
		}
		// Where the near ramp ends and where the far one starts, whichever comes first: they cross in a band
		// narrower than a feather.
		const float rampsEnd = std::min(nearOffset + half, farOffset - half);
		const float rampsStart = std::max(nearOffset + half, farOffset - half);
		const float peak = std::min(1.0F, width / feather);
		add(nearOffset - half, 0.0F);
		add(rampsEnd, peak);
		if (rampsStart > rampsEnd) {
			add(rampsStart, peak);
		}
		add(farOffset + half, 0.0F);
		return profile;
	}

	void appendFeatheredClosedStroke(
		std::span<const glm::vec2> ring,
		cedar::Color		   color,
		float					   width,
		float					   feather,
		cedar::TessellatedMesh& out,
		std::vector<std::uint32_t>* edgeOfTriangle
	) {
		assert(out.colors.size() == out.vertices.size() && "a feathered stroke is appended to a mesh with a colour a vertex");
		std::vector<glm::vec2> points;
		// Per point kept, the last ring point that is it: the first point of the ring edge that leaves it.
		std::vector<std::uint32_t> ringPoint;
		points.reserve(ring.size());
		ringPoint.reserve(ring.size());
		for (std::size_t index = 0; index < ring.size(); ++index) {
			if (points.empty() || glm::distance(points.back(), ring[index]) > kSamePoint) {
				points.push_back(ring[index]);
				ringPoint.push_back(static_cast<std::uint32_t>(index));
			} else {
				ringPoint.back() = static_cast<std::uint32_t>(index);
			}
		}
		while (points.size() > 1 && glm::distance(points.back(), points.front()) <= kSamePoint) {
			points.pop_back();
			ringPoint.pop_back();
		}
		if (points.size() < 3 || !(width > 0.0F)) {
			return;
		}
		const FeatherProfile profile = featherProfile(-width * 0.5F, width * 0.5F, feather);
		const std::size_t	 lines = profile.count;
		const std::size_t	 count = points.size();
		const std::size_t	 base = out.vertices.size();

		// Each edge's left normal, the edge being the one from its point to the next, and each point's mitre: 1 /
		// cos(half the turn) offsets long, 2 / |sum|. A ring that doubles back on itself has none and goes an offset
		// along its last edge's normal.
		std::vector<glm::vec2> normals(count);
		// Per vertex, a ring point's lines in turn: the way it lies from its ring point, in its line's offsets.
		std::vector<glm::vec2> mitres(count * lines);
		for (std::size_t index = 0; index < count; ++index) {
			const glm::vec2 along = glm::normalize(points[(index + 1) % count] - points[index]);
			normals[index] = {-along.y, along.x};
		}
		// Where the mitres alone put each vertex, and where it is drawn.
		std::vector<glm::vec2> mitred(count * lines);
		std::vector<float>	   coverages(count * lines);
		float				   peak = 0.0F;
		for (std::size_t index = 0; index < count; ++index) {
			const glm::vec2 incoming = normals[(index + count - 1) % count];
			const glm::vec2 sum = incoming + normals[index];
			const float		length = glm::length(sum);
			const glm::vec2 mitre = length > 1.0e-6F ? sum * (std::min(kFeatherMitreLimit, 2.0F / length) / length) : incoming;
			for (std::size_t line = 0; line < lines; ++line) {
				mitres[index * lines + line] = mitre;
				mitred[index * lines + line] = points[index] + mitre * profile.lines[line].offset;
				coverages[index * lines + line] = profile.lines[line].coverage;
				peak = std::max(peak, profile.lines[line].coverage);
			}
		}
		// The vertex the edge that leaves a ring point starts each line from: the one the edge before it ends on, but on
		// the outer lines of a corner sharper than the mitre limit. Those are cut square, an offset past the point across
		// the bisector, so each edge's meets the cut in a vertex of its own. The inner lines have one vertex, held at the
		// limit.
		std::vector<std::size_t> leaving(count * lines);
		std::iota(leaving.begin(), leaving.end(), std::size_t{0});
		for (std::size_t index = 0; index < count; ++index) {
			const std::size_t previous = (index + count - 1) % count;
			const std::size_t next = (index + 1) % count;
			const glm::vec2	  sum = normals[previous] + normals[index];
			const float		  length = glm::length(sum);
			if (length <= 1.0e-6F || 2.0F / length <= kFeatherMitreLimit) {
				continue;
			}
			const auto toCut = [&](glm::vec2 normal) {
				const glm::vec2 across = normal + sum / length;
				return across * (2.0F / glm::dot(across, across));
			};
			const glm::vec2 arrivingMitre = toCut(normals[previous]);
			const glm::vec2 leavingMitre = toCut(normals[index]);
			// Normals are to the left, so a left turn's outer lines are those to the right.
			const bool		  outerIsRight = crossOf(normals[previous], normals[index]) > 0.0F;
			const std::size_t outermost = outerIsRight ? 0 : lines - 1;
			const float		  reach = profile.lines[outermost].offset;
			// Where an edge's far end turns the other way, its outer line is an inner one there and is drawn back by up to
			// the limit, further than the cut reaches: on a short edge the cut would turn the band over. The corner is
			// held at the limit there, and the line shifts whole.
			const auto turnsOver = [&](glm::vec2 cutMitre, std::size_t farVertex, float way) {
				const glm::vec2 toFar = (mitred[farVertex] - points[index] - cutMitre * reach) * way;
				return crossOf(toFar, cutMitre) <= 0.0F || crossOf(toFar, mitres[farVertex]) <= 0.0F;
			};
			if (turnsOver(arrivingMitre, leaving[previous * lines + outermost], -1.0F) ||
				turnsOver(leavingMitre, next * lines + outermost, 1.0F)) {
				continue;
			}
			for (std::size_t line = 0; line < lines; ++line) {
				const float offset = profile.lines[line].offset;
				if (outerIsRight ? offset >= 0.0F : offset <= 0.0F) {
					continue;
				}
				const std::size_t vertex = index * lines + line;
				leaving[vertex] = mitred.size();
				mitres[vertex] = arrivingMitre;
				mitres.push_back(leavingMitre);
				mitred[vertex] = points[index] + arrivingMitre * offset;
				mitred.push_back(points[index] + leavingMitre * offset);
				coverages.push_back(profile.lines[line].coverage);
			}
		}
		std::vector<glm::vec2> placed = mitred;

		// An edge shorter than its two mitres reach along it turns a line back: the line's two ends have passed each
		// other, and drawn as they are its triangles would be turned over, across their neighbours. Such a line ends
		// one of three ways.
		// - The edge has gone from the line: its two neighbours' own lines meet, and both ends go there.
		// - Otherwise a whole line's ends both go where the two mitres meet, with the coverage the profile has that far
		//   from the ring: the band's whole part has met itself from two sides, and is drawn once.
		// - Otherwise a ramp's line is left to its neighbours, whose ramps cross there and are blended one over the
		//   other (a little under the two coverages' sum, StrokeBands.h), and this edge's own ramp is a triangle to
		//   where the mitres meet.
		// A line whose two mitres do not meet on its own side of the ring (they are parallel, or meet on the other side)
		// has no such point and stays turned back, its triangles across their neighbours. A mitre with a bisector leans
		// to the line's side of its edge, so two of them always meet there; only the mitre of a turn of 180 degrees,
		// which is the incoming edge's normal and points off the other side, does not. That takes a ring doubled straight
		// back on itself at an end of the short edge (a turn within a float's rounding of 180 degrees), which a wall's
		// outline, a cap, or an opening never is.
		//
		// The three ways are for a line its own edge turns back. Two long sides nearer each other than the stroke
		// reaches, with no short edge where they close (a needle's two sides), are not that: their lines run past each
		// other as they fall and their bands are drawn one over the other.
		//
		// No vertex is further from the ring than kFeatherMitreLimit times its line's offset. A mitred one is that by
		// its mitre, and a meeting point is used only when it is: withinReach measures it to the short edge and the
		// edge either side, and one further off is dropped, its line falling to the next way or staying as it fell.
		const auto turnedBack = [&](std::size_t index, std::size_t line) {
			const std::size_t next = (index + 1) % count;
			return glm::dot(mitred[next * lines + line] - mitred[leaving[index * lines + line]], points[next] - points[index]) <= 0.0F;
		};
		const auto withinReach = [&](glm::vec2 point, std::size_t index, std::size_t line) {
			const float		  limit = kFeatherMitreLimit * std::abs(profile.lines[line].offset);
			const std::size_t previous = (index + count - 1) % count;
			const std::size_t next = (index + 1) % count;
			return distanceToSegment(point, points[previous], points[index]) <= limit ||
				   distanceToSegment(point, points[index], points[next]) <= limit ||
				   distanceToSegment(point, points[next], points[(next + 1) % count]) <= limit;
		};
		const auto neighboursMeet = [&](std::size_t index, std::size_t line) -> std::optional<glm::vec2> {
			const std::size_t previous = (index + count - 1) % count;
			const std::size_t next = (index + 1) % count;
			const std::size_t following = (next + 1) % count;
			if (turnedBack(previous, line) || turnedBack(next, line)) {
				return std::nullopt;
			}
			// The neighbours' own edges meet at the corner the short edge cut off, and their lines a mitre out from it.
			// Past the mitre limit there is no such corner: the neighbours run against each other, as a narrow ring's
			// two sides do, and a hair off parallel their lines would meet far down the ring. Within the limit the
			// point is no further from the ring than the cut-off corner's mitre is long; withinReach holds it there
			// whatever the ring.
			if (glm::length(normals[previous] + normals[next]) < 2.0F / kFeatherMitreLimit) {
				return std::nullopt;
			}
			const float					   offset = profile.lines[line].offset;
			const glm::vec2				   before = points[index] - points[previous];
			const glm::vec2				   after = points[following] - points[next];
			const std::optional<glm::vec2> at =
				meetOf(points[index] + normals[previous] * offset, before, points[next] + normals[next] * offset, after);
			if (!at.has_value() || glm::dot(*at - mitred[leaving[previous * lines + line]], before) <= 0.0F ||
				glm::dot(mitred[following * lines + line] - *at, after) <= 0.0F || !withinReach(*at, index, line)) {
				return std::nullopt;
			}
			return at;
		};
		struct ApexTriangle {
			std::size_t index = 0; // the edge, by its first point
			std::size_t line = 0;  // the ramp line that turned back
			glm::vec2	apex{};
			float		coverage = 0.0F;
		};
		std::vector<ApexTriangle> apexTriangles;
		// How far along its mitre a vertex moved to where two mitres meet lies: a vertex two edges move takes the nearer.
		std::vector<float> reach(mitred.size(), std::numeric_limits<float>::max());
		for (const bool wholeLines : {true, false}) {
			for (std::size_t index = 0; index < count; ++index) {
				const std::size_t next = (index + 1) % count;
				for (std::size_t line = 0; line < lines; ++line) {
					if ((profile.lines[line].coverage >= peak) != wholeLines || !turnedBack(index, line)) {
						continue;
					}
					const std::size_t first = leaving[index * lines + line];
					const std::size_t second = next * lines + line;
					if (const std::optional<glm::vec2> at = neighboursMeet(index, line)) {
						placed[first] = *at;
						placed[second] = *at;
						continue;
					}
					const float		offset = profile.lines[line].offset;
					const glm::vec2 between = points[next] - points[index];
					const float		turn = crossOf(mitres[first], mitres[second]);
					if (std::abs(turn) <= 1.0e-9F) {
						continue;
					}
					const float alongFirst = crossOf(between, mitres[second]) / turn;
					const float alongSecond = crossOf(between, mitres[first]) / turn;
					if (!(alongFirst / offset > 0.0F) || !(alongSecond / offset > 0.0F)) {
						continue;
					}
					// Two mitres with their whole length meet no further along either than the line itself lies. One
					// held at the limit lies flatter than its bisector would and can meet the other a little past the
					// line (under twice as far along it), still over the short edge and no further from it than the
					// offset, or beyond the edge's other end within that end's own mitre.
					const glm::vec2 apex = points[index] + mitres[first] * alongFirst;
					if (!withinReach(apex, index, line)) {
						continue;
					}
					const float		coverage = coverageAt(profile, glm::dot(apex - points[index], normals[index]));
					if (!wholeLines) {
						// The line beside it nearer the ring: where that one turned back too, the ramp has nowhere to be.
						const std::size_t inner = offset > 0.0F ? line - 1 : line + 1;
						if (!turnedBack(index, inner)) {
							apexTriangles.push_back({index, line, apex, coverage});
							continue;
						}
						placed[first] = placed[leaving[index * lines + inner]];
						coverages[first] = coverages[leaving[index * lines + inner]];
						placed[second] = placed[next * lines + inner];
						coverages[second] = coverages[next * lines + inner];
						continue;
					}
					if (std::abs(alongFirst) < reach[first]) {
						reach[first] = std::abs(alongFirst);
						placed[first] = apex;
						coverages[first] = coverage;
					}
					if (std::abs(alongSecond) < reach[second]) {
						reach[second] = std::abs(alongSecond);
						placed[second] = apex;
						coverages[second] = coverage;
					}
				}
			}
		}

		assert(
			base + placed.size() + apexTriangles.size() <= std::numeric_limits<std::uint16_t>::max() &&
			"a stroke's mesh is indexed in 16 bits"
		);
		// Vertices moved to one place are one vertex to the triangles, so a join stays shared.
		std::vector<std::uint16_t>						 shared(placed.size());
		std::map<std::pair<float, float>, std::uint16_t> byPlace;
		for (std::size_t vertex = 0; vertex < placed.size(); ++vertex) {
			out.vertices.push_back(placed[vertex]);
			out.colors.push_back(covered(color, coverages[vertex]));
			const bool moved = placed[vertex] != mitred[vertex];
			shared[vertex] = static_cast<std::uint16_t>(base + vertex);
			if (moved) {
				shared[vertex] = byPlace.try_emplace({placed[vertex].x, placed[vertex].y}, shared[vertex]).first->second;
			}
		}
		std::uint32_t edge = 0;
		const auto	  triangle = [&](std::uint16_t first, std::uint16_t second, std::uint16_t third) {
			   if (first != second && second != third && third != first) {
				   out.indices.insert(out.indices.end(), {first, second, third});
				   if (edgeOfTriangle != nullptr) {
					   edgeOfTriangle->push_back(edge);
				   }
			   }
		};
		for (std::size_t index = 0; index < count; ++index) {
			const std::size_t next = (index + 1) % count;
			edge = ringPoint[index];
			for (std::size_t line = 0; line + 1 < lines; ++line) {
				const std::uint16_t nearFirst = shared[leaving[index * lines + line]];
				const std::uint16_t nearSecond = shared[next * lines + line];
				const std::uint16_t farFirst = shared[leaving[index * lines + line + 1]];
				const std::uint16_t farSecond = shared[next * lines + line + 1];
				const auto			ownApex = std::find_if(apexTriangles.begin(), apexTriangles.end(), [&](const ApexTriangle& candidate) {
					 return candidate.index == index && (candidate.line == line || candidate.line == line + 1);
				 });
				if (ownApex == apexTriangles.end()) {
					triangle(nearFirst, nearSecond, farSecond);
					triangle(nearFirst, farSecond, farFirst);
					continue;
				}
				const auto apex = static_cast<std::uint16_t>(out.vertices.size());
				out.vertices.push_back(ownApex->apex);
				out.colors.push_back(covered(color, ownApex->coverage));
				if (ownApex->line == line) {
					triangle(apex, farSecond, farFirst);
				} else {
					triangle(nearFirst, nearSecond, apex);
				}
			}
			// The square cut at the edge's far end, between its lines' ends and the next edge's starts: nothing where the
			// corner is mitred and the two are one.
			for (std::size_t line = 0; line + 1 < lines; ++line) {
				const std::size_t near = next * lines + line;
				const std::size_t far = near + 1;
				triangle(shared[near], shared[leaving[near]], shared[leaving[far]]);
				triangle(shared[near], shared[leaving[far]], shared[far]);
			}
		}
	}

	void appendFeatheredLine(
		glm::vec2				   start,
		glm::vec2				   end,
		cedar::Color		   color,
		float					   width,
		float					   feather,
		cedar::TessellatedMesh& out
	) {
		const std::array<glm::vec2, 2> points{start, end};
		appendOpenStroke(points, color, width, feather, out);
	}

	void appendOpenStroke(std::span<const glm::vec2> points, cedar::Color color, float width, float feather, cedar::TessellatedMesh& out) {
		assert(out.colors.size() == out.vertices.size() && "an open stroke is appended to a mesh with a colour a vertex");
		std::vector<glm::vec2> line;
		line.reserve(points.size());
		for (const glm::vec2 point : points) {
			if (line.empty() || glm::distance(line.back(), point) > kSamePoint) {
				line.push_back(point);
			}
		}
		if (line.size() < 2 || !(width > 0.0F)) {
			return;
		}
		const std::size_t	   count = line.size();
		std::vector<glm::vec2> normals(count - 1);
		for (std::size_t index = 0; index + 1 < count; ++index) {
			const glm::vec2 along = line[index + 1] - line[index];
			normals[index] = glm::vec2{-along.y, along.x} / glm::length(along);
		}
		const FeatherProfile profile = featherProfile(-width * 0.5F, width * 0.5F, feather);
		const std::size_t	 base = out.vertices.size();
		assert(base + count * profile.count <= std::numeric_limits<std::uint16_t>::max() && "a stroke's mesh is indexed in 16 bits");
		for (std::size_t index = 0; index < count; ++index) {
			// An end is cut square. A point between two segments is mitred: the unit offset there lies along the sum
			// of their normals, as long as keeps it one offset from each segment, and no longer than the mitre limit.
			// A line that doubles straight back has no such sum and keeps the first segment's normal.
			const glm::vec2 before = normals[index > 0 ? index - 1 : 0];
			const glm::vec2 after = normals[index + 1 < count ? index : count - 2];
			glm::vec2		reach = before;
			if (index > 0 && index + 1 < count) {
				const glm::vec2 sum = before + after;
				const float		sumLength = glm::length(sum);
				if (sumLength > kSamePoint) {
					reach = sum / sumLength * std::min(sumLength / (1.0F + glm::dot(before, after)), kFeatherMitreLimit);
				}
			}
			for (std::size_t profileLine = 0; profileLine < profile.count; ++profileLine) {
				out.vertices.push_back(line[index] + reach * profile.lines[profileLine].offset);
				out.colors.push_back(covered(color, profile.lines[profileLine].coverage));
			}
		}
		for (std::size_t index = 0; index + 1 < count; ++index) {
			appendSpan(base + index * profile.count, base + (index + 1) * profile.count, profile.count, out);
		}
	}

	void appendFeatheredSideBand(
		glm::vec2				   corner,
		glm::vec2				   along,
		glm::vec2				   across,
		cedar::Color		   color,
		float					   feather,
		cedar::TessellatedMesh& out
	) {
		assert(out.colors.size() == out.vertices.size() && "a feathered band is appended to a mesh with a colour a vertex");
		const float width = glm::length(across);
		if (!(glm::length(along) > kSamePoint) || !(width > kSamePoint)) {
			return;
		}
		const FeatherProfile profile = featherProfile(0.0F, width, feather, false);
		const std::size_t	 base = out.vertices.size();
		assert(base + 2 * profile.count <= std::numeric_limits<std::uint16_t>::max() && "a mesh is indexed in 16 bits");
		for (const glm::vec2 start : {corner, corner + along}) {
			for (std::size_t line = 0; line < profile.count; ++line) {
				out.vertices.push_back(start + across * (profile.lines[line].offset / width));
				out.colors.push_back(covered(color, profile.lines[line].coverage));
			}
		}
		appendSpan(base, base + profile.count, profile.count, out);
	}

	void appendFeatheredRectangle(
		glm::vec2				   corner,
		glm::vec2				   along,
		glm::vec2				   across,
		cedar::Color		   color,
		float					   feather,
		cedar::TessellatedMesh& out
	) {
		assert(out.colors.size() == out.vertices.size() && "a feathered rectangle is appended to a mesh with a colour a vertex");
		const float length = glm::length(along);
		const float width = glm::length(across);
		if (!(length > kSamePoint) || !(width > kSamePoint)) {
			return;
		}
		const FeatherProfile alongProfile = featherProfile(0.0F, length, feather);
		const FeatherProfile acrossProfile = featherProfile(0.0F, width, feather);
		const std::size_t	 base = out.vertices.size();
		assert(
			base + alongProfile.count * acrossProfile.count <= std::numeric_limits<std::uint16_t>::max() && "a mesh is indexed in 16 bits"
		);
		const auto coverageAt = [&](std::size_t alongLine, std::size_t acrossLine) {
			return alongProfile.lines[alongLine].coverage * acrossProfile.lines[acrossLine].coverage;
		};
		const auto vertexAt = [&](std::size_t alongLine, std::size_t acrossLine) {
			return static_cast<std::uint16_t>(base + alongLine * acrossProfile.count + acrossLine);
		};
		for (std::size_t alongLine = 0; alongLine < alongProfile.count; ++alongLine) {
			for (std::size_t acrossLine = 0; acrossLine < acrossProfile.count; ++acrossLine) {
				out.vertices.push_back(
					corner + along * (alongProfile.lines[alongLine].offset / length) +
					across * (acrossProfile.lines[acrossLine].offset / width)
				);
				out.colors.push_back(covered(color, coverageAt(alongLine, acrossLine)));
			}
		}
		for (std::size_t alongLine = 0; alongLine + 1 < alongProfile.count; ++alongLine) {
			for (std::size_t acrossLine = 0; acrossLine + 1 < acrossProfile.count; ++acrossLine) {
				// Each cell is cut along the diagonal its coverage changes most along, so a corner's two ramps meet on
				// the corner's own diagonal as a mitre does.
				const float			ownDiagonal = std::abs(coverageAt(alongLine, acrossLine) - coverageAt(alongLine + 1, acrossLine + 1));
				const float			otherDiagonal = std::abs(coverageAt(alongLine + 1, acrossLine) - coverageAt(alongLine, acrossLine + 1));
				const std::uint16_t first = vertexAt(alongLine, acrossLine);
				const std::uint16_t second = vertexAt(alongLine + 1, acrossLine);
				const std::uint16_t third = vertexAt(alongLine + 1, acrossLine + 1);
				const std::uint16_t fourth = vertexAt(alongLine, acrossLine + 1);
				if (ownDiagonal >= otherDiagonal) {
					out.indices.insert(out.indices.end(), {first, second, third, first, third, fourth});
				} else {
					out.indices.insert(out.indices.end(), {first, second, fourth, second, third, fourth});
				}
			}
		}
	}

} // namespace assets
