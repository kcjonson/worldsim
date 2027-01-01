#include "assets/PartsAsset.h"

#include "assets/AssetMarks.h"
#include "assets/ItemView.h"
#include "assets/LodSvg.h"
#include "assets/NamedFiles.h"
#include "assets/PointTurn.h"
#include "assets/UseAreaRoom.h"

#include <boolean/RingBoolean.h>
#include <polygon/Polygon.h>
#include <cedar/vector/ArtBuild.h>

#include <glm/common.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <utility>

namespace assets {

	namespace {

		using Ring2 = std::vector<glm::vec2>;

		// The geometry library's unit: its booleans simplify by a millimetre and the nav mesh admits rings
		// rounded to the millimetre, so the union and the overlap test round there too.
		constexpr double kMillimetresPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
		constexpr float	 kPi = std::numbers::pi_v<float>;

		std::string formatted(const char* format, auto... values) {
			std::array<char, 512> buffer{};
			std::snprintf(buffer.data(), buffer.size(), format, values...);
			return buffer.data();
		}

		std::string inQuotes(const std::string& text) {
			return "'" + text + "'";
		}

		/// Rule 13: a finite number within kLargestPartsLengthMeters of zero.
		bool withinPartsLimit(float meters) {
			return std::abs(meters) <= kLargestPartsLengthMeters;
		}

		struct NamedLength {
			const char* name;
			float		meters;
		};

		/// The first of `lengths` past rule 13's limit, as its error words it ("maxX -3e+38 m").
		std::optional<std::string> firstPastLimit(std::initializer_list<NamedLength> lengths) {
			for (const NamedLength& length : lengths) {
				if (!withinPartsLimit(length.meters)) {
					return formatted("%s %g m", length.name, static_cast<double>(length.meters));
				}
			}
			return std::nullopt;
		}

		std::string pastLimitMessage(const std::string& where, const std::string& offending) {
			return where + " has " + offending + formatted("; a parts length is finite and at most %g m from zero", static_cast<double>(kLargestPartsLengthMeters));
		}

		// ─── Reading the XML ─────────────────────────────────────────────────────────────────────────

		class XmlReader {
		  public:
			XmlReader(const std::string& newDefName, ValidationReport& newReport)
				: defName(newDefName),
				  report(newReport) {}

			/// An attribute as a finite number; `fallback` when it is missing (an error when there is none).
			float number(const pugi::xml_node& node, const char* attribute, const std::string& where, std::optional<float> fallback = std::nullopt) {
				const pugi::xml_attribute found = node.attribute(attribute);
				if (!found) {
					if (!fallback.has_value()) {
						error(where, std::string("<") + node.name() + "> needs " + attribute);
					}
					return fallback.value_or(0.0F);
				}
				const std::optional<float> value = parseSvgNumber(found.value());
				if (!value.has_value()) {
					error(where, std::string("<") + node.name() + "> " + attribute + "=\"" + found.value() + "\" is not a number");
					return fallback.value_or(0.0F);
				}
				return *value;
			}

			void unknown(const pugi::xml_node& node, const std::string& where) {
				error(where, std::string("<") + node.name() + "> is not read here");
			}

			void error(const std::string& where, const std::string& message) {
				report.add(Severity::Error, defName, "parts", message, where);
			}

		  private:
			const std::string& defName;
			ValidationReport&  report;
		};

		std::vector<std::string> words(const std::string& text) {
			std::istringstream		 stream(text);
			std::vector<std::string> out;
			for (std::string word; stream >> word;) {
				out.push_back(word);
			}
			return out;
		}

		void readFootprint(const pugi::xml_node& node, AuthoredFootprint& footprint, const std::string& where, XmlReader& reader) {
			for (const pugi::xml_node shape : node.children()) {
				if (shape.type() != pugi::node_element) {
					continue;
				}
				const std::string_view name = shape.name();
				if (name == "rect") {
					footprint.shape = AuthoredFootprint::Shape::Rect;
					footprint.minX = reader.number(shape, "minX", where);
					footprint.minY = reader.number(shape, "minY", where);
					footprint.maxX = reader.number(shape, "maxX", where);
					footprint.maxY = reader.number(shape, "maxY", where);
				} else if (name == "round") {
					footprint.shape = AuthoredFootprint::Shape::Round;
					footprint.x = reader.number(shape, "x", where, 0.0F);
					footprint.y = reader.number(shape, "y", where, 0.0F);
					footprint.radius = reader.number(shape, "radius", where);
					footprint.sides = reader.number(shape, "sides", where);
				} else {
					reader.unknown(shape, where);
					continue;
				}
				++footprint.shapeCount;
			}
		}

		void readAreaShapes(const pugi::xml_node& node, AuthoredArea& area, const std::string& where, XmlReader& reader) {
			for (const pugi::xml_node shape : node.children()) {
				if (shape.type() != pugi::node_element) {
					continue;
				}
				const std::string_view name = shape.name();
				AuthoredAreaShape	   out;
				if (name == "around") {
					out.kind = AuthoredAreaShape::Kind::Around;
					out.distanceMeters = reader.number(shape, "distanceMeters", where);
				} else if (name == "circle") {
					out.kind = AuthoredAreaShape::Kind::Circle;
					out.x = reader.number(shape, "x", where, 0.0F);
					out.y = reader.number(shape, "y", where, 0.0F);
					out.radius = reader.number(shape, "radius", where);
				} else if (name == "rect" || name == "drawing") {
					out.kind = name == "rect" ? AuthoredAreaShape::Kind::Rect : AuthoredAreaShape::Kind::Drawing;
					out.minX = reader.number(shape, "minX", where);
					out.minY = reader.number(shape, "minY", where);
					out.maxX = reader.number(shape, "maxX", where);
					out.maxY = reader.number(shape, "maxY", where);
					out.file = shape.attribute("file").as_string();
					if (out.kind == AuthoredAreaShape::Kind::Drawing && out.file.empty()) {
						reader.error(where, "<drawing> needs a file");
					}
				} else if (name == "area") {
					continue; // read by the caller
				} else {
					reader.unknown(shape, where);
					continue;
				}
				area.shapes.push_back(std::move(out));
			}
		}

		// ─── Geometry helpers ────────────────────────────────────────────────────────────────────────

		geometry::Ring toMillimetres(const Ring2& ring) {
			geometry::Ring out;
			out.reserve(ring.size());
			for (const glm::vec2& point : ring) {
				out.push_back(
					{std::llround(static_cast<double>(point.x) * kMillimetresPerMeter), std::llround(static_cast<double>(point.y) * kMillimetresPerMeter)}
				);
			}
			return out;
		}

		Ring2 toMeters(const geometry::Ring& ring) {
			Ring2 out;
			out.reserve(ring.size());
			for (const geometry::Vec2i64& point : ring) {
				out.push_back({static_cast<float>(static_cast<double>(point.x) / kMillimetresPerMeter),
							   static_cast<float>(static_cast<double>(point.y) / kMillimetresPerMeter)});
			}
			return out;
		}

		/// How deep two parts must reach into each other to overlap in plan: parts authored to touch, flush at any
		/// turn, differ by float error far under a millimetre, and an overlap a millimetre deep is one on purpose.
		constexpr double kOverlapToleranceMeters = 0.001;

		/// Whether two convex footprints (a rect or a regular polygon, wound with interior on the left) overlap in
		/// plan: shrunk inward by half the tolerance each, they still share area. Each footprint is the
		/// intersection of its edges' half-planes, so the shrunk overlap is the first ring clipped by every half-
		/// plane of both, each moved inward by half the tolerance. Unrounded, in double.
		bool overlapInPlan(const Ring2& first, const Ring2& second) {
			std::vector<glm::dvec2> clipped;
			for (const glm::vec2& point : first) {
				clipped.emplace_back(point);
			}
			const double inset = kOverlapToleranceMeters * 0.5;
			for (const Ring2* ring : {&first, &second}) {
				for (size_t i = 0; i < ring->size() && clipped.size() >= 3; ++i) {
					const glm::dvec2 start((*ring)[i]);
					const glm::dvec2 end((*ring)[(i + 1) % ring->size()]);
					const glm::dvec2 along = end - start;
					const double	 length = std::hypot(along.x, along.y);
					// Signed distance inside the edge's half-plane, less the inset: kept where it is 0 or more.
					const auto inside = [&](const glm::dvec2& point) {
						return (along.x * (point.y - start.y) - along.y * (point.x - start.x)) / length - inset;
					};
					std::vector<glm::dvec2> kept;
					for (size_t j = 0; j < clipped.size(); ++j) {
						const glm::dvec2& current = clipped[j];
						const glm::dvec2& next = clipped[(j + 1) % clipped.size()];
						const double	  currentSide = inside(current);
						const double	  nextSide = inside(next);
						if (currentSide >= 0.0) {
							kept.push_back(current);
						}
						if ((currentSide >= 0.0) != (nextSide >= 0.0)) {
							kept.push_back(current + (next - current) * (currentSide / (currentSide - nextSide)));
						}
					}
					clipped = std::move(kept);
				}
			}
			double doubledArea = 0.0;
			for (size_t j = 0; j < clipped.size(); ++j) {
				const glm::dvec2& current = clipped[j];
				const glm::dvec2& next = clipped[(j + 1) % clipped.size()];
				doubledArea += current.x * next.y - next.x * current.y;
			}
			return clipped.size() >= 3 && doubledArea > 1.0e-12;
		}

		/// Turns `ring` to wind counterclockwise when it only ever turns one way, and says whether it does. Such a ring winds
		/// round no point the other way, so any number of them fill in one group what each fills on its own.
		bool windOneWay(geometry::Ring& ring) {
			int turning = 0;
			for (size_t i = 0; i < ring.size(); ++i) {
				const geometry::Vec2i64& corner = ring[(i + 1) % ring.size()];
				const int				 turn = geometry::cross(corner - ring[i], ring[(i + 2) % ring.size()] - corner).sign();
				if (turn * turning < 0) {
					return false;
				}
				turning = turn == 0 ? turning : turn;
			}
			if (turning < 0) {
				std::reverse(ring.begin(), ring.end());
			}
			return true;
		}

		/// The most steps unionOfFills may take on these snapped groups. Their edges meet at corners alone, so it tests every edge
		/// once against those sharing a cell of its grid (Arrangement.cpp, buildSegmentGrid), each found again in every cell they
		/// share: at most every edge, in every cell of its box. The rest takes a few steps for each two edges, and a box is given
		/// 4 cells or more here.
		double stepsToUnite(const std::vector<std::vector<geometry::Ring>>& groups) {
			geometry::Vec2i64 low{std::numeric_limits<int64_t>::max(), std::numeric_limits<int64_t>::max()};
			geometry::Vec2i64 high{std::numeric_limits<int64_t>::lowest(), std::numeric_limits<int64_t>::lowest()};
			double			  edges = 0.0;
			for (const std::vector<geometry::Ring>& group : groups) {
				for (const geometry::Ring& ring : group) {
					edges += static_cast<double>(ring.size());
					for (const geometry::Vec2i64& corner : ring) {
						low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
						high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
					}
				}
			}
			if (edges == 0.0) {
				return 0.0;
			}
			// The grid's cells are no smaller than this: about one an edge, and at most 4 sqrt(edges) along an axis.
			const auto	 width = static_cast<double>(high.x - low.x);
			const auto	 height = static_cast<double>(high.y - low.y);
			const double cell = std::max({1.0, std::sqrt(width * height / edges), std::max(width, height) / (4.0 * std::ceil(std::sqrt(edges)))});
			double		 cells = 0.0;
			for (const std::vector<geometry::Ring>& group : groups) {
				for (const geometry::Ring& ring : group) {
					for (size_t i = 0; i < ring.size(); ++i) {
						const geometry::Vec2i64 along = ring[(i + 1) % ring.size()] - ring[i];
						cells += (std::floor(static_cast<double>(std::abs(along.x)) / cell) + 2.0) * (std::floor(static_cast<double>(std::abs(along.y)) / cell) + 2.0);
					}
				}
			}
			return edges * cells;
		}

		/// Groups of rings in metres as a union takes them, in millimetres, as few as fill the same, and snap rounded, without
		/// which outlines that nearly coincide can keep it at it for minutes. The steps of the rounding and of the union
		/// (kMostUnionSteps) are taken from `stepsLeft`; nothing, and none left, when they are more than that.
		std::optional<std::vector<std::vector<geometry::Ring>>> groupsToUnite(const std::vector<std::vector<Ring2>>& groups, size_t& stepsLeft) {
			std::vector<std::vector<geometry::Ring>> converted;
			std::vector<geometry::Ring>				 oneWay;
			std::vector<cedar::VectorPath>			 outlines;
			size_t									 corners = 0;
			for (const std::vector<Ring2>& group : groups) {
				std::vector<geometry::Ring> rings;
				for (const Ring2& ring : group) {
					geometry::Ring& out = rings.emplace_back(toMillimetres(ring));
					out.erase(std::unique(out.begin(), out.end()), out.end());
					while (out.size() > 1 && out.front() == out.back()) {
						out.pop_back();
					}
					if (out.size() < 3) {
						rings.pop_back();
						continue;
					}
					corners += out.size();
					cedar::VectorPath& outline = outlines.emplace_back();
					for (const geometry::Vec2i64& point : out) {
						outline.vertices.emplace_back(static_cast<float>(point.x), static_cast<float>(point.y));
					}
				}
				if (rings.size() == 1 && windOneWay(rings.front())) {
					oneWay.push_back(std::move(rings.front()));
				} else if (!rings.empty()) {
					converted.push_back(std::move(rings));
				}
			}
			if (!oneWay.empty()) {
				converted.push_back(std::move(oneWay));
			}
			if (corners == 0) {
				return converted;
			}
			// At worst snap rounding tries every edge with every corner and crossing, and can put a corner in it at each.
			const size_t mostCells = stepsLeft / (kSnapSteps * corners);
			const size_t mostCrossings = mostCells - std::min(corners, mostCells);
			const size_t crossed = mostCells < corners ? 1 : crossings(outlines, mostCrossings);
			if (crossed > mostCrossings) {
				stepsLeft = 0;
				return std::nullopt;
			}
			stepsLeft -= kSnapSteps * corners * (corners + crossed);
			converted = geometry::snapRounded(std::move(converted));
			const double steps = stepsToUnite(converted);
			if (steps > static_cast<double>(stepsLeft)) {
				stepsLeft = 0;
				return std::nullopt;
			}
			stepsLeft -= static_cast<size_t>(steps);
			return converted;
		}

		/// The union of groups of rings in metres, each group filled by the nonzero rule; nothing when it takes more steps than
		/// are left. Every union of an item's outlines is made here.
		std::optional<std::vector<AreaPolygon>> unionInMeters(const std::vector<std::vector<Ring2>>& groups, size_t& stepsLeft) {
			const std::optional<std::vector<std::vector<geometry::Ring>>> converted = groupsToUnite(groups, stepsLeft);
			if (!converted.has_value()) {
				return std::nullopt;
			}
			std::vector<AreaPolygon> region;
			for (const geometry::RegionPolygon& polygon : geometry::unionOfFills(*converted)) {
				AreaPolygon& out = region.emplace_back();
				out.outer = toMeters(polygon.outer);
				for (const geometry::Ring& hole : polygon.holes) {
					out.holes.push_back(toMeters(hole));
				}
			}
			return region;
		}

		double ringArea(const Ring2& ring) {
			double doubled = 0.0;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2& from = ring[i];
				const glm::vec2& to = ring[(i + 1) % ring.size()];
				doubled += static_cast<double>(from.x) * to.y - static_cast<double>(to.x) * from.y;
			}
			return doubled * 0.5;
		}

		double regionArea(const std::vector<AreaPolygon>& region) {
			double area = 0.0;
			for (const AreaPolygon& polygon : region) {
				area += ringArea(polygon.outer);
				for (const Ring2& hole : polygon.holes) {
					area += ringArea(hole);
				}
			}
			return area;
		}

		/// What reservedRegion unites: the collider's rings, which are apart from each other, and the clearance's polygons, which
		/// are too, a group each.
		std::vector<std::vector<Ring2>> reservedGroups(const std::vector<CollisionShape>& colliders, const std::vector<AreaPolygon>& clearance) {
			std::vector<std::vector<Ring2>> groups(2);
			for (const CollisionShape& collider : colliders) {
				groups[0].push_back(collider.pointsMeters);
			}
			for (const AreaPolygon& polygon : clearance) {
				groups[1].push_back(polygon.outer);
				groups[1].insert(groups[1].end(), polygon.holes.begin(), polygon.holes.end());
			}
			return groups;
		}

		/// How many sides a regular polygon on a circle needs for its edges to lie within `tolerance` of it.
		int discSides(float radius, float tolerance) {
			const float ratio = std::clamp(1.0F - tolerance / radius, -1.0F, 1.0F);
			return std::max(8, static_cast<int>(std::ceil(kPi / std::acos(ratio))));
		}

		/// A regular polygon on a circle, its edges within `tolerance` of it.
		Ring2 disc(glm::vec2 center, float radius, float tolerance) {
			const int sides = discSides(radius, tolerance);
			Ring2	  ring;
			ring.reserve(static_cast<size_t>(sides));
			for (int i = 0; i < sides; ++i) {
				const float angle = 2.0F * kPi * static_cast<float>(i) / static_cast<float>(sides);
				ring.push_back(center + radius * glm::vec2{std::cos(angle), std::sin(angle)});
			}
			return ring;
		}

		float crossOf(glm::vec2 origin, glm::vec2 first, glm::vec2 second) {
			return (first.x - origin.x) * (second.y - origin.y) - (first.y - origin.y) * (second.x - origin.x);
		}

	} // namespace

	std::vector<glm::vec2> convexHull(std::vector<glm::vec2> points) {
		std::ranges::sort(points, beforeInHull);
		points.erase(std::unique(points.begin(), points.end()), points.end());
		std::vector<glm::vec2> hull(points.size() * 2);
		hull.resize(hullOfSorted(points, hull));
		return hull;
	}

	size_t hullOfSorted(std::span<const glm::vec2> points, std::span<glm::vec2> hull) {
		if (points.size() < 3) {
			std::ranges::copy(points, hull.begin());
			return points.size();
		}
		size_t count = 0;
		for (const glm::vec2& point : points) {
			while (count >= 2 && crossOf(hull[count - 2], hull[count - 1], point) <= 0.0F) {
				--count;
			}
			hull[count++] = point;
		}
		const size_t lower = count + 1;
		for (size_t i = points.size() - 1; i-- > 0;) {
			while (count >= lower && crossOf(hull[count - 2], hull[count - 1], points[i]) <= 0.0F) {
				--count;
			}
			hull[count++] = points[i];
		}
		return count - 1;
	}

	namespace {

		bool isConvex(const Ring2& ring) {
			for (size_t i = 0; i < ring.size(); ++i) {
				if (crossOf(ring[i], ring[(i + 1) % ring.size()], ring[(i + 2) % ring.size()]) < 0.0F) {
					return false;
				}
			}
			return true;
		}

		Ring2 minkowski(const Ring2& points, const Ring2& brush) {
			Ring2 sums;
			sums.reserve(points.size() * brush.size());
			for (const glm::vec2& point : points) {
				for (const glm::vec2& offset : brush) {
					sums.push_back(point + offset);
				}
			}
			return convexHull(std::move(sums));
		}

		/// The most points appendGrown gives, counted before it grows anything.
		size_t grownPoints(const std::vector<Ring2>& rings, float distance, float tolerance) {
			const size_t brush = distance > 0.0F ? static_cast<size_t>(discSides(distance, tolerance)) : 0;
			size_t		 points = 0;
			for (const Ring2& ring : rings) {
				points += ring.size();
				if (brush > 0) {
					points += isConvex(ring) ? brush : ring.size() * (brush + 2);
				}
			}
			return points;
		}

		/// Rings grown outward by `distance` (corners rounded to `tolerance`), as groups for unionInMeters: a convex
		/// ring is its hull with a disc, a concave one itself and one hull a side, the side swept by the disc.
		void appendGrown(const std::vector<Ring2>& rings, float distance, float tolerance, std::vector<std::vector<Ring2>>& groups) {
			if (distance <= 0.0F) {
				groups.push_back(rings);
				return;
			}
			const Ring2 brush = disc({0.0F, 0.0F}, distance, tolerance);
			for (const Ring2& ring : rings) {
				if (isConvex(ring)) {
					groups.push_back({minkowski(ring, brush)});
					continue;
				}
				groups.push_back({ring});
				for (size_t i = 0; i < ring.size(); ++i) {
					groups.push_back({minkowski({ring[i], ring[(i + 1) % ring.size()]}, brush)});
				}
			}
		}

	} // namespace

	std::pair<float, float> ySpanAt(const std::vector<glm::vec2>& ring, float x) {
		float low = std::numeric_limits<float>::max();
		float high = std::numeric_limits<float>::lowest();
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2& from = ring[i];
			const glm::vec2& to = ring[(i + 1) % ring.size()];
			if ((from.x - x) * (to.x - x) > 0.0F) {
				continue;
			}
			const bool	vertical = from.x == to.x;
			const float y = vertical ? std::min(from.y, to.y) : from.y + (to.y - from.y) * (x - from.x) / (to.x - from.x);
			const float other = vertical ? std::max(from.y, to.y) : y;
			low = std::min(low, y);
			high = std::max(high, other);
		}
		return {low, high};
	}

	namespace {

		// ─── Drawings ────────────────────────────────────────────────────────────────────────────────

		/// One place a drawing is drawn: what it covers and how the error names it. `target` receives the mapped
		/// drawing's index (unset for an area's drawing, which is read for its fills).
		struct DrawingUse {
			std::string				 file;
			glm::vec2				 coversMeters{0.0F};
			std::string				 what;
			std::optional<uint32_t>* target = nullptr;
			std::vector<std::vector<Ring2>>* fillGroups = nullptr; ///< an area drawing's filled shapes go here, a nonzero group each
			glm::vec2				 originMeters{0.0F}; ///< where an area drawing's top left lands in the item's frame
			bool					 failed = false;
			std::optional<uint32_t>	 part; ///< the part whose top or face it is
			std::optional<uint32_t>	 face; ///< for a face's drawing, which of its part's faces
			std::string				 partName;
			DrawingUseCheck::Kind	 kind = DrawingUseCheck::Kind::Face;
			size_t					 fills = 1; ///< how many times it is filled: once as it loads, and a top or face once a placement in each of rule 12's views showing it
		};


		/// A drawing's root viewBox, read before anything else of it, or why it has none a parts drawing may have.
		struct DrawingFrame {
			std::optional<std::array<float, 4>> viewBox;
			std::string							problem;
		};

		DrawingFrame frameOf(const std::string& bytes) {
			pugi::xml_document doc;
			if (std::optional<std::string> problem = parseSvg(std::as_bytes(std::span(bytes)), doc); problem.has_value()) {
				return {.viewBox = std::nullopt, .problem = std::move(*problem)};
			}
			const pugi::xml_node root = doc.document_element();
			// NanoSVG takes an <svg> at any depth as a new viewport with its own viewBox and size, which the root's
			// viewBox, its proportions (rule 7), and its scale (rule 13) would not cover.
			const pugi::xml_node nested = root.find_node([&](const pugi::xml_node& node) { return node != root && std::string_view(node.name()) == "svg"; });
			if (nested) {
				return {.viewBox = std::nullopt, .problem = "has an <svg> inside its root; a parts drawing is one viewport, so draw its shapes in a <g>"};
			}
			const std::optional<std::array<float, 4>> box = parseViewBox(root.attribute("viewBox").value());
			if (!box.has_value() || !((*box)[2] > 0.0F) || !((*box)[3] > 0.0F)) {
				return {.viewBox = std::nullopt, .problem = "has no viewBox with a width and height; its proportions are the viewBox's"};
			}
			return {.viewBox = box, .problem = {}};
		}

		/// The shape moved from viewBox units onto [0, size] metres: vertices scaled, stroke width by the mean
		/// scale, and the gradient's transform composed with the inverse, so each vertex keeps its colour. NanoSVG has
		/// already moved the viewBox's origin to 0, the vertices and the gradient alike.
		cedar::LoadedSVGShape mapped(cedar::LoadedSVGShape shape, glm::vec2 scale, glm::vec2 sizeMeters) {
			for (cedar::VectorPath& path : shape.paths) {
				for (cedar::Vec2& vertex : path.vertices) {
					vertex.x *= scale.x;
					vertex.y *= scale.y;
				}
			}
			shape.strokeWidth *= std::sqrt(scale.x * scale.y);
			float(&xform)[6] = shape.gradient.xform;
			xform[0] /= scale.x;
			xform[1] /= scale.x;
			xform[2] /= scale.y;
			xform[3] /= scale.y;
			shape.width = sizeMeters.x;
			shape.height = sizeMeters.y;
			return shape;
		}

		/// What a drawing shows, averaged: its shapes painted in order onto a 32 x 32 lattice of points over its size (a
		/// later shape over an earlier one, each by its alpha, as SVG paints them), then the painted points' colours
		/// averaged by their coverage. Opaque. Detail finer than a lattice cell may fall between the points.
		cedar::Color averageColorOf(const std::vector<ItemDrawingShape>& shapes, glm::vec2 size) {
			constexpr int					  kLattice = 32;
			std::array<glm::dvec4, kLattice * kLattice> painted{}; // premultiplied colour and coverage
			const glm::vec2					  cell = size / static_cast<float>(kLattice);
			for (const ItemDrawingShape& item : shapes) {
				cedar::TessellatedMesh mesh;
				cedar::appendShapeMesh(item.shape, mesh);
				for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
					const std::array<uint16_t, 3> corners = {mesh.indices[t], mesh.indices[t + 1], mesh.indices[t + 2]};
					const glm::vec2				  first = mesh.vertices[corners[0]];
					const glm::vec2				  second = mesh.vertices[corners[1]];
					const glm::vec2				  third = mesh.vertices[corners[2]];
					const float					  doubled = crossOf(first, second, third);
					if (doubled == 0.0F) {
						continue;
					}
					// A lattice point on an edge two triangles share is painted by one of them (the top-left rule): an edge
					// owns its points when, taken with the triangle wound positively, it runs down or exactly leftward. The
					// side is computed from the edge's ends in one fixed order, so the two triangles get exactly opposite
					// values and no point falls between them.
					const float sign = doubled > 0.0F ? 1.0F : -1.0F;
					const auto	covers = [sign](glm::vec2 from, glm::vec2 to, glm::vec2 point) {
						 const bool	 ordered = from.x < to.x || (from.x == to.x && from.y < to.y);
						 const float side = sign * (ordered ? crossOf(from, to, point) : -crossOf(to, from, point));
						 if (side != 0.0F) {
							 return side > 0.0F;
						 }
						 const glm::vec2 along = (to - from) * sign;
						 return along.y > 0.0F || (along.y == 0.0F && along.x < 0.0F);
					};
					const glm::vec2 low = glm::min(first, glm::min(second, third));
					const glm::vec2 high = glm::max(first, glm::max(second, third));
					// Clamped in double before the cast: a quotient past an int's range is no lattice point anyway.
					const auto lattice = [](double value) { return static_cast<int>(std::clamp(value, -1.0, static_cast<double>(kLattice))); };
					const int  fromColumn = std::max(0, lattice(std::ceil(static_cast<double>(low.x / cell.x - 0.5F))));
					const int  toColumn = std::min(kLattice - 1, lattice(std::floor(static_cast<double>(high.x / cell.x - 0.5F))));
					const int  fromRow = std::max(0, lattice(std::ceil(static_cast<double>(low.y / cell.y - 0.5F))));
					const int  toRow = std::min(kLattice - 1, lattice(std::floor(static_cast<double>(high.y / cell.y - 0.5F))));
					for (int row = fromRow; row <= toRow; ++row) {
						for (int column = fromColumn; column <= toColumn; ++column) {
							const glm::vec2 point{(static_cast<float>(column) + 0.5F) * cell.x, (static_cast<float>(row) + 0.5F) * cell.y};
							if (!covers(second, third, point) || !covers(third, first, point) || !covers(first, second, point)) {
								continue;
							}
							const float weightFirst = crossOf(point, second, third) / doubled;
							const float weightSecond = crossOf(first, point, third) / doubled;
							const float weightThird = 1.0F - weightFirst - weightSecond;
							glm::dvec4 color{0.0};
							for (size_t corner = 0; corner < 3; ++corner) {
								const cedar::Color& vertex = mesh.colors[corners[corner]];
								const double			 weight = corner == 0 ? weightFirst : corner == 1 ? weightSecond : weightThird;
								color += weight * glm::dvec4(vertex.r, vertex.g, vertex.b, vertex.a);
							}
							glm::dvec4& under = painted[static_cast<size_t>(row * kLattice + column)];
							under = under * (1.0 - color.a) + glm::dvec4(glm::dvec3(color) * color.a, color.a);
						}
					}
				}
			}
			glm::dvec4 total{0.0};
			for (const glm::dvec4& point : painted) {
				total += point;
			}
			if (total.a <= 0.0) {
				return {0.0F, 0.0F, 0.0F, 1.0F};
			}
			return {static_cast<float>(total.r / total.a), static_cast<float>(total.g / total.a), static_cast<float>(total.b / total.a), 1.0F};
		}

		float aspectDifference(glm::vec2 drawing, glm::vec2 covered) {
			return std::abs((drawing.x / drawing.y) / (covered.x / covered.y) - 1.0F);
		}

		bool sameAspect(glm::vec2 drawing, glm::vec2 covered, float tolerance) {
			return aspectDifference(drawing, covered) <= tolerance;
		}

		std::string describeSize(glm::vec2 size) {
			return formatted("%g x %g", static_cast<double>(size.x), static_cast<double>(size.y));
		}

		std::string describeAspect(glm::vec2 size) {
			return formatted("%g x %g (%.3f)", static_cast<double>(size.x), static_cast<double>(size.y), static_cast<double>(size.x / size.y));
		}

		class Resolver {
		  public:
			Resolver(const std::filesystem::path& newFolder, const std::string& newDefName, const PartsLoadConfig& newConfig, ValidationReport& newReport)
				: folder(newFolder),
				  defName(newDefName),
				  config(newConfig),
				  report(newReport) {}

			void error(const std::string& field, const std::string& message, const std::string& context = "", std::vector<std::string> parts = {}) {
				report.add(Severity::Error, defName, field, message, context, std::move(parts));
			}

			/// Counts an area shape's outline against kMostAreaPoints, before it is made: false, and one error an item, once
			/// they pass it, after which the item has no areas.
			bool takeAreaPoints(const std::string& field, const std::string& where, size_t points) {
				if (areasRefused) {
					return false;
				}
				areaPoints += points;
				if (areaPoints > kMostAreaPoints) {
					refuseAreas(
						field,
						formatted("the outlines of the item's area shapes come to more than %zu points, the most they may, at ", kMostAreaPoints) + where +
							"; use fewer or simpler shapes"
					);
				}
				return !areasRefused;
			}

			void refuseAreas(const std::string& field, const std::string& message) {
				error(field, message, folder.string());
				areasRefused = true;
			}

			[[nodiscard]] bool refusedAreas() const { return areasRefused; }

			/// Reads every used drawing once and maps it onto each size it covers.
			void loadDrawings(std::vector<DrawingUse>& uses, std::vector<ItemDrawing>& drawings, std::vector<DrawingUseCheck>& checks) {
				using Uses = std::vector<DrawingUse*>;
				std::map<std::string, Uses> byName;
				for (DrawingUse& use : uses) {
					byName[use.file].push_back(&use);
				}
				const auto checkOf = [](const DrawingUse& use) {
					return DrawingUseCheck{
						.file = use.file, .kind = use.kind, .covers = use.what, .part = use.part, .face = use.face, .coversMeters = use.coversMeters
					};
				};
				// Every part a file is drawn on: a problem with the file is each one's.
				const auto partsOf = [](const Uses& fileUses) {
					std::vector<std::string> parts;
					for (const DrawingUse* use : fileUses) {
						if (!use->partName.empty() && std::find(parts.begin(), parts.end(), use->partName) == parts.end()) {
							parts.push_back(use->partName);
						}
					}
					return parts;
				};
				const auto fail = [&](const Uses& fileUses, const std::string& message, const std::string& context) {
					error("drawing", message, context, partsOf(fileUses));
					for (DrawingUse* use : fileUses) {
						use->failed = true;
						checks.push_back(checkOf(*use));
					}
				};
				// One file can be written many ways (a.svg, ./a.svg, A.svg on Windows), and is read once for them all.
				std::map<std::filesystem::path, Uses> byFile;
				for (const auto& [name, nameUses] : byName) {
					const NamedFiles::Resolved named = namedFiles.resolve({.written = name, .folder = folder, .shared = {}});
					if (!named.problem.empty()) {
						fail(nameUses, "drawing " + inQuotes(name) + " " + named.problem + "; parts and their art belong to their item", nameUses.front()->what);
						continue;
					}
					std::error_code				missing;
					const std::filesystem::path onDisk = std::filesystem::canonical(named.path, missing);
					if (missing) {
						fail(nameUses, "drawing " + inQuotes(name) + " does not exist", named.path.string());
						continue;
					}
					Uses& fileUses = byFile[onDisk];
					fileUses.insert(fileUses.end(), nameUses.begin(), nameUses.end());
				}
				for (auto& [onDisk, fileUses] : byFile) {
					const std::string&				 file = fileUses.front()->file;
					const std::filesystem::path		 resolved = folder / file;
					const std::vector<std::string>	 fileParts = partsOf(fileUses);
					const std::optional<std::string> read = readSvgFile(resolved);
					if (!read.has_value()) {
						fail(fileUses, "drawing " + inQuotes(file) + " can't be opened", resolved.string());
						continue;
					}
					const std::string& bytes = *read;
					const DrawingFrame frame = frameOf(bytes);
					if (!frame.viewBox.has_value()) {
						fail(fileUses, "drawing " + inQuotes(file) + " " + frame.problem, resolved.string());
						continue;
					}
					const glm::vec2 viewBoxSize{(*frame.viewBox)[2], (*frame.viewBox)[3]};
					const auto		moreUses = [&](size_t others) {
						 return others == 0 ? std::string() : formatted(" (and %zu more use%s)", others, others == 1 ? "" : "s");
					};
					// Rule 13, the scale: a viewBox unit maps to a micrometre or more and to kLargestPartsLengthMeters or less on
					// every use. That bounds the flattening tolerance from below, curveToleranceMeters over the largest scale.
					std::vector<const DrawingUse*> outOfScale;
					for (const DrawingUse* use : fileUses) {
						const glm::vec2 scale = use->coversMeters / viewBoxSize;
						const auto		inRange = [](float metersPerUnit) {
							 return metersPerUnit >= kSmallestDrawingUnitMeters && metersPerUnit <= kLargestPartsLengthMeters;
						};
						if (!inRange(scale.x) || !inRange(scale.y)) {
							outOfScale.push_back(use);
						}
					}
					if (!outOfScale.empty()) {
						const DrawingUse* use = outOfScale.front();
						const glm::vec2	  scale = use->coversMeters / viewBoxSize;
						const std::string problem = formatted(
							"a viewBox unit maps to %g m by %g m; it must map to %g m to %g m",
							static_cast<double>(scale.x),
							static_cast<double>(scale.y),
							static_cast<double>(kSmallestDrawingUnitMeters),
							static_cast<double>(kLargestPartsLengthMeters)
						);
						error(
							"drawing",
							"drawing " + inQuotes(file) + " has a viewBox of " + describeSize(viewBoxSize) + " units on " + use->what + ", " +
								describeSize(use->coversMeters) + " m" + moreUses(outOfScale.size() - 1) + ": " + problem,
							resolved.string(),
							fileParts
						);
						for (DrawingUse* each : fileUses) {
							each->failed = true;
							DrawingUseCheck& check = checks.emplace_back(checkOf(*each));
							check.viewBoxSize = viewBoxSize;
							check.verdict = DrawingUseCheck::Verdict::TooLarge;
							check.limitProblem = problem;
						}
						continue;
					}
					// What every use allows, in viewBox units from its corner: points no further than the limit past what it
					// covers, and strokes no wider than the limit.
					float		 finestScale = 0.0F;
					size_t		 fills = 0;
					SvgLimits	 limits{
						.low = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()},
						.high = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()},
						.widestStroke = std::numeric_limits<float>::max(),
					};
					for (const DrawingUse* use : fileUses) {
						const glm::vec2 scale = use->coversMeters / viewBoxSize;
						fills += use->fills;
						finestScale = std::max({finestScale, scale.x, scale.y});
						for (int axis = 0; axis < 2; ++axis) {
							limits.low[axis] = std::max(limits.low[axis], -kLargestPartsLengthMeters / scale[axis]);
							limits.high[axis] = std::min(limits.high[axis], (use->coversMeters[axis] + kLargestPartsLengthMeters) / scale[axis]);
						}
						limits.widestStroke = std::min(limits.widestStroke, kLargestPartsLengthMeters / std::sqrt(scale.x * scale.y));
					}
					size_t fileSteps = 0;
					limits.mostSweepSteps = std::min(kMostSweepSteps, (kMostItemSweepSteps - sweepSteps) / fills);
					limits.sweepSteps = &fileSteps;
					// Rule 6: the engine's art check, what loadSVG would drop or draw as plain geometry.
					std::vector<cedar::svg::Problem> problems;
					cedar::svg::checkArt(file, bytes, problems);
					for (const cedar::svg::Problem& problem : problems) {
						error("drawing", "drawing " + problem.text(), resolved.string(), fileParts);
					}
					// A parts item draws no marks, so a mark group in its drawing would be drawn always.
					for (const std::string& kind : svgMarks(resolved).kinds) {
						report.add(
							Severity::Warning,
							defName,
							"drawing",
							"drawing " + inQuotes(file) + " has a mark-" + kind + " group, which a parts item draws always: remove it",
							resolved.string(),
							fileParts
						);
					}

					// An area drawing's fills are unioned by the nonzero rule, so an even-odd fill would read as another shape.
					const bool areaDrawing =
						std::any_of(fileUses.begin(), fileUses.end(), [](const DrawingUse* use) { return use->fillGroups != nullptr; });
					std::vector<std::string> issues;
					const auto				 checkElement = [&](const pugi::xml_node& node, const std::string& where, bool, std::optional<size_t>) {
						  if (areaDrawing && fillsEvenOdd(node)) {
							  issues.push_back(where + " fills by fill-rule evenodd; an area drawing fills by the nonzero rule, so wind a hole against its outline");
						  }
					};
					const LodSvg svg = readLodSvg(
						{.svg = std::as_bytes(std::span(bytes)),
						 .curveTolerance = config.view.curveToleranceMeters / finestScale,
						 .name = resolved.string(),
						 .onElement = checkElement,
						 .limits = limits},
						issues
					);
					const bool artSaysNothing = std::any_of(problems.begin(), problems.end(), [](const cedar::svg::Problem& problem) {
						return problem.message.starts_with("draws nothing");
					});
					for (const std::string& issue : issues) {
						// The art check reports a drawing that draws nothing already, and limits are reported below.
						if ((issue == "draws no shapes" && artSaysNothing) || (svg.pastLimits && &issue == &issues.back())) {
							continue;
						}
						error("drawing", "drawing " + inQuotes(file) + ": " + issue, resolved.string(), fileParts);
					}
					// One refused for its crossings was gone over once to count them, and never filled.
					const size_t left = kMostItemSweepSteps - sweepSteps;
					sweepSteps += fileSteps * (svg.pastLimits ? 1 : fills);
					if (svg.pastLimits) {
						const std::string problem = issues.back().substr(std::string_view("has ").size());
						error(
							"drawing",
							"drawing " + inQuotes(file) + " has " + problem + ", on " + fileUses.front()->what + moreUses(fileUses.size() - 1) +
								formatted(
									"; mapped, a drawing reaches at most %g m past what it covers, its strokes are at most %g m wide, "
									"each shape flattens into at most %zu points, it tessellates into at most %zu vertices, and the item's drawings "
									"take at most %zu steps to fill together: this one, filled %zu times, may take what the ones before it left, %zu",
									static_cast<double>(kLargestPartsLengthMeters),
									static_cast<double>(kLargestPartsLengthMeters),
									kMostShapePoints,
									kMostDrawingVertices,
									kMostItemSweepSteps,
									fills,
									left
								),
							resolved.string(),
							fileParts
						);
						for (DrawingUse* use : fileUses) {
							use->failed = true;
							DrawingUseCheck& check = checks.emplace_back(checkOf(*use));
							check.viewBoxSize = viewBoxSize;
							check.verdict = DrawingUseCheck::Verdict::TooLarge;
							check.limitProblem = problem;
						}
						continue;
					}

					// A shape that fills but has no subpath of three points cannot be filled (a line, or a stroke-only element left on
					// the default fill), and the mesh builder logs a tessellation failure for it each time the view is built.
					for (const LodSvgShape& loaded : svg.shapes) {
						const bool fillable = std::any_of(loaded.shape.paths.begin(), loaded.shape.paths.end(), [](const cedar::VectorPath& path) {
							return path.vertices.size() >= 3;
						});
						if (loaded.shape.hasFill && !fillable) {
							report.add(
								Severity::Warning,
								defName,
								"drawing",
								"drawing " + inQuotes(file) + " has " + svg.elements[loaded.element].where +
									" filled with fewer than three points, so its fill cannot be drawn (add fill=\"none\" to draw it as a stroke), on " +
									fileUses.front()->what + moreUses(fileUses.size() - 1),
								resolved.string(),
								fileParts
							);
						}
					}

					size_t filePoints = 0;
					size_t filledPoints = 0;
					for (const LodSvgShape& loaded : svg.shapes) {
						for (const cedar::VectorPath& path : loaded.shape.paths) {
							filePoints += path.vertices.size();
							filledPoints += loaded.shape.hasFill ? path.vertices.size() : 0;
						}
					}
					bool									  mappedPastReported = false;
					std::map<std::pair<long, long>, uint32_t> mappedBySize;
					bool						   proportionReported = false;
					std::vector<const DrawingUse*> gradientFailures;
					std::string					   gradientFailure;
					for (DrawingUse* use : fileUses) {
						DrawingUseCheck& check = checks.emplace_back(checkOf(*use));
						check.viewBoxSize = viewBoxSize;
						check.aspectDifference = aspectDifference(viewBoxSize, use->coversMeters);
						check.verdict = sameAspect(viewBoxSize, use->coversMeters, config.view.aspectToleranceRelative) ? DrawingUseCheck::Verdict::Matches
																												   : DrawingUseCheck::Verdict::Mismatch;
						if (check.verdict == DrawingUseCheck::Verdict::Mismatch) {
							use->failed = true;
							if (!proportionReported) {
								error(
									"drawing",
									"the viewBox of drawing " + inQuotes(file) + " is " + describeAspect(viewBoxSize) + ", but " + use->what + " is " +
										describeAspect(use->coversMeters) + "; their proportions must match",
									resolved.string(),
									fileParts
								);
								proportionReported = true;
							}
							continue;
						}
						const glm::vec2 scale = use->coversMeters / viewBoxSize;
						if (use->fillGroups != nullptr) {
							if (!takeAreaPoints("useAreas", use->what + ", drawing " + inQuotes(file), filledPoints)) {
								use->failed = true;
								check.verdict = DrawingUseCheck::Verdict::TooLarge;
								check.limitProblem = formatted("the item's area shapes come to more than %zu points", kMostAreaPoints);
								continue;
							}
							size_t filled = 0;
							for (const LodSvgShape& loaded : svg.shapes) {
								if (!loaded.shape.hasFill) {
									continue;
								}
								std::vector<Ring2>& group = use->fillGroups->emplace_back();
								for (const cedar::VectorPath& path : mapped(loaded.shape, scale, use->coversMeters).paths) {
									Ring2& ring = group.emplace_back();
									for (const cedar::Vec2& vertex : path.vertices) {
										ring.push_back(use->originMeters + glm::vec2{vertex.x, vertex.y});
									}
								}
								++filled;
							}
							if (filled == 0) {
								use->failed = true;
								check.verdict = DrawingUseCheck::Verdict::NoFill;
								error("useAreas", "area drawing " + inQuotes(file) + " has no filled shape", use->what);
							}
							continue;
						}
						// Sizes equal to a micrometre are one size: a round's faces differ in their last float bits.
						const auto key = std::make_pair(std::lround(use->coversMeters.x * 1.0e6F), std::lround(use->coversMeters.y * 1.0e6F));
						auto	   found = mappedBySize.find(key);
						if (found == mappedBySize.end()) {
							if (mappedPoints + filePoints > kMostMappedPoints) {
								use->failed = true;
								check.verdict = DrawingUseCheck::Verdict::TooLarge;
								check.limitProblem = formatted("the item's drawings come to more than %zu points, each counted once a size it covers", kMostMappedPoints);
								if (!mappedPastReported) {
									error(
										"drawing",
										"drawing " + inQuotes(file) + ", mapped onto " + use->what + formatted(", adds %zu points to the %zu", filePoints, mappedPoints) +
											formatted(
												" the item's drawings have already; together they may have at most %zu, a drawing counted once for each size it "
												"covers, so simplify them or draw fewer sizes",
												kMostMappedPoints
											),
										resolved.string(),
										fileParts
									);
									mappedPastReported = true;
								}
								continue;
							}
							mappedPoints += filePoints;
							ItemDrawing				   drawing{.file = file, .sizeMeters = use->coversMeters, .shapes = {}};
							std::optional<std::string> gradient;
							const double			   reach = static_cast<double>(std::max(use->coversMeters.x, use->coversMeters.y) + kLargestPartsLengthMeters);
							for (const LodSvgShape& loaded : svg.shapes) {
								drawing.shapes.push_back(
									{.shape = mapped(loaded.shape, scale, use->coversMeters),
									 .minPixelsPerMeter = svg.elements[loaded.element].minPixelsPerMeter}
								);
								gradient = gradientProblem(drawing.shapes.back().shape, reach, svg.elements[loaded.element].where);
								if (gradient.has_value()) {
									break;
								}
							}
							if (gradient.has_value()) {
								use->failed = true;
								check.verdict = DrawingUseCheck::Verdict::TooLarge;
								check.limitProblem = *gradient;
								if (gradientFailures.empty()) {
									gradientFailure = *gradient;
								}
								gradientFailures.push_back(use);
								continue;
							}
							drawing.averageColor = averageColorOf(drawing.shapes, drawing.sizeMeters);
							checkOverflow(drawing, use->what, use->partName);
							found = mappedBySize.emplace(key, static_cast<uint32_t>(drawings.size())).first;
							drawings.push_back(std::move(drawing));
						}
						*use->target = found->second;
					}
					if (!gradientFailures.empty()) {
						error(
							"drawing",
							"drawing " + inQuotes(file) + ", mapped onto " + gradientFailures.front()->what + moreUses(gradientFailures.size() - 1) + ", has " +
								gradientFailure,
							resolved.string(),
							fileParts
						);
					}
				}
			}

		  private:
			/// Rule 8: art past the viewBox by more than overflowMeters is lost to the face's clip; a warning.
			void checkOverflow(const ItemDrawing& drawing, const std::string& what, const std::string& partName) {
				const float limit = config.view.overflowMeters;
				for (const ItemDrawingShape& item : drawing.shapes) {
					const float halfStroke = item.shape.hasStroke ? item.shape.strokeWidth * 0.5F : 0.0F;
					for (const cedar::VectorPath& path : item.shape.paths) {
						for (const cedar::Vec2& vertex : path.vertices) {
							if (vertex.x - halfStroke < -limit || vertex.y - halfStroke < -limit ||
								vertex.x + halfStroke > drawing.sizeMeters.x + limit || vertex.y + halfStroke > drawing.sizeMeters.y + limit) {
								report.add(
									Severity::Warning,
									defName,
									"drawing",
									"drawing " + inQuotes(drawing.file) + " draws past its viewBox by more than " +
										formatted("%g", static_cast<double>(limit)) + " m on " + what + "; art past the edge is clipped away",
									(folder / drawing.file).string(),
									partName.empty() ? std::vector<std::string>{} : std::vector<std::string>{partName}
								);
								return;
							}
						}
					}
				}
			}

			const std::filesystem::path& folder;
			const std::string&			 defName;
			const PartsLoadConfig&		 config;
			NamedFiles					 namedFiles;
			ValidationReport&			 report;
			size_t						 mappedPoints = 0; ///< of every drawing kept, once a size
			size_t						 areaPoints = 0;
			size_t						 sweepSteps = 0; ///< of every drawing read, once a fill, or once in all for one refused
			bool						 areasRefused = false;
		};

		/// Whether a valid footprint is too thin for rule 9 to see: shrunk inward by half the overlap tolerance it
		/// would have no area, so nothing could ever overlap it.
		bool thinnerThanOverlapTolerance(const AuthoredFootprint& footprint) {
			if (footprint.shape == AuthoredFootprint::Shape::Rect) {
				return static_cast<double>(footprint.maxX - footprint.minX) < kOverlapToleranceMeters ||
					   static_cast<double>(footprint.maxY - footprint.minY) < kOverlapToleranceMeters;
			}
			const double inradius = static_cast<double>(footprint.radius) * std::cos(std::numbers::pi / static_cast<double>(footprint.sides));
			return inradius < kOverlapToleranceMeters * 0.5;
		}

		/// A footprint's first length past rule 13's limit, as its error words it.
		std::optional<std::string> footprintPastLimit(const AuthoredFootprint& footprint) {
			if (footprint.shape == AuthoredFootprint::Shape::Rect) {
				return firstPastLimit({{"minX", footprint.minX}, {"minY", footprint.minY}, {"maxX", footprint.maxX}, {"maxY", footprint.maxY}});
			}
			return firstPastLimit({{"x", footprint.x}, {"y", footprint.y}, {"radius", footprint.radius}});
		}

		/// An area shape's first length past rule 13's limit, as its error words it.
		std::optional<std::string> areaShapePastLimit(const AuthoredAreaShape& shape) {
			switch (shape.kind) {
				case AuthoredAreaShape::Kind::Around:
					return firstPastLimit({{"distanceMeters", shape.distanceMeters}});
				case AuthoredAreaShape::Kind::Margin:
					return firstPastLimit({{"marginMeters", shape.distanceMeters}});
				case AuthoredAreaShape::Kind::Circle:
					return firstPastLimit({{"x", shape.x}, {"y", shape.y}, {"radius", shape.radius}});
				case AuthoredAreaShape::Kind::Rect:
				case AuthoredAreaShape::Kind::Drawing:
					return firstPastLimit({{"minX", shape.minX}, {"minY", shape.minY}, {"maxX", shape.maxX}, {"maxY", shape.maxY}});
			}
			return std::nullopt;
		}

		/// A footprint's polygon in the part's frame, or empty when rule 3 refuses it.
		Ring2 footprintPolygon(const AuthoredFootprint& footprint) {
			if (footprint.shapeCount != 1) {
				return {};
			}
			if (footprint.shape == AuthoredFootprint::Shape::Rect) {
				if (!(footprint.maxX > footprint.minX && footprint.maxY > footprint.minY)) {
					return {};
				}
				return {{footprint.minX, footprint.minY}, {footprint.maxX, footprint.minY}, {footprint.maxX, footprint.maxY}, {footprint.minX, footprint.maxY}};
			}
			if (!(footprint.radius > 0.0F) || footprint.sides != std::floor(footprint.sides) || footprint.sides < 3.0F || footprint.sides > 32.0F) {
				return {};
			}
			const auto sides = static_cast<int32_t>(footprint.sides);
			Ring2	   ring;
			for (int32_t i = 0; i < sides; ++i) {
				const float angle = (static_cast<float>(i) + 0.5F) * 2.0F * kPi / static_cast<float>(sides);
				ring.push_back({footprint.x + footprint.radius * std::cos(angle), footprint.y + footprint.radius * std::sin(angle)});
			}
			return ring;
		}

		std::vector<std::string> cycleIn(const std::vector<std::vector<size_t>>& later, const std::vector<std::string>& names) {
			// Depth-first search for a back edge; the stack from its target is the cycle.
			std::vector<int>	state(later.size(), 0);
			std::vector<size_t> stack;
			std::vector<std::string> found;
			const auto visit = [&](auto&& self, size_t node) -> bool {
				state[node] = 1;
				stack.push_back(node);
				for (const size_t next : later[node]) {
					if (state[next] == 1) {
						for (auto member = std::find(stack.begin(), stack.end(), next); member != stack.end(); ++member) {
							found.push_back(names[*member]);
						}
						return true;
					}
					if (state[next] == 0 && self(self, next)) {
						return true;
					}
				}
				stack.pop_back();
				state[node] = 2;
				return false;
			};
			for (size_t node = 0; node < later.size() && found.empty(); ++node) {
				if (state[node] == 0) {
					visit(visit, node);
				}
			}
			std::sort(found.begin(), found.end());
			found.erase(std::unique(found.begin(), found.end()), found.end());
			return found;
		}

	} // namespace

	std::optional<cedar::Color> parseRgbHexColor(std::string_view text) {
		if (text.size() != 7 || text[0] != '#') {
			return std::nullopt;
		}
		std::array<float, 3> channels{};
		for (size_t i = 0; i < 3; ++i) {
			unsigned value = 0;
			for (const char digit : text.substr(1 + i * 2, 2)) {
				const int nibble = std::isdigit(static_cast<unsigned char>(digit)) != 0 ? digit - '0'
								   : (digit >= 'a' && digit <= 'f')				   ? digit - 'a' + 10
								   : (digit >= 'A' && digit <= 'F')				   ? digit - 'A' + 10
																				   : -1;
				if (nibble < 0) {
					return std::nullopt;
				}
				value = value * 16 + static_cast<unsigned>(nibble);
			}
			channels[i] = static_cast<float>(value) / 255.0F;
		}
		return cedar::Color{channels[0], channels[1], channels[2], 1.0F};
	}

	std::string formatRgbHexColor(const cedar::Color& color) {
		const auto channel = [](float value) { return static_cast<int>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F)); };
		return formatted("#%02X%02X%02X", channel(color.r), channel(color.g), channel(color.b));
	}

	std::vector<glm::vec2> turnedFootprint(const PartsAsset& asset, size_t placement, float itemTurnRadians) {
		std::vector<glm::vec2> ring;
		ring.reserve(asset.placedFootprints[placement].size());
		for (const glm::vec2& point : asset.placedFootprints[placement]) {
			ring.push_back(turnedPoint(point, itemTurnRadians));
		}
		return ring;
	}

	std::vector<AreaPolygon> reservedRegion(const AssetDefinition& def) {
		// Loading the def has checked that this many steps are enough.
		size_t steps = kMostUnionSteps;
		return unionInMeters(reservedGroups(def.partsColliders, def.parts != nullptr ? def.parts->clearance.polygons : std::vector<AreaPolygon>{}), steps).value();
	}

	std::vector<std::vector<size_t>> partsDrawnAfter(const PartsAsset& asset, const std::vector<std::vector<glm::vec2>>& screenFootprints) {
		const size_t					 count = screenFootprints.size();
		std::vector<std::vector<size_t>> later(count);
		const auto xRange = [](const Ring2& ring) {
			const auto [low, high] = std::minmax_element(ring.begin(), ring.end(), [](glm::vec2 left, glm::vec2 right) { return left.x < right.x; });
			return std::make_pair(low->x, high->x);
		};
		for (size_t i = 0; i < count; ++i) {
			for (size_t j = i + 1; j < count; ++j) {
				if (screenFootprints[i].empty() || screenFootprints[j].empty()) {
					continue;
				}
				const int8_t order = asset.planOrder[i * count + j];
				if (asset.overlapsInPlan(i, j)) {
					if (order > 0) {
						later[j].push_back(i);
					} else if (order < 0) {
						later[i].push_back(j);
					}
					continue;
				}
				const auto [firstLow, firstHigh] = xRange(screenFootprints[i]);
				const auto [secondLow, secondHigh] = xRange(screenFootprints[j]);
				const float low = std::max(firstLow, secondLow);
				const float high = std::min(firstHigh, secondHigh);
				if (high <= low) {
					continue;
				}
				// Disjoint and convex, so which is further south is the same on every shared vertical line.
				const auto [firstTop, firstBottom] = ySpanAt(screenFootprints[i], (low + high) * 0.5F);
				const auto [secondTop, secondBottom] = ySpanAt(screenFootprints[j], (low + high) * 0.5F);
				if (firstTop + firstBottom > secondTop + secondBottom) {
					later[j].push_back(i);
				} else {
					later[i].push_back(j);
				}
			}
		}
		return later;
	}

	std::vector<uint32_t> partsDrawOrder(const PartsAsset& asset, float itemTurnRadians) {
		const size_t					 count = asset.placements.size();
		std::vector<std::vector<glm::vec2>> screen(count);
		for (size_t i = 0; i < count; ++i) {
			screen[i] = turnedFootprint(asset, i, itemTurnRadians);
		}
		const std::vector<std::vector<size_t>> later = partsDrawnAfter(asset, screen);
		std::vector<uint32_t>				   waiting(count, 0);
		for (const std::vector<size_t>& after : later) {
			for (const size_t placement : after) {
				++waiting[placement];
			}
		}
		// Kahn's sort, the earliest placement first among those ready, so ties keep placement order.
		std::vector<uint32_t> order;
		std::vector<bool>	  done(count, false);
		order.reserve(count);
		while (order.size() < count) {
			size_t next = count;
			for (size_t i = 0; i < count; ++i) {
				if (!done[i] && waiting[i] == 0) {
					next = i;
					break;
				}
			}
			if (next == count) {
				// A cycle, which validation reports (rule 9): the rest in placement order.
				for (size_t i = 0; i < count; ++i) {
					if (!done[i]) {
						done[i] = true;
						order.push_back(static_cast<uint32_t>(i));
					}
				}
				break;
			}
			done[next] = true;
			order.push_back(static_cast<uint32_t>(next));
			for (const size_t placement : later[next]) {
				--waiting[placement];
			}
		}
		return order;
	}

	PartsAuthored readPartsXml(const pugi::xml_node& defNode, const std::string& defName, ValidationReport& report) {
		PartsAuthored authored;
		XmlReader	  reader(defName, report);

		for (const pugi::xml_node partNode : defNode.child("parts").children()) {
			if (partNode.type() != pugi::node_element) {
				continue;
			}
			if (std::string_view(partNode.name()) != "part") {
				reader.unknown(partNode, "<parts>");
				continue;
			}
			AuthoredPart part;
			part.name = partNode.attribute("name").as_string();
			part.outline = partNode.attribute("outline").as_string();
			const std::string where = "part " + inQuotes(part.name);
			for (const pugi::xml_node child : partNode.children()) {
				if (child.type() != pugi::node_element) {
					continue;
				}
				const std::string_view name = child.name();
				if (name == "footprint") {
					readFootprint(child, part.footprint, where, reader);
				} else if (name == "height") {
					part.hasHeight = true;
					part.bottom = reader.number(child, "bottom", where);
					part.top = reader.number(child, "top", where);
				} else if (name == "top") {
					part.topColor = child.attribute("color").as_string();
					part.topDrawing = child.attribute("drawing").as_string();
				} else if (name == "sides") {
					part.hasSides = true;
					part.sideColor = child.attribute("color").as_string();
					part.sidesDrawing = child.attribute("drawing").as_string();
					for (const pugi::xml_node face : child.children()) {
						if (face.type() != pugi::node_element) {
							continue;
						}
						if (std::string_view(face.name()) != "face") {
							reader.unknown(face, where);
							continue;
						}
						part.faces.push_back({.sides = words(face.attribute("side").as_string()), .drawing = face.attribute("drawing").as_string()});
					}
				} else {
					reader.unknown(child, where);
				}
			}
			authored.parts.push_back(std::move(part));
		}

		for (const pugi::xml_node place : defNode.child("placements").children()) {
			if (place.type() != pugi::node_element) {
				continue;
			}
			if (std::string_view(place.name()) != "place") {
				reader.unknown(place, "<placements>");
				continue;
			}
			authored.placements.push_back(
				{.part = place.attribute("part").as_string(),
				 .x = reader.number(place, "x", "<placements>", 0.0F),
				 .y = reader.number(place, "y", "<placements>", 0.0F),
				 .turnDegrees = reader.number(place, "turnDegrees", "<placements>", 0.0F)}
			);
		}

		if (const pugi::xml_node useAreas = defNode.child("useAreas")) {
			std::vector<AuthoredArea>& areas = authored.useAreas.emplace();
			AuthoredArea			   unnamed;
			readAreaShapes(useAreas, unnamed, "<useAreas>", reader);
			if (!unnamed.shapes.empty()) {
				areas.push_back(std::move(unnamed));
			}
			for (const pugi::xml_node areaNode : useAreas.children("area")) {
				AuthoredArea& area = areas.emplace_back();
				area.name = areaNode.attribute("name").as_string();
				if (area.name.empty()) {
					reader.error("<useAreas>", "an <area> needs a name");
				}
				readAreaShapes(areaNode, area, "use area " + inQuotes(area.name), reader);
			}
		}

		if (const pugi::xml_node clearance = defNode.child("clearance")) {
			AuthoredArea& area = authored.clearance.emplace();
			readAreaShapes(clearance, area, "<clearance>", reader);
			// A margin of 0 is no margin, not the collider itself.
			if (const float margin = reader.number(clearance, "marginMeters", "<clearance>", 0.0F); margin != 0.0F) {
				area.shapes.insert(area.shapes.begin(), {.kind = AuthoredAreaShape::Kind::Margin, .distanceMeters = margin});
			}
		}

		if (const pugi::xml_node usePose = defNode.child("usePose")) {
			AuthoredUsePose pose{.motion = usePose.attribute("motion").as_string()};
			bool			known = true;
			for (const pugi::xml_attribute attribute : usePose.attributes()) {
				const std::string_view name = attribute.name();
				if (name != "motion" && name != "x" && name != "y" && name != "facing" && name != "on" && name != "hands") {
					reader.error("<usePose>", "<usePose> " + std::string(name) + " is not read; it takes motion, x, y, facing, on, and hands");
					known = false;
				}
			}
			if (usePose.attribute("x") || usePose.attribute("y")) {
				pose.point = glm::vec2{reader.number(usePose, "x", "<usePose>", 0.0F), reader.number(usePose, "y", "<usePose>", 0.0F)};
			}
			if (usePose.attribute("facing")) {
				pose.facingDegrees = reader.number(usePose, "facing", "<usePose>", 0.0F);
			}
			pose.on = usePose.attribute("on").as_string();
			pose.hands = usePose.attribute("hands").as_string();
			for (const pugi::xml_node child : usePose.children()) {
				if (child.type() == pugi::node_element && std::string_view(child.name()) != "cover") {
					reader.error("<usePose>", "<usePose> holds <" + std::string(child.name()) + ">, which is not read; it holds <cover>");
					known = false;
				}
			}
			const auto covers = usePose.children("cover");
			if (std::distance(covers.begin(), covers.end()) > 1) {
				reader.error("<usePose>", "<usePose> holds more than one <cover>");
				known = false;
			}
			if (const pugi::xml_node cover = usePose.child("cover")) {
				for (const pugi::xml_node child : cover.children()) {
					if (child.type() == pugi::node_element) {
						reader.error("<usePose>", "<cover> holds <" + std::string(child.name()) + ">, which is not read; it holds nothing");
						known = false;
					}
				}
				AuthoredUseCover written;
				for (const pugi::xml_attribute attribute : cover.attributes()) {
					if (std::string_view(attribute.name()) == "script") {
						written.script = attribute.as_string();
					} else {
						written.params.emplace_back(attribute.name(), attribute.as_string());
					}
				}
				pose.cover = std::move(written);
			}
			if (pose.motion.empty()) {
				reader.error("<usePose>", "<usePose> needs motion, the clip a creature using the item plays");
			} else if (known) {
				authored.usePose = std::move(pose);
			}
		}

		authored.scriptPath = defNode.child_value("partsScript");
		return authored;
	}

	ResolvedParts resolveParts(
		const PartsAuthored& authored, const std::filesystem::path& folder, const std::string& defName, const PartsLoadConfig& config,
		ValidationReport& report
	) {
		ResolvedParts resolved;
		PartsAsset&	  asset = resolved.asset;
		Resolver	  resolver(folder, defName, config, report);
		const auto	  error = [&](const std::string& field, const std::string& message, const std::string& context = "", std::vector<std::string> parts = {}) {
			   resolver.error(field, message, context, std::move(parts));
		};
		std::vector<DrawingUse> uses;

		// Rule 16's counts, before anything is made of what they count: an item past one is refused whole.
		size_t areaShapes = authored.clearance.has_value() ? authored.clearance->shapes.size() : 0;
		if (authored.useAreas.has_value()) {
			for (const AuthoredArea& area : *authored.useAreas) {
				areaShapes += std::max<size_t>(area.shapes.size(), 1);
			}
		}
		struct Count {
			const char* field;
			const char* what;
			size_t		count;
			size_t		most;
		};
		for (const Count& counted : {
				 Count{"parts", "parts", authored.parts.size(), kMostPlacements},
				 Count{"placements", "placements", authored.placements.size(), kMostPlacements},
				 Count{"useAreas", "use area and clearance shapes", areaShapes, kMostAreaShapes},
			 }) {
			if (counted.count > counted.most) {
				error(
					counted.field,
					formatted("the item has %zu %s, past the %zu an item may have, so it is not loaded", counted.count, counted.what, counted.most),
					folder.string()
				);
				return resolved;
			}
		}

		// Parts: rules 2 (unique names), 3, 4 (heights, a flat part's sides), and 5.
		std::map<std::string, uint32_t>		  partIndex;
		std::vector<std::vector<std::string>> faceFiles; // per part, each face's drawing or empty for plain
		asset.parts.reserve(authored.parts.size());
		for (const AuthoredPart& written : authored.parts) {
			PartDefinition& part = asset.parts.emplace_back();
			part.name = written.name;
			part.authoredFootprint = written.footprint;
			const std::string where = "part " + inQuotes(written.name);
			const auto		  partError = [&](const std::string& field, const std::string& message, const std::string& context = "") {
				   error(field, message, context, written.name.empty() ? std::vector<std::string>{} : std::vector<std::string>{written.name});
			};
			if (written.name.empty()) {
				partError("parts", "a part has no name");
			} else if (!partIndex.emplace(written.name, static_cast<uint32_t>(asset.parts.size() - 1)).second) {
				partError("parts", "two parts are named " + inQuotes(written.name) + "; part names are unique");
			}

			if (written.footprint.shapeCount != 1) {
				partError("parts", where + " needs one footprint, a <rect> or a <round>", where);
			}
			const std::optional<std::string> pastLimit = footprintPastLimit(written.footprint);
			if (!pastLimit.has_value()) {
				part.footprint = footprintPolygon(written.footprint);
			}
			if (written.footprint.shapeCount == 1 && pastLimit.has_value()) {
				partError("parts", pastLimitMessage(where + "'s footprint", *pastLimit), where);
			} else if (written.footprint.shapeCount == 1 && part.footprint.empty()) {
				partError(
					"parts",
					written.footprint.shape == AuthoredFootprint::Shape::Rect ? where + "'s footprint rect needs max > min on both axes"
																			   : where + "'s footprint round needs a radius over 0 and a whole number of sides, 3 to 32",
					where
				);
			} else if (!part.footprint.empty() && thinnerThanOverlapTolerance(written.footprint)) {
				partError(
					"parts",
					where + formatted(
								"'s footprint is thinner than the overlap tolerance; a rect needs both sides at least %g m, a round an inradius of at least %g m",
								kOverlapToleranceMeters,
								kOverlapToleranceMeters * 0.5
							),
					where
				);
				part.footprint.clear();
			}

			// A part whose height fails is left out, as one whose footprint fails is: it isn't drawn, placed, or rested on.
			bool heightFailed = true;
			if (!written.hasHeight) {
				partError("parts", where + " needs a <height bottom top>", where);
			} else if (const std::optional<std::string> heightPastLimit = firstPastLimit({{"bottom", written.bottom}, {"top", written.top}});
					   heightPastLimit.has_value()) {
				partError("parts", pastLimitMessage(where + "'s height", *heightPastLimit), where);
			} else if (!(written.bottom >= 0.0F && written.bottom <= written.top)) {
				partError("parts", where + formatted(" has bottom %g m and top %g m; 0 <= bottom <= top", static_cast<double>(written.bottom), static_cast<double>(written.top)), where);
			} else if (written.top > written.bottom && written.top - written.bottom < kShortestPartMeters) {
				partError(
					"parts",
					where + formatted(
								" is %g m tall; a part with height is at least %g m tall (the collider's unit), so make it taller or flat (top equal to bottom)",
								static_cast<double>(written.top - written.bottom),
								static_cast<double>(kShortestPartMeters)
							),
					where
				);
			} else {
				part.bottomMeters = written.bottom;
				part.topMeters = written.top;
				heightFailed = false;
			}
			if (heightFailed) {
				part.footprint.clear();
			}
			const bool flat = part.flat();
			if (flat && written.hasSides && !heightFailed) {
				partError("parts", where + " is flat (top equals bottom), so it has no sides; drop its <sides>", where);
			}
			if (written.outline == "none") {
				part.outlined = false;
			} else if (!written.outline.empty()) {
				partError("parts", where + "'s outline " + inQuotes(written.outline) + " is not none; leave it out for the part outline", where);
			}

			if (!part.footprint.empty()) {
				part.boundsMin = part.boundsMax = part.footprint.front();
				for (const glm::vec2& point : part.footprint) {
					part.boundsMin = glm::min(part.boundsMin, point);
					part.boundsMax = glm::max(part.boundsMax, point);
				}
			}

			if (const std::optional<cedar::Color> color = parseRgbHexColor(written.topColor); color.has_value()) {
				part.topColor = *color;
			} else if (!written.topColor.empty()) {
				partError("parts", where + "'s top color " + inQuotes(written.topColor) + " is not #RRGGBB", where);
			} else if (written.topDrawing.empty()) {
				partError("parts", where + "'s <top> needs a color or a drawing", where);
			}
			if (!written.topDrawing.empty() && !part.footprint.empty()) {
				uses.push_back(
					{.file = written.topDrawing,
					 .coversMeters = part.boundsMax - part.boundsMin,
					 .what = "the top of " + where,
					 .target = &part.topDrawing,
					 .part = static_cast<uint32_t>(asset.parts.size() - 1),
					 .partName = written.name,
					 .kind = DrawingUseCheck::Kind::Top}
				);
			}

			// Faces: a drawing named by a <face>, else the <sides> drawing, else plain.
			const bool rect = written.footprint.shape == AuthoredFootprint::Shape::Rect;
			std::vector<std::string> faceDrawing(part.footprint.size(), flat ? std::string() : written.sidesDrawing);
			std::vector<bool>		 named(part.footprint.size(), false);
			for (const AuthoredFace& face : written.faces) {
				if (face.sides.empty()) {
					partError("parts", where + " has a <face> that names no side", where);
				}
				if (face.drawing.empty()) {
					partError("parts", where + " has a <face> with no drawing; a face without one takes the <sides> drawing or colour, so leave it out", where);
				}
				for (const std::string& side : face.sides) {
					const auto found = std::find(kRectFaceNames.begin(), kRectFaceNames.end(), side);
					if (!rect || found == kRectFaceNames.end()) {
						partError(
							"parts",
							where + " has no face " + inQuotes(side) +
								(rect ? "; a rect's faces are front, back, left, and right" : "; a round's faces have no names, they all take the <sides> drawing"),
							where
						);
						continue;
					}
					const size_t index = static_cast<size_t>(found - kRectFaceNames.begin());
					if (index >= named.size()) {
						continue;
					}
					if (named[index]) {
						partError("parts", where + " names face " + inQuotes(side) + " more than once", where);
					}
					named[index] = true;
					if (!face.drawing.empty()) {
						faceDrawing[index] = face.drawing;
					}
				}
			}
			if (!flat && !part.footprint.empty()) {
				const std::optional<cedar::Color> sideColor = parseRgbHexColor(written.sideColor);
				if (sideColor.has_value()) {
					part.sideColor = *sideColor;
				} else if (!written.sideColor.empty()) {
					partError("parts", where + "'s side color " + inQuotes(written.sideColor) + " is not #RRGGBB", where);
				} else if (std::any_of(faceDrawing.begin(), faceDrawing.end(), [](const std::string& file) { return file.empty(); })) {
					partError("parts", where + " has a plain face, so its <sides> needs a color", where);
				}
				part.faces.resize(part.footprint.size());
				for (size_t i = 0; i < part.footprint.size(); ++i) {
					PartFace& face = part.faces[i];
					face.start = part.footprint[i];
					face.end = part.footprint[(i + 1) % part.footprint.size()];
					const glm::vec2 direction = face.end - face.start;
					face.lengthMeters = std::hypot(direction.x, direction.y);
					face.normal = glm::vec2{direction.y, -direction.x} / face.lengthMeters;
				}
			}
			faceFiles.push_back(std::move(faceDrawing));
		}
		// Face drawings are queued once every part's faces exist, so the targets stay put.
		for (size_t partNumber = 0; partNumber < asset.parts.size(); ++partNumber) {
			PartDefinition& part = asset.parts[partNumber];
			const bool		rect = authored.parts[partNumber].footprint.shape == AuthoredFootprint::Shape::Rect;
			for (size_t i = 0; i < part.faces.size(); ++i) {
				const std::string& file = faceFiles[partNumber][i];
				if (file.empty()) {
					continue;
				}
				const std::string faceName = rect ? std::string("face ") + kRectFaceNames[i] : formatted("face %zu", i);
				uses.push_back(
					{.file = file,
					 .coversMeters = {part.faces[i].lengthMeters, part.topMeters - part.bottomMeters},
					 .what = faceName + " of part " + inQuotes(part.name),
					 .target = &part.faces[i].drawing,
					 .part = static_cast<uint32_t>(partNumber),
					 .face = static_cast<uint32_t>(i),
					 .partName = part.name}
				);
			}
		}

		// Placements: rule 2.
		std::vector<bool> placed(asset.parts.size(), false);
		for (const AuthoredPlacement& written : authored.placements) {
			const auto found = partIndex.find(written.part);
			if (found == partIndex.end()) {
				error("placements", "a <place> names part " + inQuotes(written.part) + ", which the item has none of");
				continue;
			}
			placed[found->second] = true;
			const std::string where = "a <place> of part " + inQuotes(written.part);
			if (const std::optional<std::string> pastLimit = firstPastLimit({{"x", written.x}, {"y", written.y}}); pastLimit.has_value()) {
				error("placements", pastLimitMessage(where, *pastLimit), "", {written.part});
				continue;
			}
			// Any finite turn is a turn: taken modulo 360 (exact) before it becomes radians, so 3e38 degrees doesn't
			// overflow to infinity on the way.
			if (!std::isfinite(written.turnDegrees)) {
				error("placements", where + formatted(" has turnDegrees %g; a turn is a finite number", static_cast<double>(written.turnDegrees)), "", {written.part});
				continue;
			}
			asset.placements.push_back(
				{.part = found->second, .offsetMeters = {written.x, written.y}, .turnRadians = std::fmod(written.turnDegrees, 360.0F) * kPi / 180.0F}
			);
		}
		if (authored.placements.empty()) {
			error("placements", "the item places no parts; it needs at least one <place>");
		}
		for (size_t partNumber = 0; partNumber < asset.parts.size(); ++partNumber) {
			if (!placed[partNumber] && !asset.parts[partNumber].name.empty()) {
				error("placements", "part " + inQuotes(asset.parts[partNumber].name) + " is placed nowhere", "", {asset.parts[partNumber].name});
			}
		}

		// Each placement's footprint in the item's frame, at turn 0.
		std::vector<Ring2>& placedFootprints = asset.placedFootprints;
		const size_t		count = asset.placements.size();
		size_t				corners = 0;
		for (const PartPlacement& placement : asset.placements) {
			Ring2& ring = placedFootprints.emplace_back();
			for (const glm::vec2& point : asset.parts[placement.part].footprint) {
				ring.push_back(turnedPoint(point, placement.turnRadians) + placement.offsetMeters);
			}
			corners += ring.size();
		}

		// Rule 12's turns hang on which faces have a drawing, so each that names one counts as having it here.
		for (const DrawingUse& use : uses) {
			if (use.target != nullptr) {
				*use.target = 0;
			}
		}
		const std::vector<uint32_t> turns = rule12Turns(asset, config.view);
		if (turns.size() * corners > kMostViewCorners) {
			error(
				"placements",
				formatted(
					"the item's %zu placements, %zu corners in all, are drawn at %zu turns to check their size: %zu corners, past the %zu an item may take, so it "
					"is not loaded; place fewer parts, draw fewer of their faces, or give its round parts fewer sides",
					count,
					corners,
					turns.size(),
					turns.size() * corners,
					kMostViewCorners
				),
				folder.string()
			);
			return {};
		}
		for (DrawingUse& use : uses) {
			if (use.target == nullptr) {
				continue;
			}
			use.target->reset();
			for (size_t placement = 0; placement < count; ++placement) {
				if (asset.placements[placement].part == use.part) {
					use.fills += use.face.has_value() ? turnsShowingArt(asset, placement, *use.face, turns, config.view) : turns.size();
				}
			}
		}

		const auto hasBody = [&](size_t placement) {
			return !placedFootprints[placement].empty() && !asset.parts[asset.placements[placement].part].flat();
		};

		// Rule 9, first half: parts that overlap in plan are separated in height.
		asset.planOverlap.assign(count * count, false);
		asset.planOrder.assign(count * count, 0);
		constexpr size_t					   kMostOverlapErrors = 10;
		std::set<std::pair<uint32_t, uint32_t>> clashing; // the parts, each pair once however often it is placed
		for (size_t i = 0; i < count; ++i) {
			for (size_t j = i + 1; j < count; ++j) {
				if (placedFootprints[i].empty() || placedFootprints[j].empty() || !overlapInPlan(placedFootprints[i], placedFootprints[j])) {
					continue;
				}
				asset.planOverlap[i * count + j] = asset.planOverlap[j * count + i] = true;
				const PartDefinition& first = asset.parts[asset.placements[i].part];
				const PartDefinition& second = asset.parts[asset.placements[j].part];
				const bool			  firstAbove = first.bottomMeters >= second.topMeters;
				const bool			  secondAbove = second.bottomMeters >= first.topMeters;
				if (!firstAbove && !secondAbove) {
					const bool isNew = clashing.insert(std::minmax(asset.placements[i].part, asset.placements[j].part)).second;
					if (isNew && clashing.size() <= kMostOverlapErrors) {
						error(
							"parts",
							"parts " + inQuotes(first.name) + " and " + inQuotes(second.name) + " overlap in plan and in height; one's bottom must be at or above the other's top",
							"",
							{first.name, second.name}
						);
					}
				} else if (firstAbove != secondAbove) {
					asset.planOrder[i * count + j] = static_cast<int8_t>(firstAbove ? 1 : -1);
					asset.planOrder[j * count + i] = static_cast<int8_t>(firstAbove ? -1 : 1);
				}
			}
		}

		if (clashing.size() > kMostOverlapErrors) {
			error("parts", formatted("%zu more pairs of parts overlap in plan and in height", clashing.size() - kMostOverlapErrors));
		}

		// Rule 9, second half: the order of section 6.6 has no cycle at any turn. It changes only where a vertex of
		// one placement and one of another share a screen x, so it is checked once between each two such turns.
		size_t orderTurns = 0;
		for (size_t i = 0; i < count; ++i) {
			for (size_t j = i + 1; j < count; ++j) {
				orderTurns += asset.overlapsInPlan(i, j) ? 0 : 2 * placedFootprints[i].size() * placedFootprints[j].size();
			}
		}
		const size_t orderSteps = count == 0 ? 0 : orderTurns * (count - 1) * corners;
		if (orderSteps > kMostOrderSteps) {
			error(
				"placements",
				formatted(
					"the item's %zu placements, %zu corners in all, have up to %zu turns where the order they draw in may change: %zu steps to check, past the "
					"%zu an item may take, so it is not loaded; place fewer parts, or give its round parts fewer sides",
					count,
					corners,
					orderTurns,
					orderSteps,
					kMostOrderSteps
				),
				folder.string()
			);
			return {};
		}
		if (count >= 3) {
			std::vector<float> turns;
			for (size_t i = 0; i < count; ++i) {
				for (size_t j = i + 1; j < count; ++j) {
					if (asset.overlapsInPlan(i, j)) {
						continue;
					}
					for (const glm::vec2& vertex : placedFootprints[i]) {
						for (const glm::vec2& otherVertex : placedFootprints[j]) {
							const glm::vec2 apart = vertex - otherVertex;
							if (apart.x == 0.0F && apart.y == 0.0F) {
								continue;
							}
							// x(t) = apart.x cos t - apart.y sin t vanishes at t = atan2(apart.x, apart.y), and half a turn on.
							float turn = std::atan2(apart.x, apart.y);
							for (int half = 0; half < 2; ++half, turn += kPi) {
								turns.push_back(std::fmod(turn + 4.0F * kPi, 2.0F * kPi));
							}
						}
					}
				}
			}
			std::sort(turns.begin(), turns.end());
			// Turns within 1e-6 radians are one: an interval that narrow holds no turn an item stands at, since a
			// placed turn is a whole number of 0.01 degree quanta (1.7e-4 radians).
			turns.erase(std::unique(turns.begin(), turns.end(), [](float earlier, float later) { return later - earlier < 1.0e-6F; }), turns.end());
			if (turns.empty()) {
				turns.push_back(0.0F);
			}
			std::vector<std::string> names;
			for (const PartPlacement& placement : asset.placements) {
				names.push_back(asset.parts[placement.part].name);
			}
			struct Run {
				float					 from = 0.0F;
				float					 to = 0.0F;
				std::vector<std::string> parts;
			};
			std::vector<Run> runs;
			for (size_t interval = 0; interval < turns.size(); ++interval) {
				const float from = turns[interval];
				const float to = interval + 1 < turns.size() ? turns[interval + 1] : turns.front() + 2.0F * kPi;
				const float middle = (from + to) * 0.5F;
				std::vector<Ring2> screen(count);
				for (size_t i = 0; i < count; ++i) {
					screen[i] = turnedFootprint(asset, i, middle);
				}
				const std::vector<std::vector<size_t>> later = partsDrawnAfter(asset, screen);
				std::vector<std::string> cycle = cycleIn(later, names);
				if (cycle.empty()) {
					continue;
				}
				if (!runs.empty() && runs.back().to == from && runs.back().parts == cycle) {
					runs.back().to = to;
				} else {
					runs.push_back({from, to, std::move(cycle)});
				}
			}
			for (const Run& run : runs) {
				std::string parts;
				for (const std::string& name : run.parts) {
					parts += (parts.empty() ? "" : ", ") + name;
				}
				const auto degrees = [](float radians) { return static_cast<double>(std::fmod(radians, 2.0F * kPi) * 180.0F / kPi); };
				error("parts", formatted("parts order cycles between %.1f and %.1f degrees: ", degrees(run.from), degrees(run.to)) + parts, "", run.parts);
			}
		}

		// The collider (section 11.1): the union of the footprints with height, holes filled.
		std::vector<Ring2> bodyFootprints;
		for (size_t i = 0; i < asset.placements.size(); ++i) {
			if (hasBody(i)) {
				bodyFootprints.push_back(placedFootprints[i]);
				asset.bodyTopMeters = std::max(asset.bodyTopMeters, asset.parts[asset.placements[i].part].topMeters);
			}
		}
		// Rule 16: one count of steps for every union the item takes.
		size_t	   unionSteps = kMostUnionSteps;
		const auto tooManyOutlines = [&]() -> ResolvedParts {
			error(
				"placements",
				formatted(
					"the outlines of the item's %zu placements have too many corners, or cross too often, to unite for its collider and for each raised flat part "
					"with the parts below it: that takes more than %zu steps, the most an item's outlines may, so it is not loaded; place fewer parts, or give its "
					"round parts fewer sides",
					count,
					kMostUnionSteps
				),
				folder.string()
			);
			return {};
		};
		std::vector<Ring2> colliderRings;
		if (!bodyFootprints.empty()) {
			const std::optional<std::vector<AreaPolygon>> united = unionInMeters({bodyFootprints}, unionSteps);
			if (!united.has_value()) {
				return tooManyOutlines();
			}
			const std::vector<AreaPolygon>& body = *united;
			// Each outline in doubled millimetres, so the middle of an edge is a lattice point.
			std::vector<geometry::Ring> doubledOutlines;
			for (const AreaPolygon& polygon : body) {
				geometry::Ring& doubled = doubledOutlines.emplace_back(toMillimetres(polygon.outer));
				for (geometry::Vec2i64& point : doubled) {
					point = point * 2;
				}
			}
			for (size_t index = 0; index < body.size(); ++index) {
				const AreaPolygon& polygon = body[index];
				// A hole is filled, so an island inside another polygon's hole is inside its filled outline: no ring.
				// The probe is the middle of the island's first edge, strictly inside the other outline: a vertex
				// could be a pinch, which lies on the other outline's boundary.
				const geometry::Ring&	outline = doubledOutlines[index];
				const geometry::Vec2i64 probe{(outline[0].x + outline[1].x) / 2, (outline[0].y + outline[1].y) / 2};
				bool					island = false;
				for (size_t other = 0; other < body.size() && !island; ++other) {
					island = other != index && geometry::pointInPolygon(probe, doubledOutlines[other]) == geometry::PointInPolygon::Inside;
				}
				if (island) {
					continue;
				}
				colliderRings.push_back(polygon.outer);
				CollisionShape shape;
				shape.type = CollisionShapeType::Polygon;
				shape.pointsMeters = polygon.outer;
				resolved.colliders.push_back(std::move(shape));
			}
		}

		// Rule 4: a raised flat part rests, at every placement, on the footprints of parts with height below it.
		for (size_t i = 0; i < count; ++i) {
			const PartDefinition& part = asset.parts[asset.placements[i].part];
			if (!part.flat() || part.bottomMeters <= 0.0F || placedFootprints[i].empty()) {
				continue;
			}
			std::vector<Ring2> supports;
			for (size_t j = 0; j < count; ++j) {
				if (hasBody(j) && asset.parts[asset.placements[j].part].topMeters <= part.bottomMeters) {
					supports.push_back(placedFootprints[j]);
				}
			}
			const std::optional<std::vector<AreaPolygon>> supported = unionInMeters({supports}, unionSteps);
			supports.push_back(placedFootprints[i]);
			const std::optional<std::vector<AreaPolygon>> withPart = unionInMeters({supports}, unionSteps);
			if (!withPart.has_value()) {
				return tooManyOutlines();
			}
			if (regionArea(*withPart) - regionArea(*supported) > 1.0e-6) {
				error("parts", "part " + inQuotes(part.name) + formatted(" is flat and raised %g m, but rests on nothing there: ", static_cast<double>(part.bottomMeters)) +
								   "it must lie within the footprints of parts with height whose top is at or below its bottom", "", {part.name});
			}
		}

		// Areas (section 4.2), every shape as nonzero groups of rings in the item's frame.
		std::vector<Ring2> aroundBase = colliderRings;
		if (aroundBase.empty()) {
			const std::optional<std::vector<AreaPolygon>> united = unionInMeters({placedFootprints}, unionSteps);
			if (!united.has_value()) {
				return tooManyOutlines();
			}
			for (const AreaPolygon& polygon : *united) {
				aroundBase.push_back(polygon.outer);
			}
		}
		struct PendingArea {
			std::string						name;
			std::string						field;
			std::vector<std::vector<Ring2>> groups;
			std::vector<AuthoredAreaShape>  shapes;
			bool							defaulted = false;
		};
		const auto shapesOf = [&](const AuthoredArea& area, const std::string& field, const std::string& where) {
			PendingArea pending{.name = area.name, .field = field, .groups = {}, .shapes = area.shapes};
			for (const AuthoredAreaShape& shape : area.shapes) {
				if (const std::optional<std::string> pastLimit = areaShapePastLimit(shape); pastLimit.has_value()) {
					error(field, pastLimitMessage(where, *pastLimit));
					continue;
				}
				switch (shape.kind) {
					case AuthoredAreaShape::Kind::Around:
					case AuthoredAreaShape::Kind::Margin:
						if (shape.distanceMeters < 0.0F) {
							error(field, where + formatted(" grows the collider by %g m; the distance can't be negative", static_cast<double>(shape.distanceMeters)));
						} else if (resolver.takeAreaPoints(field, where, grownPoints(aroundBase, shape.distanceMeters, config.view.curveToleranceMeters))) {
							appendGrown(aroundBase, shape.distanceMeters, config.view.curveToleranceMeters, pending.groups);
						}
						break;
					case AuthoredAreaShape::Kind::Circle:
						if (!(shape.radius > 0.0F)) {
							error(field, where + " has a circle with no radius; it needs a radius over 0");
						} else if (resolver.takeAreaPoints(field, where, static_cast<size_t>(discSides(shape.radius, config.view.curveToleranceMeters)))) {
							pending.groups.push_back({disc({shape.x, shape.y}, shape.radius, config.view.curveToleranceMeters)});
						}
						break;
					case AuthoredAreaShape::Kind::Rect:
					case AuthoredAreaShape::Kind::Drawing:
						if (!(shape.maxX > shape.minX && shape.maxY > shape.minY)) {
							error(field, where + " has a " + (shape.kind == AuthoredAreaShape::Kind::Rect ? "rect" : "drawing") + " whose max isn't above its min on both axes");
						} else if (shape.kind == AuthoredAreaShape::Kind::Rect && resolver.takeAreaPoints(field, where, 4)) {
							pending.groups.push_back({{{shape.minX, shape.minY}, {shape.maxX, shape.minY}, {shape.maxX, shape.maxY}, {shape.minX, shape.maxY}}});
						}
						break;
				}
			}
			return pending;
		};

		std::vector<PendingArea> pendingUse;
		if (authored.useAreas.has_value()) {
			// One or more areas: named ones, each name once, or a single unnamed one. A script's are checked alike.
			const std::vector<AuthoredArea>& areas = *authored.useAreas;
			if (areas.empty()) {
				error("useAreas", "<useAreas> holds no area; it holds one or more, or leave it out for the default");
			}
			const bool anyUnnamed = std::any_of(areas.begin(), areas.end(), [](const AuthoredArea& area) { return area.name.empty(); });
			if (anyUnnamed && areas.size() > 1) {
				error("useAreas", "<useAreas> holds either named <area>s or the shapes of one unnamed area, not both");
			}
			std::set<std::string> names;
			for (const AuthoredArea& area : areas) {
				if (!area.name.empty() && !names.insert(area.name).second) {
					error("useAreas", "two use areas are named " + inQuotes(area.name) + "; area names are unique");
				}
				if (area.shapes.empty()) {
					error("useAreas", (area.name.empty() ? std::string("the use area") : "use area " + inQuotes(area.name)) + " has no shapes");
				}
			}
			for (const AuthoredArea& area : areas) {
				pendingUse.push_back(shapesOf(area, "useAreas", area.name.empty() ? std::string("the use area") : "use area " + inQuotes(area.name)));
			}
		} else if (!authored.drawnOnly) {
			AuthoredArea defaultArea;
			defaultArea.shapes.push_back({.kind = AuthoredAreaShape::Kind::Around, .distanceMeters = config.defaultUseDistanceMeters});
			pendingUse.push_back(shapesOf(defaultArea, "useAreas", "the default use area"));
			pendingUse.back().defaulted = true;
		}
		std::optional<PendingArea> pendingClearance;
		if (authored.clearance.has_value()) {
			pendingClearance = shapesOf(*authored.clearance, "clearance", "the clearance");
		}

		// Area drawings, read with the parts' drawings so a file used twice is read once.
		const auto queueAreaDrawings = [&](const AuthoredArea& area, PendingArea& pending, const std::string& where) {
			for (const AuthoredAreaShape& shape : area.shapes) {
				if (shape.kind == AuthoredAreaShape::Kind::Drawing && !shape.file.empty() && shape.maxX > shape.minX && shape.maxY > shape.minY &&
					!areaShapePastLimit(shape).has_value()) {
					uses.push_back(
						{.file = shape.file,
						 .coversMeters = {shape.maxX - shape.minX, shape.maxY - shape.minY},
						 .what = "the drawing rectangle of " + where,
						 .fillGroups = &pending.groups,
						 .originMeters = {shape.minX, shape.minY},
						 .kind = DrawingUseCheck::Kind::Area}
					);
				}
			}
		};
		if (authored.useAreas.has_value()) {
			for (size_t i = 0; i < authored.useAreas->size(); ++i) {
				const AuthoredArea& area = (*authored.useAreas)[i];
				queueAreaDrawings(area, pendingUse[i], area.name.empty() ? std::string("the use area") : "use area " + inQuotes(area.name));
			}
		}
		if (pendingClearance.has_value()) {
			queueAreaDrawings(*authored.clearance, *pendingClearance, "the clearance");
		}

		resolver.loadDrawings(uses, asset.drawings, asset.drawingChecks);

		// Past a cap on its areas' outlines, an item has none.
		const auto dropAreas = [&] {
			pendingUse.clear();
			pendingClearance.reset();
			asset.useAreas.clear();
			asset.clearance = {};
		};
		if (resolver.refusedAreas()) {
			dropAreas();
		}
		const auto tooManyAreaOutlines = [&](const std::string& field, const std::string& where) {
			resolver.refuseAreas(
				field,
				where + formatted(
							" has too many corners, or crosses itself or the collider too often, to unite: with the item's other outlines that takes more than %zu "
							"steps, the most they may; use fewer or simpler shapes",
							kMostUnionSteps
						)
			);
			dropAreas();
		};

		size_t edges = 0;
		for (PendingArea& pending : pendingUse) {
			const std::string						where = pending.name.empty() ? std::string("the use area") : "use area " + inQuotes(pending.name);
			std::optional<std::vector<AreaPolygon>> united = unionInMeters(pending.groups, unionSteps);
			if (!united.has_value()) {
				tooManyAreaOutlines("useAreas", where);
				break;
			}
			ItemArea area{.name = pending.name, .polygons = std::move(*united), .shapes = pending.shapes, .defaulted = pending.defaulted};
			edges += sweptEdges(area.polygons, colliderRings);
			if (edges > kMostSweptEdges) {
				resolver.refuseAreas(
					"useAreas",
					where + formatted(
								" brings the edges of the item's use areas, each with the item's collider, to %zu, past the %zu they may have; make their outlines simpler",
								edges,
								kMostSweptEdges
							)
				);
				dropAreas();
				break;
			}
			// Rule 11: one colonist fits, on open ground beside nothing but the item itself.
			if (standingRegion(area.polygons, colliderRings, nullptr, GroundReading::Explored, kLargestColonistRadiusMeters, 0.0F).empty()) {
				error(
					"useAreas",
					where + formatted(" has no room: no disc of %g m radius fits in it clear of the item's collider, so no colonist could ever use the item from it", static_cast<double>(kLargestColonistRadiusMeters))
				);
			}
			asset.useAreas.push_back(std::move(area));
		}
		if (pendingClearance.has_value()) {
			std::optional<std::vector<AreaPolygon>> united = unionInMeters(pendingClearance->groups, unionSteps);
			// Placing the item unites its clearance with its collider (reservedRegion), so what that takes is counted here.
			if (!united.has_value() || !groupsToUnite(reservedGroups(resolved.colliders, *united), unionSteps).has_value()) {
				tooManyAreaOutlines("clearance", "the clearance");
			} else {
				asset.clearance = {.name = {}, .polygons = std::move(*united), .shapes = pendingClearance->shapes};
			}
		}
		if (authored.usePose.has_value()) {
			// A part named by `on` or `hands`, placed exactly once: its placement's number.
			bool	   found = true;
			const auto placedOnce = [&](const std::string& name, const char* attribute) -> std::optional<size_t> {
				std::optional<size_t> placement;
				size_t				  count = 0;
				for (size_t i = 0; i < asset.placements.size(); ++i) {
					if (asset.parts[asset.placements[i].part].name == name) {
						placement = i;
						++count;
					}
				}
				if (count != 1) {
					error(
						"usePose",
						std::string("<usePose> ") + attribute + "=" + inQuotes(name) + " names a part the item places " +
							(count == 0 ? "nowhere" : "more than once") + "; it names a part placed exactly once"
					);
					found = false;
					return std::nullopt;
				}
				return placement;
			};
			const AuthoredUsePose& written = *authored.usePose;
			UsePose				   pose{.motion = written.motion, .point = written.point};
			if (written.facingDegrees.has_value()) {
				pose.facingRadians = glm::radians(*written.facingDegrees);
			}
			std::optional<size_t> restPlacement;
			if (!written.on.empty()) {
				restPlacement = placedOnce(written.on, "on");
				if (restPlacement.has_value()) {
					pose.restTopMeters = asset.parts[asset.placements[*restPlacement].part].topMeters;
				}
			}
			if (!written.hands.empty()) {
				if (const std::optional<size_t> placement = placedOnce(written.hands, "hands")) {
					pose.hands = UsePose::HandSurface{
						.topMeters = asset.parts[asset.placements[*placement].part].topMeters, .outline = asset.placedFootprints[*placement]
					};
				}
			}
			if (written.cover.has_value()) {
				if (written.on.empty() || !written.point.has_value() || !written.facingDegrees.has_value()) {
					error("usePose", "<cover> lies over a creature on a part, so its <usePose> needs on, x and y, and facing");
					found = false;
				} else if (written.cover->script.empty()) {
					error("usePose", "<cover> needs script, the Lua script that spreads it");
					found = false;
				} else if (restPlacement.has_value()) {
					UseCover cover{.scriptPath = written.cover->script, .outline = convexHull(asset.placedFootprints[*restPlacement])};
					for (const auto& [name, value] : written.cover->params) {
						cover.params.setString(name.c_str(), value);
					}
					// From the item's frame to the lying creature's own, before its turn.
					const float cosine = std::cos(-*pose.facingRadians);
					const float sine = std::sin(-*pose.facingRadians);
					for (glm::vec2& point : cover.outline) {
						const glm::vec2 fromHead = point - *written.point;
						point = {fromHead.x * cosine - fromHead.y * sine, fromHead.x * sine + fromHead.y * cosine};
					}
					pose.cover = std::move(cover);
				}
			}
			if (found) {
				resolved.usePose = std::move(pose);
			}
		}
		return resolved;
	}

} // namespace assets
