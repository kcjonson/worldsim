#include "assets/figure/FigureRings.h"

#include "assets/PartsAsset.h"
#include "assets/StrokeBands.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>

namespace assets {

	namespace {

		// A rim's corner that turns more than 60 degrees (the cosine of the turn under this) is rounded, not mitred, so
		// a sharp end does not grow a spike.
		constexpr float kRoundCornerCosine = 0.5F;
		// Cloth's own drawn edges are a line this far past them, from this density up.
		constexpr float kClothEdgeWidth = 0.008F;
		constexpr float kClothEdgeLod = 48.0F;
		// From this one, those on skin are: with no line there pale cloth is lost against it. A pixel of the full colour
		// takes over a garment a few pixels high.
		constexpr float kSkinEdgeLod = 24.0F;
		constexpr float kSkinEdgeOpacity = 0.5F;

		/// Which side of the line along `edge` through `from` a point is on, and how far times the edge's length:
		/// positive to its left.
		float sideOf(glm::vec2 edge, glm::vec2 from, glm::vec2 point) {
			return edge.x * (point.y - from.y) - edge.y * (point.x - from.x);
		}

		/// The part of `ring` where `sides`, one for each of its points, is not negative.
		Ring clipToSides(std::span<const glm::vec2> ring, std::span<const float> sides) {
			Ring out;
			out.reserve(ring.size() + 1);
			for (size_t i = 0; i < ring.size(); ++i) {
				const size_t next = i + 1 < ring.size() ? i + 1 : 0;
				if (sides[i] >= 0.0F) {
					out.push_back(ring[i]);
				}
				if ((sides[i] >= 0.0F) != (sides[next] >= 0.0F)) {
					out.push_back(ring[i] + (ring[next] - ring[i]) * (sides[i] / (sides[i] - sides[next])));
				}
			}
			return out;
		}

	} // namespace

	Ring clipConvex(std::span<const glm::vec2> whole, std::span<const glm::vec2> clip) {
		// The box of `whole` past an edge by more than this, either way, says the side of every point without a look
		// at them, rounding included.
		constexpr float		 kClear = 1.0e-6F;
		const float			 sign = turnOf(clip);
		const Box			 box = boxOf(whole);
		const glm::vec2		 middle = (box.low + box.high) / 2.0F;
		const glm::vec2		 half = (box.high - box.low) / 2.0F;
		Ring				 subject(whole.begin(), whole.end());
		ScratchVector<float> sides;
		sides.reserve(whole.size() + clip.size());
		for (size_t i = 0; i < clip.size() && subject.size() >= 3; ++i) {
			const glm::vec2 from = clip[i];
			const glm::vec2 edge = clip[i + 1 < clip.size() ? i + 1 : 0] - from;
			const float		middleSide = sign * sideOf(edge, from, middle);
			const float		reach = std::abs(edge.x) * half.y + std::abs(edge.y) * half.x;
			if (middleSide + reach < -kClear) {
				return {};
			}
			if (middleSide - reach > kClear) {
				continue;
			}
			sides.resize(subject.size());
			float least = 0.0F;
			for (size_t point = 0; point < subject.size(); ++point) {
				sides[point] = sign * sideOf(edge, from, subject[point]);
				least = std::min(least, sides[point]);
			}
			if (least < 0.0F) {
				subject = clipToSides(subject, sides);
			}
		}
		return subject.size() >= 3 ? subject : Ring{};
	}

	ScratchVector<Ring> convexDifference(std::span<const glm::vec2> whole, std::span<const glm::vec2> hole) {
		ScratchVector<Ring> pieces;
		Ring				subject(whole.begin(), whole.end());
		if (hole.size() < 3) {
			if (subject.size() >= 3) {
				pieces.push_back(std::move(subject));
			}
			return pieces;
		}
		const float			 sign = turnOf(hole);
		ScratchVector<float> inward;
		ScratchVector<float> outward;
		for (size_t i = 0; i < hole.size() && subject.size() >= 3; ++i) {
			const glm::vec2 from = hole[i];
			const glm::vec2 edge = hole[(i + 1) % hole.size()] - from;
			inward.clear();
			outward.clear();
			for (const glm::vec2 point : subject) {
				inward.push_back(sign * sideOf(edge, from, point));
				outward.push_back(-inward.back());
			}
			Ring outside = clipToSides(subject, outward);
			if (outside.size() >= 3 && std::abs(signedArea(outside)) > 1.0e-9F) {
				pieces.push_back(std::move(outside));
			}
			subject = clipToSides(subject, inward);
		}
		return pieces;
	}

	Ring hullOf(Ring points) {
		Ring hull;
		hullOf(points, hull);
		return hull;
	}

	void hullOf(Ring& points, Ring& hull) {
		std::ranges::sort(points, beforeInHull);
		points.erase(std::unique(points.begin(), points.end()), points.end());
		hull.resize(points.size() * 2);
		hull.resize(hullOfSorted(points, hull));
	}

	ScratchVector<Ring> convexDifference(ScratchVector<Ring> pieces, const ScratchVector<Ring>& holes) {
		for (const Ring& hole : holes) {
			ScratchVector<Ring> left;
			for (Ring& piece : pieces) {
				if (boxOf(piece).apartFrom(boxOf(hole))) {
					left.push_back(std::move(piece));
					continue;
				}
				std::ranges::move(convexDifference(piece, hole), std::back_inserter(left));
			}
			pieces = std::move(left);
		}
		return pieces;
	}

	float areaLess(std::span<const glm::vec2> piece, std::span<const Ring> holes) {
		const Box box = boxOf(piece);
		while (!holes.empty() && boxOf(holes.front()).apartFrom(box)) {
			holes = holes.subspan(1);
		}
		if (holes.empty()) {
			return std::abs(signedArea(piece));
		}
		const FigureScratch::Use cutting;
		float					 area = 0.0F;
		for (const Ring& left : convexDifference(piece, holes.front())) {
			area += areaLess(left, holes.subspan(1));
		}
		return area;
	}

	Ring grown(std::span<const glm::vec2> ring, float distance) {
		const size_t count = ring.size();
		if (count < 3) {
			return {ring.begin(), ring.end()};
		}
		const float sign = turnOf(ring);
		const auto	outward = [&](size_t index) {
			 const glm::vec2 edge = ring[index + 1 < count ? index + 1 : 0] - ring[index];
			 const float	 length = glm::length(edge);
			 return length > 0.0F ? glm::vec2{edge.y, -edge.x} * (sign / length) : glm::vec2{0.0F};
		};
		Ring out;
		out.reserve(count * 2);
		glm::vec2 after = outward(count - 1);
		for (size_t i = 0; i < count; ++i) {
			const glm::vec2 before = after;
			after = outward(i);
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

	Ring shrunk(std::span<const glm::vec2> ring, float distance) {
		const float			 sign = turnOf(ring);
		Ring				 subject(ring.begin(), ring.end());
		ScratchVector<float> sides;
		for (size_t i = 0; i < ring.size() && subject.size() >= 3; ++i) {
			const glm::vec2 edge = ring[(i + 1) % ring.size()] - ring[i];
			const float		inside = distance * glm::length(edge);
			sides.clear();
			for (const glm::vec2 point : subject) {
				sides.push_back(sign * sideOf(edge, ring[i], point) - inside);
			}
			subject = clipToSides(subject, sides);
		}
		return subject.size() >= 3 ? subject : Ring{};
	}

	std::optional<std::pair<float, float>> stretchInside(std::span<const glm::vec2> ring, glm::vec2 from, glm::vec2 to) {
		const float sign = turnOf(ring);
		float		enters = 0.0F;
		float		leaves = 1.0F;
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2 along = ring[(i + 1) % ring.size()] - ring[i];
			const float		fromInside = sign * sideOf(along, ring[i], from);
			const float		toInside = sign * sideOf(along, ring[i], to);
			if (fromInside < 0.0F && toInside < 0.0F) {
				return std::nullopt;
			}
			if (fromInside < 0.0F) {
				enters = std::max(enters, fromInside / (fromInside - toInside));
			} else if (toInside < 0.0F) {
				leaves = std::min(leaves, fromInside / (fromInside - toInside));
			}
		}
		return enters < leaves ? std::optional{std::pair{enters, leaves}} : std::nullopt;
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

	namespace {

		void appendEdges(const ClothFace& face, cedar::Color color, float width, const Ring* within, TriangleWork& out) {
			for (const std::vector<glm::vec2>& line : face.lines) {
				// It is broken where it doubles back, as a cuff seen edge on does, since a mitre there is a spike.
				size_t from = 0;
				for (size_t point = 1; point < line.size(); ++point) {
					if (point + 1 < line.size() && glm::dot(line[point] - line[point - 1], line[point + 1] - line[point]) > 0.0F) {
						continue;
					}
					cedar::TessellatedMesh band;
					appendOpenStroke(std::span(line).subspan(from, point + 1 - from), color, 2.0F * width, 0.0F, band);
					if (within == nullptr) {
						out.append(band);
					} else {
						for (size_t corner = 0; corner + 2 < band.indices.size(); corner += 3) {
							Ring triangle;
							for (size_t next = 0; next < 3; ++next) {
								const cedar::Vec2 vertex = band.vertices[band.indices[corner + next]];
								triangle.emplace_back(vertex.x, vertex.y);
							}
							appendConvexFill(clipConvex(triangle, *within), color, out);
						}
					}
					from = point;
				}
			}
		}

	} // namespace

	bool drawsSkinEdgesAlone(float pixelsPerMeter) {
		return drawnAt(kSkinEdgeLod, pixelsPerMeter) && !drawnAt(kClothEdgeLod, pixelsPerMeter);
	}

	void appendSkinEdges(const ClothFace& face, const ViewConfig& view, float pixelsPerMeter, TriangleWork& out) {
		cedar::Color faint = view.outlineColor;
		faint.a *= kSkinEdgeOpacity;
		appendEdges(face, faint, view.lineWidthMeters(view.outlineHalfWidthMeters(), pixelsPerMeter), nullptr, out);
	}

	void appendClothEdges(const ClothFace& face, const ViewConfig& view, float pixelsPerMeter, const Ring* within, TriangleWork& out) {
		if (drawnAt(kClothEdgeLod, pixelsPerMeter)) {
			appendEdges(face, view.outlineColor, view.lineWidthMeters(kClothEdgeWidth, pixelsPerMeter), within, out);
		}
	}

} // namespace assets
