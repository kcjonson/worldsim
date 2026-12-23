#include "assets/figure/GarmentCut.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetValidator.h"
#include "assets/ConvexFill.h"
#include "assets/LodSvg.h"
#include "assets/figure/GarmentSlots.h"

#include <cedar/vector/ArtBuild.h>
#include <cedar/vector/SVGLoader.h>

#include <glm/geometric.hpp>
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace assets {

	namespace {

		// A cell a hem crosses has no gap in it when a shape covers this share of what is above the hem.
		constexpr float kClosedShare = 0.99F;
		// A point on a drawn edge takes up to this many times the vertices of a piece's corner.
		constexpr size_t kEdgeCorners = 4;
		using Ring = std::vector<glm::vec2>;

		// What a drawing may hold: this far past its template, this many points, and a stroke this wide.
		constexpr float		  kPastTemplate = 10.0F;
		constexpr std::size_t kMostPoints = 4000;
		constexpr float		  kWidestStroke = 40.0F;
		constexpr float		  kOpaque = 0.999F;
		// A shape over this share of its template is big: it is outlined, and the rest are marks on it.
		constexpr float kBigShare = 0.12F;
		// On the head, where a headband is a garment with nothing bigger.
		constexpr float kBigHeadShare = 0.05F;
		// A cell is full when one shape covers all but this share of it.
		constexpr float kFullShort = 0.001F;
		// Square template units: a piece this small is dropped.
		constexpr float kLeastArea = 1.0e-4F;
		// Template units: two corners nearer than this are one.
		constexpr float kSameCorner = 1.0e-3F;
		// The sine of the turn past which a corner is a dent, or is no corner.
		constexpr float kStraight = 1.0e-3F;
		constexpr int	kHeadEdgeSides = 64;
		// Template units: whether a shape's edge is the cloth's is looked at this far past it, this often along it, and
		// the cell it is in this far inside it.
		constexpr float kPastEdge = 0.25F;
		constexpr float kEdgeStep = 8.0F;
		constexpr float kInsideEdge = 0.01F;
		// Whether cloth runs from seam to seam is looked at in this many places.
		constexpr int kCrossingSteps = 16;


		bool sameCorner(glm::vec2 first, glm::vec2 second) {
			return std::abs(first.x - second.x) < kSameCorner && std::abs(first.y - second.y) < kSameCorner;
		}

		template <typename Inside>
		Ring kept(const Ring& ring, const Inside& inside) {
			Ring out;
			keptPart(std::span<const glm::vec2>(ring), std::identity{}, inside, out);
			return out;
		}

		Ring keptInBox(Ring ring, glm::vec2 low, glm::vec2 high) {
			ring = kept(ring, [&](glm::vec2 point) { return point.x - low.x; });
			ring = kept(ring, [&](glm::vec2 point) { return high.x - point.x; });
			ring = kept(ring, [&](glm::vec2 point) { return point.y - low.y; });
			return kept(ring, [&](glm::vec2 point) { return high.y - point.y; });
		}

		/// The head's drawing ends at its circle.
		Ring keptOnHead(Ring ring) {
			const glm::vec2 middle = slotSize(GarmentSlot::Head) / 2.0F;
			if (std::ranges::all_of(ring, [&](glm::vec2 point) { return glm::distance(point, middle) < middle.x * 0.99F; })) {
				return ring;
			}
			for (int side = 0; side < kHeadEdgeSides && ring.size() >= 3; ++side) {
				const float		angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(side) / static_cast<float>(kHeadEdgeSides);
				const glm::vec2 outward{std::cos(angle), std::sin(angle)};
				ring = kept(ring, [&](glm::vec2 point) { return middle.x - glm::dot(point - middle, outward); });
			}
			return ring;
		}

		/// What of a drawing's triangles is on its template, as triangles that go on sharing their edges.
		std::vector<glm::vec2> insideTemplate(std::span<const glm::vec2> triangles, glm::vec2 size) {
			std::vector<glm::vec2> out;
			for (size_t corner = 0; corner + 2 < triangles.size(); corner += 3) {
				const Ring ring = keptInBox({triangles[corner], triangles[corner + 1], triangles[corner + 2]}, glm::vec2{0.0F}, size);
				for (size_t last = 2; last < ring.size(); ++last) {
					out.insert(out.end(), {ring[0], ring[last - 1], ring[last]});
				}
			}
			return out;
		}

		/// How sharply a ring turns at a corner: the sine of the angle, positive for a convex one.
		float turnAt(const Ring& ring, size_t corner) {
			const glm::vec2 before = ring[corner] - ring[(corner + ring.size() - 1) % ring.size()];
			const glm::vec2 after = ring[(corner + 1) % ring.size()] - ring[corner];
			const float		lengths = glm::length(before) * glm::length(after);
			return lengths > 0.0F ? (before.x * after.y - before.y * after.x) / lengths : 0.0F;
		}

		/// Two rings that share an edge as one, when that is convex.
		std::optional<Ring> joined(const Ring& first, const Ring& second) {
			for (size_t i = 0; i < first.size(); ++i) {
				const glm::vec2 from = first[i];
				const glm::vec2 to = first[(i + 1) % first.size()];
				for (size_t j = 0; j < second.size(); ++j) {
					if (!sameCorner(second[j], to) || !sameCorner(second[(j + 1) % second.size()], from)) {
						continue;
					}
					Ring out;
					for (size_t step = 1; step <= first.size(); ++step) {
						out.push_back(first[(i + step) % first.size()]);
					}
					for (size_t step = 2; step < second.size(); ++step) {
						out.push_back(second[(j + step) % second.size()]);
					}
					for (size_t corner = 0; corner < out.size(); ++corner) {
						if (turnAt(out, corner) < -kStraight) {
							return std::nullopt;
						}
					}
					return out;
				}
			}
			return std::nullopt;
		}

		/// One shape's rings in one cell, joined while they stay convex, without the corners that turn nowhere.
		void join(std::vector<Ring>& rings, glm::vec2 low, glm::vec2 high) {
			for (size_t first = 0; first < rings.size(); ++first) {
				for (size_t second = first + 1; second < rings.size();) {
					std::optional<Ring> both = joined(rings[first], rings[second]);
					if (!both.has_value()) {
						++second;
						continue;
					}
					rings[first] = std::move(*both);
					rings.erase(rings.begin() + static_cast<std::ptrdiff_t>(second));
					second = first + 1;
				}
			}
			for (size_t index = 0; index < rings.size(); ++index) {
				Ring& ring = rings[index];
				for (size_t corner = 0; corner < ring.size() && ring.size() > 3;) {
					const glm::vec2 at = ring[corner];
					// Inside the cell a corner another ring has is kept, so the two go on sharing their edge once it is bent.
					const bool onEdge = std::abs(at.x - low.x) < kSameCorner || std::abs(at.x - high.x) < kSameCorner || std::abs(at.y - low.y) < kSameCorner ||
										std::abs(at.y - high.y) < kSameCorner;
					bool shared = false;
					for (size_t other = 0; other < rings.size() && !onEdge && !shared; ++other) {
						shared = other != index && std::ranges::any_of(rings[other], [&](glm::vec2 point) { return sameCorner(point, at); });
					}
					if (!shared && std::abs(turnAt(ring, corner)) < kStraight) {
						ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(corner));
					} else {
						++corner;
					}
				}
			}
		}

		/// Whether an edge of a drawing is none on the body: at the end of a slot that closes over a round end, or at the
		/// head's circle.
		bool noEdgeAt(glm::vec2 at, GarmentSlot slot) {
			const glm::vec2 size = slotSize(slot);
			if (slot == GarmentSlot::Head) {
				return glm::distance(at, size / 2.0F) > size.x / 2.0F - kSameCorner;
			}
			const auto [closedTop, closedBottom] = closedEnds(slot);
			return (closedTop && at.y < kSameCorner) || (closedBottom && at.y > size.y - kSameCorner);
		}

		bool coveredBy(const DrawnShape& shape, glm::vec2 at) {
			for (size_t corner = 0; corner + 2 < shape.triangles.size(); corner += 3) {
				bool left = false;
				bool right = false;
				for (size_t edge = 0; edge < 3; ++edge) {
					const glm::vec2 from = shape.triangles[corner + edge];
					const glm::vec2 along = shape.triangles[corner + (edge + 1) % 3] - from;
					const float		side = along.x * (at.y - from.y) - along.y * (at.x - from.x);
					left = left || side > 0.0F;
					right = right || side < 0.0F;
				}
				if (!left || !right) {
					return true;
				}
			}
			return false;
		}

		/// The edges of a shape's triangles that only one of them has, end to end, cut at the grid's lines. `clothPast`
		/// says whether there is cloth at a place just past one: then the shape's edge is none of the cloth's.
		template <typename ClothPast>
		std::vector<ClothLine> edgesOf(std::span<const glm::vec2> triangles, GarmentSlot slot, const ClothGrid& grid, const ClothPast& clothPast) {
			using Key = std::pair<int, int>;
			const auto keyOf = [](glm::vec2 point) {
				return Key{static_cast<int>(std::lround(point.x / kSameCorner)), static_cast<int>(std::lround(point.y / kSameCorner))};
			};
			std::map<std::pair<Key, Key>, std::pair<glm::vec2, glm::vec2>> single;
			for (size_t corner = 0; corner + 2 < triangles.size(); corner += 3) {
				const bool forward = signedArea(triangles.subspan(corner, 3)) >= 0.0F;
				for (size_t edge = 0; edge < 3; ++edge) {
					glm::vec2 from = triangles[corner + edge];
					glm::vec2 to = triangles[corner + (edge + 1) % 3];
					if (!forward) {
						std::swap(from, to);
					}
					if (keyOf(from) != keyOf(to) && single.erase({keyOf(to), keyOf(from)}) == 0) {
						single[{keyOf(from), keyOf(to)}] = {from, to};
					}
				}
			}
			std::vector<ClothLine> out;
			while (!single.empty()) {
				ClothLine line;
				auto	  next = single.begin();
				while (next != single.end()) {
					const auto [from, to] = next->second;
					const Key end = next->first.second;
					single.erase(next);
					const float		   length = glm::distance(from, to);
					const glm::vec2	   outward = glm::vec2{to.y - from.y, from.x - to.x} / length;
					std::vector<float> stops = {0.0F, 1.0F};
					for (float at = kEdgeStep; at < length; at += kEdgeStep) {
						stops.push_back(at / length);
					}
					const auto		   stopAt = [&](const std::vector<float>& lines, float start, float finish) {
						for (const float at : lines) {
							if ((start < at) != (finish < at) && std::abs(finish - start) > kSameCorner) {
								stops.push_back((at - start) / (finish - start));
							}
						}
					};
					stopAt(grid.columns, from.x, to.x);
					stopAt(grid.rows, from.y, to.y);
					if (slot == GarmentSlot::Head) {
						// Where it crosses the circle, so the two sides' lines meet there.
						const float		radius = slotSize(slot).x / 2.0F;
						const glm::vec2 along = (to - from) / length;
						const float		nearest = glm::dot(glm::vec2{radius} - from, along);
						const float		past = glm::distance(from + along * nearest, glm::vec2{radius});
						const float		half = std::sqrt(std::max(radius * radius - past * past, 0.0F));
						for (const float at : {nearest - half, nearest + half}) {
							if (at > 0.0F && at < length) {
								stops.push_back(at / length);
							}
						}
					}
					std::ranges::sort(stops);
					bool begun = false; ///< the line's last point is on this edge
					for (size_t stop = 0; stop + 1 < stops.size(); ++stop) {
						if (stops[stop + 1] - stops[stop] < 1.0e-5F) {
							continue;
						}
						const glm::vec2 middle = glm::mix(from, to, (stops[stop] + stops[stop + 1]) / 2.0F);
						if (noEdgeAt(middle, slot) || clothPast(middle + outward * kPastEdge)) {
							if (line.points.size() > 1) {
								out.push_back(std::move(line));
							}
							line = {};
							begun = false;
							continue;
						}
						// An edge along a line of the grid is in the cell its cloth is.
						const glm::vec2 inside = middle - outward * kInsideEdge;
						const uint16_t	row = cellAt(grid.rows, inside.y);
						const uint16_t	column = cellAt(grid.columns, inside.x);
						if (line.points.empty()) {
							line.points.push_back({.at = glm::mix(from, to, stops[stop]), .row = row, .column = column});
						}
						// The steps it was looked at in are no corners of it.
						if (begun && line.points.back().row == row && line.points.back().column == column) {
							line.points.back().at = glm::mix(from, to, stops[stop + 1]);
							continue;
						}
						line.points.back().row = row;
						line.points.back().column = column;
						line.points.push_back({.at = glm::mix(from, to, stops[stop + 1]), .row = row, .column = column});
						begun = true;
					}
					next = single.lower_bound({end, {std::numeric_limits<int>::min(), std::numeric_limits<int>::min()}});
					if (next != single.end() && next->first.first != end) {
						next = single.end();
					}
				}
				if (line.points.size() > 1) {
					out.push_back(std::move(line));
				}
			}
			return out;
		}

		/// Whether loadSVG reads a paint for what it is: any it doesn't know it draws grey.
		bool isPaintRead(std::string_view value) {
			constexpr std::array<std::string_view, 11> kNames = {"none", "red", "green", "blue", "yellow", "cyan", "magenta", "black", "grey", "gray", "white"};
			if (value.starts_with('#')) {
				return (value.size() == 4 || value.size() == 7) && value.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string_view::npos;
			}
			if (value.starts_with("rgb(")) {
				value.remove_prefix(4);
				for (const char after : {',', ',', ')'}) {
					value.remove_prefix(std::min(value.find_first_not_of(' '), value.size()));
					const size_t digits = std::min(value.find_first_not_of("0123456789"), value.size());
					if (digits == 0 || digits == value.size() || value[digits] != after) {
						return false;
					}
					value.remove_prefix(digits + 1);
				}
				return value.empty();
			}
			return value.starts_with("url(") || std::ranges::find(kNames, value) != kNames.end();
		}

		std::string numberText(float value) {
			return std::to_string(static_cast<int>(value));
		}

		std::string colorList(std::span<const GarmentColorDef> colors) {
			std::string list;
			for (const GarmentColorDef& color : colors) {
				list += (list.empty() ? "" : ", ") + color.name;
			}
			return list;
		}

		float leastBigArea(GarmentSlot slot) {
			const glm::vec2 size = slotSize(slot);
			return (slot == GarmentSlot::Head ? kBigHeadShare : kBigShare) * size.x * size.y;
		}

		/// The front as its own plain back: the big shapes, or all when none is big, seen from behind in main.
		std::vector<DrawnShape> plainBack(std::vector<DrawnShape> front, GarmentSlot slot) {
			const glm::vec2 size = slotSize(slot);
			const auto		big = [&](const DrawnShape& shape) {
				 float area = 0.0F;
				 for (size_t corner = 0; corner + 2 < shape.triangles.size(); corner += 3) {
					 area += std::abs(signedArea(std::span(shape.triangles).subspan(corner, 3)));
				 }
				 return !shape.stroke && area > leastBigArea(slot);
			};
			if (std::ranges::any_of(front, big)) {
				std::erase_if(front, [&](const DrawnShape& shape) { return !big(shape); });
			}
			for (DrawnShape& shape : front) {
				shape.color = {.garmentColor = 0, .fixed = {}};
				for (glm::vec2& corner : shape.triangles) {
					corner.x = size.x - corner.x;
				}
			}
			return front;
		}

	} // namespace

	size_t cornersOf(const ClothSide& side) {
		size_t corners = 0;
		for (const ClothPiece& piece : side.pieces) {
			corners += piece.ring.size();
		}
		for (const ClothLine& line : side.lines) {
			corners += kEdgeCorners * line.points.size();
		}
		return corners;
	}

	std::vector<DrawnShape> readSlotDrawing(const SlotDrawingArgs& args, std::vector<std::string>& issues) {
		const glm::vec2		  size = slotSize(args.slot);
		const std::string	  prefix = std::string(args.file) + ": ";
		std::vector<std::string>				issuesHere;
		std::vector<std::string>				read;
		std::vector<std::optional<std::string>> named; ///< by drawable element, the data-color it is under
		const LodSvg drawing = readLodSvg(
			{
				.svg = std::as_bytes(std::span(args.svg)),
				.curveTolerance = args.curveTolerance,
				.name = args.file,
				.onElement =
					[&](const pugi::xml_node& element, const std::string& where, bool /*defined*/, std::optional<std::size_t> drawable) {
						if (const pugi::xml_attribute color = element.attribute("data-color"); color && !colorIndex(args.colors, color.value()).has_value()) {
							issuesHere.push_back(prefix + where + ": the garment has no colour '" + color.value() + "'; it has " + colorList(args.colors));
						}
						if (fillsEvenOdd(element)) {
							issuesHere.push_back(prefix + where + ": fill-rule evenodd, which is filled as nonzero; draw it with nonzero paths");
						}
						for (const char* property : {"fill", "stroke"}) {
							for (const std::string& value : svgValues(element, property)) {
								if (!isPaintRead(value)) {
									issuesHere.push_back(prefix + where + ": the " + property + " '" + value + "' can't be read; write it as #RRGGBB");
								}
							}
						}
						// loadSVG makes a stroke's gradient its first colour, so it is only seen here.
						if (std::ranges::any_of(svgValues(element, "stroke"), [](const std::string& value) { return value.starts_with("url("); })) {
							issuesHere.push_back(prefix + where + ": a gradient; a garment's paint is flat");
						}
						if (!drawable.has_value()) {
							return;
						}
						std::optional<std::string> nearest;
						for (pugi::xml_node node = element; node && !nearest.has_value(); node = node.parent()) {
							if (const pugi::xml_attribute color = node.attribute("data-color")) {
								nearest = color.value();
							}
						}
						named.push_back(std::move(nearest));
					},
				.limits = SvgLimits{
					.low = {-kPastTemplate, -kPastTemplate},
					.high = {size.x + kPastTemplate, size.y + kPastTemplate},
					.widestStroke = kWidestStroke,
				},
			},
			read
		);
		// A drawing on another template is past this one's limits too, so only that is said.
		if (drawing.parsed && drawing.viewBox != std::array<float, 4>{0.0F, 0.0F, size.x, size.y}) {
			issues.push_back(
				prefix + "the viewBox is " + (drawing.viewBoxText.has_value() ? "'" + *drawing.viewBoxText + "'" : std::string("missing")) + ", and " +
				std::string(slotName(args.slot)) + "'s is '0 0 " + numberText(size.x) + " " + numberText(size.y) + "'"
			);
			return {};
		}
		const size_t	  before = issues.size();
		const std::string nothing = "draws nothing: draw the cloth in it, or delete the file";
		// What loadSVG would leave out, or draw as something else.
		if (std::vector<cedar::svg::Problem> undrawn; drawing.parsed && !cedar::svg::checkArt(args.file, args.svg, undrawn)) {
			if (drawing.elements.empty() && undrawn.size() == 1) {
				issues.push_back(prefix + nothing);
				return {};
			}
			for (const cedar::svg::Problem& problem : undrawn) {
				issues.push_back(problem.text());
			}
		} else {
			if (!drawing.elements.empty() && drawing.shapes.empty() && !drawing.pastLimits) {
				read.back() = nothing;
			}
			for (const std::string& issue : read) {
				issues.push_back(prefix + issue);
			}
		}
		issues.insert(issues.end(), issuesHere.begin(), issuesHere.end());
		std::size_t points = 0;
		for (const LodSvgShape& loaded : drawing.shapes) {
			for (const cedar::VectorPath& path : loaded.shape.paths) {
				points += path.vertices.size();
			}
		}
		if (points > kMostPoints) {
			issues.push_back(prefix + "has curves that flatten into " + std::to_string(points) + " points, more than " + std::to_string(kMostPoints));
			return {};
		}

		std::vector<DrawnShape> shapes;
		std::set<std::size_t>	faulted;
		for (const LodSvgShape& loaded : drawing.shapes) {
			const LodSvgElement&		 element = drawing.elements[loaded.element];
			const cedar::LoadedSVGShape& shape = loaded.shape;
			const bool					 gradient = shape.hasFill && shape.gradient.type != cedar::GradientFill::Type::None;
			const bool clear = (shape.hasFill && shape.fillColor.a < kOpaque) || (shape.hasStroke && shape.strokeColor.a < kOpaque);
			if (gradient || clear) {
				if (faulted.insert(loaded.element).second) {
					issues.push_back(prefix + element.where + (gradient ? ": a gradient; a garment's paint is flat" : ": a paint that isn't opaque"));
				}
				continue;
			}
			std::optional<size_t> color;
			if (const std::optional<std::string>& name = named[loaded.element]; name.has_value()) {
				color = colorIndex(args.colors, *name);
			}
			const auto add = [&](bool stroke) {
				cedar::LoadedSVGShape one = shape;
				(stroke ? one.hasFill : one.hasStroke) = false;
				cedar::TessellatedMesh mesh;
				cedar::appendShapeMesh(one, mesh);
				DrawnShape& drawn = shapes.emplace_back();
				drawn.stroke = stroke;
				drawn.minPixelsPerMeter = element.minPixelsPerMeter;
				// data-color is the fill's, and a stroke's only where there is no fill.
				drawn.color = {.garmentColor = stroke && shape.hasFill ? std::nullopt : color, .fixed = stroke ? shape.strokeColor : shape.fillColor};
				drawn.triangles.reserve(mesh.indices.size());
				for (const uint16_t index : mesh.indices) {
					drawn.triangles.emplace_back(mesh.vertices[index].x, mesh.vertices[index].y);
				}
			};
			if (shape.hasFill) {
				add(false);
			}
			if (shape.hasStroke && shape.strokeWidth > 0.0F) {
				add(true);
			}
		}
		const bool onHead = args.slot == GarmentSlot::Head;
		const auto offTemplate = [&](const DrawnShape& shape) {
			const std::vector<glm::vec2> inside = insideTemplate(shape.triangles, size);
			for (size_t corner = 0; onHead && corner < inside.size(); corner += 3) {
				if (keptOnHead({inside[corner], inside[corner + 1], inside[corner + 2]}).size() >= 3) {
					return false;
				}
			}
			return onHead || inside.empty();
		};
		if (issues.size() == before && std::ranges::all_of(shapes, offTemplate)) {
			issues.push_back(
				prefix + "draws only outside its template, " +
				(onHead ? "the circle of radius 100 about 100 100, where there is no head" : "0 0 " + numberText(size.x) + " " + numberText(size.y) + ", where there is no body") +
				": move it inside, or delete the file"
			);
		}
		return shapes;
	}

	ClothSide
	cutSide(std::span<const DrawnShape> shapes, std::span<const DrawnShape> otherSide, GarmentSlot slot, const ClothGrid& grid, float pixelsPerMeter) {
		const size_t	columns = grid.columnCount();
		const size_t	rows = grid.rowCount();
		const glm::vec2 size = slotSize(slot);
		const auto		cellBox = [&](size_t row, size_t column) {
			 return std::pair{glm::vec2{grid.columns[column], grid.rows[row]}, glm::vec2{grid.columns[column + 1], grid.rows[row + 1]}};
		};
		std::vector<float> cellAreas(columns * rows);
		for (size_t row = 0; row < rows; ++row) {
			for (size_t column = 0; column < columns; ++column) {
				const auto [low, high] = cellBox(row, column);
				Ring cell{low, {high.x, low.y}, high, {low.x, high.y}};
				if (slot == GarmentSlot::Head) {
					cell = keptOnHead(std::move(cell));
				}
				cellAreas[grid.cell(row, column)] = std::abs(signedArea(cell));
			}
		}

		ClothSide side;
		side.full.assign(columns * rows, 0);
		const auto crossed = [&](float y) -> uint8_t {
			for (int step = 0; step < kCrossingSteps; ++step) {
				const glm::vec2 at{size.x * (static_cast<float>(step) + 0.5F) / static_cast<float>(kCrossingSteps), y};
				if (std::ranges::none_of(shapes, [&](const DrawnShape& shape) {
						return !shape.stroke && drawnAt(shape.minPixelsPerMeter, pixelsPerMeter) && coveredBy(shape, at);
					})) {
					return 0;
				}
			}
			return 1;
		};
		for (size_t row = 0; row < rows; ++row) {
			side.topCrossed.push_back(crossed(grid.rows[row] + kPastEdge));
			side.bottomCrossed.push_back(crossed(grid.rows[row + 1] - kPastEdge));
		}
		for (const DrawnShape& shape : shapes) {
			if (!drawnAt(shape.minPixelsPerMeter, pixelsPerMeter)) {
				continue;
			}
			std::vector<std::vector<Ring>> cells(columns * rows);
			std::vector<float>			   covered(columns * rows, 0.0F);
			for (size_t corner = 0; corner + 2 < shape.triangles.size(); corner += 3) {
				Ring triangle(shape.triangles.begin() + static_cast<std::ptrdiff_t>(corner), shape.triangles.begin() + static_cast<std::ptrdiff_t>(corner + 3));
				if (signedArea(triangle) < 0.0F) {
					std::swap(triangle[1], triangle[2]);
				}
				const glm::vec2 low = glm::min(glm::min(triangle[0], triangle[1]), triangle[2]);
				const glm::vec2 high = glm::max(glm::max(triangle[0], triangle[1]), triangle[2]);
				for (size_t row = 0; row < rows; ++row) {
					if (grid.rows[row] >= high.y || grid.rows[row + 1] <= low.y) {
						continue;
					}
					for (size_t column = 0; column < columns; ++column) {
						if (grid.columns[column] >= high.x || grid.columns[column + 1] <= low.x) {
							continue;
						}
						const auto [cellLow, cellHigh] = cellBox(row, column);
						Ring inside = keptInBox(triangle, cellLow, cellHigh);
						if (slot == GarmentSlot::Head && inside.size() >= 3) {
							inside = keptOnHead(std::move(inside));
						}
						if (inside.size() < 3) {
							continue;
						}
						if (const float area = signedArea(inside); area > kLeastArea) {
							covered[grid.cell(row, column)] += area;
							cells[grid.cell(row, column)].push_back(std::move(inside));
						}
					}
				}
			}

			float area = 0.0F;
			for (const float cell : covered) {
				area += cell;
			}
			if (area <= 0.0F) {
				continue;
			}
			// A stroke's band crosses itself at its joins, so its area says nothing.
			const auto fills = [&](size_t row, size_t column) {
				const size_t cell = grid.cell(row, column);
				return !shape.stroke && covered[cell] >= cellAreas[cell] * (1.0F - kFullShort);
			};
			const bool big = !shape.stroke && area > leastBigArea(slot);
			if (big) {
				const auto clothPast = [&](glm::vec2 at) {
					const bool overSeam = at.x < 0.0F || at.x > size.x;
					if (at.y < 0.0F || at.y > size.y || (overSeam && slot == GarmentSlot::Head)) {
						return false;
					}
					if (overSeam) {
						at.x += at.x < 0.0F ? size.x : -size.x;
					}
					return std::ranges::any_of(overSeam ? otherSide : shapes, [&](const DrawnShape& other) {
						return (overSeam || &other != &shape) && !other.stroke && drawnAt(other.minPixelsPerMeter, pixelsPerMeter) && coveredBy(other, at);
					});
				};
				std::ranges::move(edgesOf(insideTemplate(shape.triangles, size), slot, grid, clothPast), std::back_inserter(side.lines));
			}
			const auto shapeIndex = static_cast<uint32_t>(side.shapes.size());
			side.shapes.push_back({.color = shape.color, .big = big, .stroke = shape.stroke});
			for (size_t row = 0; row < rows; ++row) {
				for (size_t column = 0; column < columns; ++column) {
					const size_t cell = grid.cell(row, column);
					const auto [low, high] = cellBox(row, column);

					if (fills(row, column)) {
						side.full[cell] = 1;
					}
					const bool atEdge = !fills(row, column) || row == 0 || row + 1 == rows || !fills(row - 1, column) || !fills(row + 1, column);
					join(cells[cell], low, high);
					for (Ring& ring : cells[cell]) {
						side.pieces.push_back({
							.ring = std::move(ring),
							.shape = shapeIndex,
							.row = static_cast<uint16_t>(row),
							.column = static_cast<uint16_t>(column),
							.atEdge = atEdge,
						});
					}
				}
			}
		}
		return side;
	}

	bool closedRound(const ClothCut& cut, float hem) {
		const ClothGrid& grid = cut.grid;
		return std::ranges::all_of(cut.sides, [&](const ClothSide& side) {
			for (size_t row = 0; row < grid.rowCount() && grid.rows[row] < hem; ++row) {
				for (size_t column = 0; column < grid.columnCount(); ++column) {
					if (side.full[grid.cell(row, column)] != 0) {
						continue;
					}
					// The hem's own row is cut short by the hem.
					const float		   whole = (grid.columns[column + 1] - grid.columns[column]) * (std::min(hem, grid.rows[row + 1]) - grid.rows[row]);
					std::vector<float> covered(side.shapes.size(), 0.0F);
					for (const ClothPiece& piece : side.pieces) {
						if (piece.row == row && piece.column == column && !side.shapes[piece.shape].stroke) {
							covered[piece.shape] += std::abs(signedArea(piece.ring));
						}
					}
					if (std::ranges::none_of(covered, [&](float area) { return area >= whole * kClosedShare; })) {
						return false;
					}
				}
			}
			return true;
		});
	}

	std::shared_ptr<const GarmentDef> cutGarment(const GarmentDef& garment, const FigureDef& figure, std::vector<DrawingIssue>& issues) {
		auto			  cut = std::make_shared<GarmentDef>(garment);
		std::set<std::string> tooFine; ///< the files said so of
		for (GarmentSlotDef& slot : cut->slots) {
			if (slot.mirrorOf.has_value()) {
				continue;
			}
			slot.cuts.clear();
			for (size_t level = 0; level < figure.detailLevels.size(); ++level) {
				const FigureTessellation& tessellation = figure.tessellation;
				const float				  density = figure.detailLevels[level];
				ClothCut				  levelCut{.grid = slotGrid(slot.slot, tessellation.clothColumns[level], tessellation.clothSteps[level]), .sides = {}, .closed = false};
				std::array<std::vector<DrawnShape>, 2> shapes;
				for (size_t side = 0; side < shapes.size(); ++side) {
					if (const std::optional<SlotDrawing>& drawing = slot.drawings[side]; drawing.has_value()) {
						std::vector<std::string> reported; // when the garment loaded
						shapes[side] = readSlotDrawing(
							{.svg = drawing->svg, .file = drawing->file, .slot = slot.slot, .colors = garment.colors, .curveTolerance = tessellation.clothCurve[level]},
							reported
						);
					}
				}
				if (slot.plainBack) {
					shapes[1] = plainBack(shapes[0], slot.slot);
				}
				for (size_t side = 0; side < shapes.size(); ++side) {
					levelCut.sides[side] = cutSide(shapes[side], shapes[1 - side], slot.slot, levelCut.grid, density);
					const size_t corners = cornersOf(levelCut.sides[side]);
					if (corners <= kMostClothCorners) {
						continue;
					}
					const std::string& file = slot.drawings[slot.plainBack ? 0 : side]->file;
					if (tooFine.insert(file).second) {
						issues.push_back({
							.file = file,
							.message = std::format(
								"{}: at {:g} pixels a metre its pieces and edges come to {} corners, and a drawing's have at most {}: draw it with fewer shapes and plainer edges, or give its small ones a data-lod",
								file, density, corners, kMostClothCorners
							),
						});
					}
				}
				levelCut.closed = closedRound(levelCut, slot.drawnTo);
				slot.cuts.push_back(std::make_shared<const ClothCut>(std::move(levelCut)));
			}
			if (std::ranges::any_of(slot.drawings, [&](const std::optional<SlotDrawing>& drawing) { return drawing.has_value() && tooFine.contains(drawing->file); })) {
				slot.cuts.clear();
			}
		}
		for (GarmentSlotDef& slot : cut->slots) {
			if (slot.mirrorOf.has_value()) {
				slot.cuts = std::ranges::find(cut->slots, *slot.mirrorOf, &GarmentSlotDef::slot)->cuts;
			}
		}
		return cut;
	}

	void cutGarments(std::unordered_map<std::string, AssetDefinition>& definitions, ValidationReport& report) {
		for (auto& [name, def] : definitions) {
			if (def.garment == nullptr || def.garment->slots.empty()) {
				continue;
			}
			const auto wearer = definitions.find(def.garment->fits);
			if (wearer != definitions.end() && wearer->second.figure != nullptr && spineKeyCount(*wearer->second.figure) == kBodySlotKeys) {
				std::vector<DrawingIssue> issues;
				def.garment = cutGarment(*def.garment, *wearer->second.figure, issues);
				for (const DrawingIssue& issue : issues) {
					report.add(Severity::Error, name, "garment", issue.message, (def.baseFolder / issue.file).string());
				}
			}
		}
	}

} // namespace assets
