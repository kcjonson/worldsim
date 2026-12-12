#include "assets/StrokeBands.h"

#include <vector/SVGLoader.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace assets {

	namespace {

		// Ring points closer than this, in the ring's units, are one point.
		constexpr float kSamePoint = 1.0e-6F;

		Foundation::Color covered(Foundation::Color color, float coverage) {
			return {color.r, color.g, color.b, color.a * coverage};
		}

		/// The quads between each line of the profile and the next, between two cross-sections whose vertices are
		/// `first + line` and `second + line`.
		void appendSpan(std::size_t first, std::size_t second, std::size_t lines, renderer::TessellatedMesh& out) {
			for (std::size_t line = 0; line + 1 < lines; ++line) {
				const auto nearFirst = static_cast<std::uint16_t>(first + line);
				const auto nearSecond = static_cast<std::uint16_t>(second + line);
				const auto farFirst = static_cast<std::uint16_t>(first + line + 1);
				const auto farSecond = static_cast<std::uint16_t>(second + line + 1);
				out.indices.insert(out.indices.end(), {nearFirst, nearSecond, farSecond, nearFirst, farSecond, farFirst});
			}
		}

	} // namespace

	void appendClosedStroke(std::span<const glm::vec2> ring, Foundation::Color color, float width, renderer::TessellatedMesh& out) {
		renderer::LoadedSVGShape shape;
		shape.paths.emplace_back(std::vector<glm::vec2>(ring.begin(), ring.end()), true);
		shape.hasFill = false;
		shape.hasStroke = true;
		shape.strokeColor = color;
		shape.strokeWidth = width;
		renderer::appendShapeMesh(shape, out);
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
			// Full from the hard edge to half a feather short of the far one, or from the first ramped down already.
			add(nearOffset, std::min(1.0F, (width + half) / feather));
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
		Foundation::Color		   color,
		float					   width,
		float					   feather,
		renderer::TessellatedMesh& out
	) {
		assert(out.colors.size() == out.vertices.size() && "a feathered stroke is appended to a mesh with a colour a vertex");
		std::vector<glm::vec2> points;
		points.reserve(ring.size());
		for (const glm::vec2 point : ring) {
			if (points.empty() || glm::distance(points.back(), point) > kSamePoint) {
				points.push_back(point);
			}
		}
		while (points.size() > 1 && glm::distance(points.back(), points.front()) <= kSamePoint) {
			points.pop_back();
		}
		if (points.size() < 3 || !(width > 0.0F)) {
			return;
		}
		const FeatherProfile profile = featherProfile(-width * 0.5F, width * 0.5F, feather);
		const std::size_t	 count = points.size();
		const std::size_t	 base = out.vertices.size();
		assert(base + count * profile.count <= std::numeric_limits<std::uint16_t>::max() && "a stroke's mesh is indexed in 16 bits");

		const auto leftNormal = [&points, count](std::size_t from) {
			const glm::vec2 along = glm::normalize(points[(from + 1) % count] - points[from]);
			return glm::vec2{-along.y, along.x};
		};
		for (std::size_t index = 0; index < count; ++index) {
			// The mitre is 1 / cos(half the turn) offsets long, 2 / |sum|; a ring that doubles back on itself has none
			// and goes an offset along its last edge's normal.
			const glm::vec2 incoming = leftNormal((index + count - 1) % count);
			const glm::vec2 sum = incoming + leftNormal(index);
			const float		length = glm::length(sum);
			const glm::vec2 mitre = length > 1.0e-6F ? sum * (std::min(kFeatherMitreLimit, 2.0F / length) / length) : incoming;
			for (std::size_t line = 0; line < profile.count; ++line) {
				out.vertices.push_back(points[index] + mitre * profile.lines[line].offset);
				out.colors.push_back(covered(color, profile.lines[line].coverage));
			}
		}
		for (std::size_t index = 0; index < count; ++index) {
			appendSpan(base + index * profile.count, base + ((index + 1) % count) * profile.count, profile.count, out);
		}
	}

	void appendFeatheredLine(
		glm::vec2				   start,
		glm::vec2				   end,
		Foundation::Color		   color,
		float					   width,
		float					   feather,
		renderer::TessellatedMesh& out
	) {
		assert(out.colors.size() == out.vertices.size() && "a feathered line is appended to a mesh with a colour a vertex");
		const glm::vec2 along = end - start;
		const float		length = glm::length(along);
		if (!(length > kSamePoint) || !(width > 0.0F)) {
			return;
		}
		const glm::vec2		 normal = glm::vec2{-along.y, along.x} / length;
		const FeatherProfile profile = featherProfile(-width * 0.5F, width * 0.5F, feather);
		const std::size_t	 base = out.vertices.size();
		assert(base + 2 * profile.count <= std::numeric_limits<std::uint16_t>::max() && "a stroke's mesh is indexed in 16 bits");
		for (const glm::vec2 point : {start, end}) {
			for (std::size_t line = 0; line < profile.count; ++line) {
				out.vertices.push_back(point + normal * profile.lines[line].offset);
				out.colors.push_back(covered(color, profile.lines[line].coverage));
			}
		}
		appendSpan(base, base + profile.count, profile.count, out);
	}

	void appendFeatheredRectangle(
		glm::vec2				   corner,
		glm::vec2				   along,
		glm::vec2				   across,
		Foundation::Color		   color,
		float					   feather,
		renderer::TessellatedMesh& out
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
