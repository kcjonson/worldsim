#include "assets/figure/FigureCloth.h"

#include "assets/PartsAsset.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace assets {

	namespace {

		// The surface's slope at a corner is taken over this share of the template's width, and down over this share of
		// the row it is the corner of.
		constexpr float kSlopeAcross = 0.01F;
		constexpr float kSlopeDown = 0.2F;
		constexpr float kLeastFacing = 0.01F;
		// How much of a full row beside a bare one keeps its skin.
		constexpr float kBesideBare = 0.25F;

		/// A place on the cloth as the viewer has it.
		struct Seen {
			glm::vec2 at{0.0F};
			float	  facing = 0.0F; ///< above 0 toward the viewer
		};

		Seen between(const Seen& from, const Seen& to, float share) {
			return {.at = glm::mix(from.at, to.at, share), .facing = std::lerp(from.facing, to.facing, share)};
		}

		/// The part of `ring` that faces the viewer, or with `sign` -1 the rest.
		std::vector<glm::vec2> facingPart(std::span<const Seen> ring, float sign) {
			std::vector<glm::vec2> out;
			for (size_t i = 0; i < ring.size(); ++i) {
				const Seen& current = ring[i];
				const Seen& next = ring[(i + 1) % ring.size()];
				const float here = sign * current.facing;
				const float there = sign * next.facing;
				if (here > 0.0F) {
					out.push_back(current.at);
				}
				if ((here > 0.0F) != (there > 0.0F)) {
					out.push_back(glm::mix(current.at, next.at, here / (here - there)));
				}
			}
			return out;
		}

		/// Whether a cell is full, counting columns round the body from the front's first (the wearer's right) and
		/// on over the seams.
		bool fullAt(const WornCut& worn, size_t row, size_t round) {
			const ClothGrid& grid = worn.cut->grid;
			const size_t	 across = grid.columnCount();
			const size_t	 side = round / across % 2;
			const size_t	 column = round % across;
			return worn.cut->sides[side].full[grid.cell(row, worn.mirrored ? across - 1 - column : column)] != 0;
		}

	} // namespace

	CoveredCells coveredCells(const WornCut& inner, std::span<const WornCut> over) {
		const ClothGrid& grid = inner.cut->grid;
		const size_t	 across = grid.columnCount();
		const size_t	 rows = grid.rowCount();
		const auto		 hides = [&](const WornCut& outer, size_t row, size_t round) {
			  for (size_t beside = row == 0 ? 0 : row - 1; beside <= std::min(row + 1, rows - 1); ++beside) {
				  for (const size_t step : {2 * across - 1, size_t{0}, size_t{1}}) {
					  if (!fullAt(outer, beside, (round + step) % (2 * across))) {
						  return false;
					  }
				  }
			  }
			  return true;
		};
		CoveredCells covered;
		for (size_t side = 0; side < covered.size(); ++side) {
			covered[side].assign(rows * across, 0);
			for (size_t row = 0; row < rows; ++row) {
				for (size_t column = 0; column < across; ++column) {
					const size_t round = side * across + (inner.mirrored ? across - 1 - column : column);
					covered[side][grid.cell(row, column)] =
						std::ranges::any_of(over, [&](const WornCut& outer) { return hides(outer, row, round); }) ? 1 : 0;
				}
			}
		}
		return covered;
	}

	std::vector<BareSpan> bareSpans(std::span<const WornCut> worn) {
		if (worn.empty()) {
			return {};
		}
		const ClothGrid&  grid = worn.front().cut->grid;
		const size_t	  rows = grid.rowCount();
		std::vector<bool> closed(rows, true);
		for (size_t row = 0; row < rows; ++row) {
			for (size_t round = 0; round < 2 * grid.columnCount(); ++round) {
				if (std::ranges::none_of(worn, [&](const WornCut& cut) { return fullAt(cut, row, round); })) {
					closed[row] = false;
				}
			}
		}
		const auto crossed = [&](size_t row, std::vector<uint8_t> ClothSide::*edge) {
			return std::ranges::any_of(worn, [&](const WornCut& cut) {
				return std::ranges::all_of(cut.cut->sides, [&](const ClothSide& side) { return (side.*edge)[row] != 0; });
			});
		};
		std::vector<BareSpan> bare;
		for (size_t row = 0; row < rows; ++row) {
			const float top = grid.rows[row];
			const float bottom = grid.rows[row + 1];
			const float little = kBesideBare * (bottom - top);
			if (!closed[row]) {
				bare.push_back({
					.from = top,
					.to = bottom,
					.topCrossed = crossed(row, &ClothSide::topCrossed),
					.bottomCrossed = crossed(row, &ClothSide::bottomCrossed),
				});
				continue;
			}
			if (row > 0 && !closed[row - 1]) {
				bare.push_back({.from = top, .to = top + little, .topCrossed = true, .bottomCrossed = true});
			}
			if (row + 1 < rows && !closed[row + 1]) {
				bare.push_back({.from = bottom - little, .to = bottom, .topCrossed = true, .bottomCrossed = true});
			}
		}
		return bare;
	}

	WrappedCloth wrapCloth(const ClothWrapArgs& args) {
		const ClothGrid& grid = args.cut.grid;
		const size_t	 lastRow = args.firstRow + args.rowCount;
		const size_t	 stride = grid.columns.size();
		const float		 stepAcross = kSlopeAcross / 2.0F * (grid.columns.back() - grid.columns.front());
		const glm::vec3	 ray = viewRay(args.view);

		const auto facing = [&](glm::vec3 across, glm::vec3 down) {
			const glm::vec3 outward = args.mirrored ? glm::cross(down, across) : glm::cross(across, down);
			const float		size = glm::length(outward);
			return size > 0.0F ? glm::dot(outward, ray) / size : 0.0F;
		};

		// The corners of the rows asked for, by side: each row's along its top, then along its bottom.
		std::array<std::vector<Seen>, 2> corners;
		float							 bottomNearer = 0.0F;
		/// The cloth between a row's top and bottom at one of the grid's columns, straight, as it is drawn.
		struct Fall {
			size_t	  side = 0;
			size_t	  top = 0; ///< of the side's corners; the bottom one is a stride on
			glm::vec3 across{0.0F};
			glm::vec3 down{0.0F};
		};
		std::vector<Fall> falls;
		std::vector<bool> backNearer(args.rowCount, false);
		for (size_t row = args.firstRow; row < lastRow; ++row) {
			falls.clear();
			std::array<float, 2> depths{};
			const float upper = grid.rows[row];
			const float lower = grid.rows[row + 1];
			// A corner's slope is taken inside the row, not across its line. At the inside of a bend the cloth beyond
			// the line is folded over, and at a closed end there is none.
			const float into = kSlopeDown * (lower - upper);
			for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
				const auto index = static_cast<size_t>(side);
				if (args.cut.sides[index].pieces.empty()) {
					continue;
				}
				std::vector<Seen>& seen = corners[index];
				const size_t	   first = seen.size();
				seen.resize(first + 2 * stride);
				for (size_t column = 0; column < stride; ++column) {
					const float x = grid.columns[column];
					const auto	acrossAt = [&](float y) { return args.place(side, {x + stepAcross, y}) - args.place(side, {x - stepAcross, y}); };
					const glm::vec3 top = args.place(side, {x, upper});
					const glm::vec3 bottom = args.place(side, {x, lower});
					const glm::vec3 acrossTop = acrossAt(upper + into / 2.0F);
					const glm::vec3 acrossBottom = acrossAt(lower - into / 2.0F);
					seen[first + column] = {
						.at = projectToView(top, args.view),
						.facing = facing(acrossTop, args.place(side, {x, upper + into}) - top),
					};
					seen[first + stride + column] = {
						.at = projectToView(bottom, args.view),
						.facing = facing(acrossBottom, bottom - args.place(side, {x, lower - into})),
					};
					depths[index] += viewDepth(top, args.view) + viewDepth(bottom, args.view);
					falls.push_back({.side = index, .top = first + column, .across = acrossTop + acrossBottom, .down = bottom - top});
					bottomNearer += (row + 1 == lastRow ? viewDepth(bottom, args.view) : 0.0F) - (row == args.firstRow ? viewDepth(top, args.view) : 0.0F);
				}
			}
			backNearer[row - args.firstRow] = depths[1] > depths[0];
			glm::vec3 along{0.0F};
			for (const Fall& fall : falls) {
				along += fall.down;
			}
			for (const Fall& fall : falls) {
				// What is drawn between two corners is straight, so the straight line says which side of it is seen, and
				// their slopes only how far each is from turning. Cloth that runs against the rest of its row is the
				// fold at the inside of a bend, which is in under the cloth beside it.
				const float sign = facing(fall.across, fall.down) > 0.0F && glm::dot(fall.down, along) >= 0.0F ? 1.0F : -1.0F;
				for (const size_t corner : {fall.top, fall.top + stride}) {
					float& turned = corners[fall.side][corner].facing;
					turned = sign * std::max(sign * turned, kLeastFacing);
				}
			}
		}
		const auto place = [&](SlotSide side, size_t row, size_t column, glm::vec2 at) {
			const std::vector<Seen>& seen = corners[static_cast<size_t>(side)];
			const size_t			 corner = 2 * (row - args.firstRow) * stride + column;
			const float				 across = (at.x - grid.columns[column]) / (grid.columns[column + 1] - grid.columns[column]);
			const float				 down = (at.y - grid.rows[row]) / (grid.rows[row + 1] - grid.rows[row]);
			return between(between(seen[corner], seen[corner + 1], across), between(seen[corner + stride], seen[corner + stride + 1], across), down);
		};
		const auto isLeftOut = [&](SlotSide side, size_t row, size_t column) {
			return args.leftOut != nullptr && (*args.leftOut)[static_cast<size_t>(side)][grid.cell(row, column)] != 0;
		};
		const auto colorOf = [&](const ClothShape& shape) {
			return shape.color.garmentColor.has_value() ? args.colors[*shape.color.garmentColor] : shape.color.fixed;
		};

		WrappedCloth out;
		// Rows are painted from the far end of the cloth to the near one.
		std::array<std::vector<std::vector<const ClothPiece*>>, 2> byRow;
		for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
			byRow[static_cast<size_t>(side)].resize(args.rowCount);
			for (const ClothPiece& piece : args.cut.sides[static_cast<size_t>(side)].pieces) {
				if (piece.row >= args.firstRow && piece.row < lastRow && !isLeftOut(side, piece.row, piece.column)) {
					byRow[static_cast<size_t>(side)][piece.row - args.firstRow].push_back(&piece);
				}
			}
		}
		std::vector<Seen> ring;
		for (size_t step = 0; step < args.rowCount; ++step) {
			const size_t row = bottomNearer >= 0.0F ? step : args.rowCount - 1 - step;
			// The nearer side last: at a sharp bend a little of the other can face the viewer from inside it.
			const std::array<SlotSide, 2> sides = backNearer[row] ? std::array{SlotSide::Front, SlotSide::Back} : std::array{SlotSide::Back, SlotSide::Front};
			for (const SlotSide side : sides) {
				const std::vector<ClothShape>& shapes = args.cut.sides[static_cast<size_t>(side)].shapes;
				std::vector<glm::vec2>		   round; ///< the big shape being gone through, as far as it is seen
				const auto					   closeHull = [&] {
					if (round.size() >= 3) {
						out.hulls.push_back(convexHull(std::move(round)));
					}
					round.clear();
				};
				const std::vector<const ClothPiece*>& pieces = byRow[static_cast<size_t>(side)][row];
				for (size_t index = 0; index < pieces.size(); ++index) {
					const ClothPiece& piece = *pieces[index];
					if (index > 0 && pieces[index - 1]->shape != piece.shape) {
						closeHull();
					}
					ring.clear();
					for (const glm::vec2 corner : piece.ring) {
						ring.push_back(place(side, piece.row, piece.column, corner));
					}
					// Bent, a convex piece can be a little dented.
					if (std::vector<glm::vec2> near = facingPart(ring, 1.0F); near.size() >= 3) {
						if (shapes[piece.shape].big) {
							round.insert(round.end(), near.begin(), near.end());
						}
						out.nearSide.push_back({.ring = convexHull(std::move(near)), .color = colorOf(shapes[piece.shape]), .big = shapes[piece.shape].big});
					}
					if (args.keepFarSide) {
						if (std::vector<glm::vec2> away = facingPart(ring, -1.0F); away.size() >= 3) {
							out.farSide.push_back({.ring = convexHull(std::move(away)), .color = colorOf(shapes[piece.shape]), .big = shapes[piece.shape].big});
						}
					}
				}
				closeHull();
			}
		}
		const auto flat = [](const ClothPatch& patch) { return patch.ring.size() < 3; };
		std::erase_if(out.nearSide, flat);
		std::erase_if(out.farSide, flat);
		std::erase_if(out.hulls, [](const std::vector<glm::vec2>& hull) { return hull.size() < 3; });

		for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
			for (const ClothLine& line : args.cut.sides[static_cast<size_t>(side)].lines) {
				std::vector<glm::vec2> run;
				const auto			   closeRun = [&] {
					if (run.size() > 1) {
						out.lines.push_back(std::move(run));
					}
					run.clear();
				};
				for (size_t index = 0; index + 1 < line.points.size(); ++index) {
					const ClothLine::Point& start = line.points[index];
					if (start.row < args.firstRow || start.row >= lastRow || isLeftOut(side, start.row, start.column)) {
						closeRun();
						continue;
					}
					Seen from = place(side, start.row, start.column, start.at);
					Seen to = place(side, start.row, start.column, line.points[index + 1].at);
					if (from.facing <= 0.0F && to.facing <= 0.0F) {
						closeRun();
						continue;
					}
					const bool	 leaves = to.facing <= 0.0F;
					const float	 turn = from.facing != to.facing ? from.facing / (from.facing - to.facing) : 0.0F;
					if (from.facing <= 0.0F) {
						from = between(from, to, turn);
					} else if (leaves) {
						to = between(from, to, turn);
					}
					if (run.empty()) {
						run.push_back(from.at);
					}
					run.push_back(to.at);
					if (leaves) {
						closeRun();
					}
				}
				closeRun();
			}
		}
		return out;
	}

} // namespace assets
