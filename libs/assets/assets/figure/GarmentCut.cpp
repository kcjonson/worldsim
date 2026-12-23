#include "assets/figure/GarmentCut.h"

#include "assets/AssetDefinition.h"
#include "assets/LodSvg.h"
#include "assets/figure/GarmentSlots.h"

#include <cedar/vector/SVGLoader.h>

#include <glm/geometric.hpp>
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace assets {

	namespace {

		using Ring = std::vector<glm::vec2>;

		// What a drawing may hold: this far past its template, this many points, and a stroke this wide.
		constexpr float		  kPastTemplate = 10.0F;
		constexpr std::size_t kMostPoints = 4000;
		constexpr float		  kWidestStroke = 40.0F;
		constexpr std::size_t kMostShapeVertices = 65535;
		constexpr float		  kOpaque = 0.999F;
		// A shape over this share of its template is big: it is outlined, and the rest are marks on it.
		constexpr float kBigShare = 0.12F;
		// A cell is full when one shape covers all but this share of it.
		constexpr float kFullShort = 0.001F;
		// Square template units: a piece this small is dropped.
		constexpr float kLeastArea = 1.0e-4F;
		// Template units: two corners nearer than this are one.
		constexpr float kSameCorner = 1.0e-3F;
		// The sine of the turn past which a corner is a dent, or is no corner.
		constexpr float kStraight = 1.0e-3F;
		constexpr int	kHeadEdgeSides = 64;
		// Template units: whether a shape's edge is the cloth's is looked at this far past it, this often along it.
		constexpr float kPastEdge = 0.25F;
		constexpr float kEdgeStep = 8.0F;
		// Whether cloth runs from seam to seam is looked at in this many places.
		constexpr int kCrossingSteps = 16;

		float areaOf(std::span<const glm::vec2> ring) {
			float area = 0.0F;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 current = ring[i];
				const glm::vec2 next = ring[(i + 1) % ring.size()];
				area += current.x * next.y - next.x * current.y;
			}
			return area / 2.0F;
		}

		bool sameCorner(glm::vec2 first, glm::vec2 second) {
			return std::abs(first.x - second.x) < kSameCorner && std::abs(first.y - second.y) < kSameCorner;
		}

		/// The part of a convex ring where `inside` is not negative; `inside` is linear.
		template <typename Inside>
		Ring kept(const Ring& ring, const Inside& inside) {
			Ring out;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 current = ring[i];
				const glm::vec2 next = ring[(i + 1) % ring.size()];
				const float		here = inside(current);
				const float		there = inside(next);
				if (here >= 0.0F) {
					out.push_back(current);
				}
				if ((here > 0.0F && there < 0.0F) || (here < 0.0F && there > 0.0F)) {
					out.push_back(current + (next - current) * (here / (here - there)));
				}
			}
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

		/// Whether an edge of a drawing is none on the body: outside the template, down the seam, or at the end of a
		/// slot that closes over a round end.
		bool noEdgeAt(glm::vec2 at, GarmentSlot slot, bool meetsOther) {
			const glm::vec2 size = slotSize(slot);
			if (slot == GarmentSlot::Head) {
				return glm::distance(at, size / 2.0F) > size.x / 2.0F - kSameCorner;
			}
			const bool past = at.x < -kSameCorner || at.y < -kSameCorner || at.x > size.x + kSameCorner || at.y > size.y + kSameCorner;
			const bool atSeam = at.x < kSameCorner || at.x > size.x - kSameCorner;
			const auto [closedTop, closedBottom] = closedEnds(slot);
			return past || (atSeam && meetsOther) || (closedTop && at.y < kSameCorner) || (closedBottom && at.y > size.y - kSameCorner);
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
		std::vector<ClothLine> edgesOf(std::span<const glm::vec2> triangles, GarmentSlot slot, const ClothGrid& grid, bool meetsOther, const ClothPast& clothPast) {
			using Key = std::pair<int, int>;
			const auto keyOf = [](glm::vec2 point) {
				return Key{static_cast<int>(std::lround(point.x / kSameCorner)), static_cast<int>(std::lround(point.y / kSameCorner))};
			};
			std::map<std::pair<Key, Key>, std::pair<glm::vec2, glm::vec2>> single;
			for (size_t corner = 0; corner + 2 < triangles.size(); corner += 3) {
				const bool forward = areaOf(triangles.subspan(corner, 3)) >= 0.0F;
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
			const auto cellAt = [](const std::vector<float>& lines, float at) {
				size_t cell = 0;
				while (cell + 2 < lines.size() && at > lines[cell + 1]) {
					++cell;
				}
				return static_cast<uint16_t>(cell);
			};
			std::vector<ClothLine> out;
			while (!single.empty()) {
				ClothLine line;
				auto	  next = single.begin();
				while (next != single.end()) {
					const auto [from, to] = next->second;
					const Key end = next->first.second;
					single.erase(next);
					const float		   length = glm::distance(from, to);
					const glm::vec2	   outward = glm::vec2{to.y - from.y, from.x - to.x} * (kPastEdge / length);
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
					std::ranges::sort(stops);
					for (size_t stop = 0; stop + 1 < stops.size(); ++stop) {
						if (stops[stop + 1] - stops[stop] < 1.0e-5F) {
							continue;
						}
						const glm::vec2 middle = glm::mix(from, to, (stops[stop] + stops[stop + 1]) / 2.0F);
						if (noEdgeAt(middle, slot, meetsOther) || clothPast(middle + outward)) {
							if (line.points.size() > 1) {
								out.push_back(std::move(line));
							}
							line = {};
							continue;
						}
						const uint16_t row = cellAt(grid.rows, middle.y);
						const uint16_t column = cellAt(grid.columns, middle.x);
						if (line.points.empty()) {
							line.points.push_back({.at = glm::mix(from, to, stops[stop]), .row = row, .column = column});
						}
						// The steps it was looked at in are no corners of it.
						if (line.points.size() > 1 && stop > 0 && line.points.back().row == row && line.points.back().column == column) {
							line.points.back().at = glm::mix(from, to, stops[stop + 1]);
							continue;
						}
						line.points.back().row = row;
						line.points.back().column = column;
						line.points.push_back({.at = glm::mix(from, to, stops[stop + 1]), .row = row, .column = column});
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

		std::optional<size_t> colorNamed(std::span<const GarmentColorDef> colors, std::string_view name) {
			const auto found = std::ranges::find(colors, name, &GarmentColorDef::name);
			return found == colors.end() ? std::nullopt : std::optional(static_cast<size_t>(found - colors.begin()));
		}

		std::string numberText(float value) {
			std::string text = std::to_string(static_cast<int>(value));
			return text;
		}

		/// The front as its own plain back: the big shapes, or all when none is big, seen from behind in main.
		std::vector<DrawnShape> plainBack(std::vector<DrawnShape> front, GarmentSlot slot) {
			const glm::vec2 size = slotSize(slot);
			const auto		big = [&](const DrawnShape& shape) {
				 float area = 0.0F;
				 for (size_t corner = 0; corner + 2 < shape.triangles.size(); corner += 3) {
					 area += std::abs(areaOf(std::span(shape.triangles).subspan(corner, 3)));
				 }
				 return !shape.stroke && area > kBigShare * size.x * size.y;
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
						if (const pugi::xml_attribute color = element.attribute("data-color"); color && !colorNamed(args.colors, color.value()).has_value()) {
							issuesHere.push_back(prefix + where + ": the garment has no colour '" + color.value() + "'");
						}
						// loadSVG makes a stroke's gradient its first colour, so it is only seen here.
						std::string style = element.attribute("style").value();
						std::erase(style, ' ');
						if (std::string_view(element.attribute("stroke").value()).find("url(") != std::string_view::npos || style.find("stroke:url(") != std::string::npos) {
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
				.limits = LodSvgLimits{
					.low = {-kPastTemplate, -kPastTemplate},
					.high = {size.x + kPastTemplate, size.y + kPastTemplate},
					.widestStroke = kWidestStroke,
					.mostPoints = kMostPoints,
					.mostShapeVertices = kMostShapeVertices,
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
		for (const std::string& issue : read) {
			issues.push_back(prefix + issue);
		}
		issues.insert(issues.end(), issuesHere.begin(), issuesHere.end());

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
				color = colorNamed(args.colors, *name);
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
		return shapes;
	}

	ClothSide cutSide(std::span<const DrawnShape> shapes, GarmentSlot slot, const ClothGrid& grid, float pixelsPerMeter, bool meetsOther) {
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
				cellAreas[grid.cell(row, column)] = std::abs(areaOf(cell));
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
				if (areaOf(triangle) < 0.0F) {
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
						if (const float area = areaOf(inside); area > kLeastArea) {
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
			if (!shape.stroke && area > kBigShare * size.x * size.y) {
				const auto clothPast = [&](glm::vec2 at) {
					return std::ranges::any_of(shapes, [&](const DrawnShape& other) {
						return &other != &shape && !other.stroke && drawnAt(other.minPixelsPerMeter, pixelsPerMeter) && coveredBy(other, at);
					});
				};
				std::ranges::move(edgesOf(shape.triangles, slot, grid, meetsOther, clothPast), std::back_inserter(side.lines));
			}
			const auto shapeIndex = static_cast<uint32_t>(side.shapes.size());
			side.shapes.push_back({.color = shape.color, .big = !shape.stroke && area > kBigShare * size.x * size.y});
			for (size_t row = 0; row < rows; ++row) {
				for (size_t column = 0; column < columns; ++column) {
					const size_t cell = grid.cell(row, column);
					const auto [low, high] = cellBox(row, column);

					if (fills(row, column)) {
						side.full[cell] = 1;
					}
					join(cells[cell], low, high);
					for (Ring& ring : cells[cell]) {
						side.pieces.push_back({
							.ring = std::move(ring),
							.shape = shapeIndex,
							.row = static_cast<uint16_t>(row),
							.column = static_cast<uint16_t>(column),
						});
					}
				}
			}
		}
		return side;
	}

	std::shared_ptr<const GarmentDef> cutGarment(const GarmentDef& garment, const FigureDef& figure) {
		auto cut = std::make_shared<GarmentDef>(garment);
		for (GarmentSlotDef& slot : cut->slots) {
			if (slot.mirrorOf.has_value()) {
				continue;
			}
			slot.cuts.clear();
			for (size_t level = 0; level < figure.detailLevels.size(); ++level) {
				const FigureTessellation& tessellation = figure.tessellation;
				ClothCut				  levelCut{.grid = slotGrid(slot.slot, tessellation.clothColumns[level], tessellation.clothSteps[level]), .sides = {}};
				for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
					const bool						  plain = side == SlotSide::Back && slot.plainBack;
					const std::optional<SlotDrawing>& drawing = slot.drawings[static_cast<size_t>(plain ? SlotSide::Front : side)];
					if (!drawing.has_value()) {
						levelCut.sides[static_cast<size_t>(side)] = cutSide({}, slot.slot, levelCut.grid, figure.detailLevels[level], false);
						continue;
					}
					std::vector<std::string> reported; // when the garment loaded
					std::vector<DrawnShape>	 shapes = readSlotDrawing(
						 {.svg = drawing->svg, .file = drawing->file, .slot = slot.slot, .colors = garment.colors, .curveTolerance = tessellation.clothCurve[level]}, reported
					 );
					if (plain) {
						shapes = plainBack(std::move(shapes), slot.slot);
					}
					const bool meetsOther = slot.plainBack || (slot.drawings[0].has_value() && slot.drawings[1].has_value());
					levelCut.sides[static_cast<size_t>(side)] = cutSide(shapes, slot.slot, levelCut.grid, figure.detailLevels[level], meetsOther);
				}
				slot.cuts.push_back(std::make_shared<const ClothCut>(std::move(levelCut)));
			}
		}
		for (GarmentSlotDef& slot : cut->slots) {
			if (slot.mirrorOf.has_value()) {
				slot.cuts = std::ranges::find(cut->slots, *slot.mirrorOf, &GarmentSlotDef::slot)->cuts;
			}
		}
		// The drawings are cut: only the pieces are drawn from.
		for (GarmentSlotDef& slot : cut->slots) {
			slot.drawings = {};
		}
		return cut;
	}

	void cutGarments(std::unordered_map<std::string, AssetDefinition>& definitions) {
		for (auto& [name, def] : definitions) {
			if (def.garment == nullptr || def.garment->slots.empty()) {
				continue;
			}
			const auto wearer = definitions.find(def.garment->fits);
			if (wearer != definitions.end() && wearer->second.figure != nullptr && spineKeyCount(*wearer->second.figure) == kBodySlotKeys) {
				def.garment = cutGarment(*def.garment, *wearer->second.figure);
			}
		}
	}

} // namespace assets
