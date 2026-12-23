#include "assets/figure/FigureRings.h"

#include "assets/StrokeBands.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>

namespace assets {

	namespace {

		// A rim's corner that turns more than 60 degrees (the cosine of the turn under this) is rounded, not mitred, so
		// a sharp end does not grow a spike.
		constexpr float kRoundCornerCosine = 0.5F;
		// Cloth's own drawn edges are a line this far past them, from this density up.
		constexpr float kClothEdgeWidth = 0.008F;
		constexpr float kClothEdgeLod = 48.0F;

	} // namespace

	void clipToLine(const Ring& ring, glm::vec2 from, glm::vec2 to, float keepSign, Ring& out) {
		out.clear();
		const glm::vec2 edge = to - from;
		const auto		side = [&](glm::vec2 point) { return keepSign * (edge.x * (point.y - from.y) - edge.y * (point.x - from.x)); };
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2 current = ring[i];
			const glm::vec2 next = ring[(i + 1) % ring.size()];
			const float		currentSide = side(current);
			const float		nextSide = side(next);
			if (currentSide >= 0.0F) {
				out.push_back(current);
			}
			if ((currentSide >= 0.0F) != (nextSide >= 0.0F)) {
				out.push_back(current + (next - current) * (currentSide / (currentSide - nextSide)));
			}
		}
	}

	Ring clipToLine(const Ring& ring, glm::vec2 from, glm::vec2 to, float keepSign) {
		Ring out;
		clipToLine(ring, from, to, keepSign, out);
		return out;
	}

	void clipConvex(Ring& subject, const Ring& clip, float sign, Ring& spare) {
		for (size_t i = 0; i < clip.size() && subject.size() >= 3; ++i) {
			clipToLine(subject, clip[i], clip[(i + 1) % clip.size()], sign, spare);
			subject.swap(spare);
		}
		if (subject.size() < 3) {
			subject.clear();
		}
	}

	float turnOf(const Ring& ring) {
		return signedArea(ring) >= 0.0F ? 1.0F : -1.0F;
	}

	Ring clipConvex(Ring subject, const Ring& clip) {
		Ring spare;
		spare.reserve(subject.size() + clip.size());
		clipConvex(subject, clip, turnOf(clip), spare);
		return subject;
	}

	Box boxOf(std::span<const glm::vec2> ring) {
		Box box;
		for (const glm::vec2 point : ring) {
			box.low = glm::min(box.low, point);
			box.high = glm::max(box.high, point);
		}
		return box;
	}

	std::vector<Ring> convexDifference(Ring subject, const Ring& hole) {
		std::vector<Ring> pieces;
		if (hole.size() < 3) {
			if (subject.size() >= 3) {
				pieces.push_back(std::move(subject));
			}
			return pieces;
		}
		const float sign = turnOf(hole);
		for (size_t i = 0; i < hole.size() && subject.size() >= 3; ++i) {
			const glm::vec2 from = hole[i];
			const glm::vec2 to = hole[(i + 1) % hole.size()];
			Ring			outside = clipToLine(subject, from, to, -sign);
			if (outside.size() >= 3 && std::abs(signedArea(outside)) > 1.0e-9F) {
				pieces.push_back(std::move(outside));
			}
			subject = clipToLine(subject, from, to, sign);
		}
		return pieces;
	}

	std::vector<Ring> convexDifference(std::vector<Ring> pieces, const std::vector<Ring>& holes) {
		for (const Ring& hole : holes) {
			std::vector<Ring> left;
			for (Ring& piece : pieces) {
				std::ranges::move(convexDifference(std::move(piece), hole), std::back_inserter(left));
			}
			pieces = std::move(left);
		}
		return pieces;
	}

	Ring grown(const Ring& ring, float distance) {
		const size_t count = ring.size();
		if (count < 3) {
			return ring;
		}
		const float sign = turnOf(ring);
		const auto	outward = [&](size_t index) {
			 const glm::vec2 edge = ring[(index + 1) % count] - ring[index];
			 const float	 length = glm::length(edge);
			 return length > 0.0F ? glm::vec2{edge.y, -edge.x} * (sign / length) : glm::vec2{0.0F};
		};
		Ring out;
		out.reserve(count);
		for (size_t i = 0; i < count; ++i) {
			const glm::vec2 before = outward((i + count - 1) % count);
			const glm::vec2 after = outward(i);
			const glm::vec2 sum = before + after;
			if (glm::dot(before, after) >= kRoundCornerCosine) {
				out.push_back(ring[i] + sum * (2.0F / glm::dot(sum, sum) * distance));
				continue;
			}
			out.push_back(ring[i] + before * distance);
			if (glm::dot(sum, sum) > 1.0e-12F) {
				out.push_back(ring[i] + glm::normalize(sum) * distance);
			}
			out.push_back(ring[i] + after * distance);
		}
		return out;
	}

	void appendStarFill(std::span<const glm::vec2> ring, cedar::Color color, TriangleWork& out) {
		if (ring.size() < 3) {
			return;
		}
		glm::vec2 middle{0.0F};
		for (const glm::vec2 point : ring) {
			middle += point;
		}
		const uint32_t centre = out.add(middle / static_cast<float>(ring.size()), color);
		const uint32_t first = out.add(ring[0], color);
		uint32_t	   previous = first;
		for (size_t i = 1; i < ring.size(); ++i) {
			const uint32_t current = out.add(ring[i], color);
			out.indices.insert(out.indices.end(), {centre, previous, current});
			previous = current;
		}
		out.indices.insert(out.indices.end(), {centre, previous, first});
	}

	void appendClothEdges(const ClothFace& face, const ViewConfig& view, float pixelsPerMeter, const Ring* within, TriangleWork& out) {
		if (!drawnAt(kClothEdgeLod, pixelsPerMeter)) {
			return;
		}
		for (const Ring& line : face.lines) {
			// It is broken where it doubles back, as a cuff seen edge on does, since a mitre there is a spike.
			size_t from = 0;
			for (size_t point = 1; point < line.size(); ++point) {
				if (point + 1 < line.size() && glm::dot(line[point] - line[point - 1], line[point + 1] - line[point]) > 0.0F) {
					continue;
				}
				cedar::TessellatedMesh band;
				appendOpenStroke(
					std::span(line).subspan(from, point + 1 - from), view.outlineColor, 2.0F * view.lineWidthMeters(kClothEdgeWidth, pixelsPerMeter), 0.0F, band
				);
				if (within == nullptr) {
					out.append(band);
				} else {
					for (size_t corner = 0; corner + 2 < band.indices.size(); corner += 3) {
						Ring triangle;
						for (size_t next = 0; next < 3; ++next) {
							const cedar::Vec2 vertex = band.vertices[band.indices[corner + next]];
							triangle.emplace_back(vertex.x, vertex.y);
						}
						appendConvexFill(clipConvex(triangle, *within), view.outlineColor, out);
					}
				}
				from = point;
			}
		}
	}

} // namespace assets
