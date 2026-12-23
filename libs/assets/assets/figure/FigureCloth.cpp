#include "assets/figure/FigureCloth.h"

#include "assets/PartsAsset.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace assets {

	namespace {

		// The surface's slope at a corner is taken over this share of the template's width and this many units of its height.
		constexpr float kSlopeAcross = 0.01F;
		constexpr float kSlopeDown = 0.7F;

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

	} // namespace

	WrappedCloth wrapCloth(const ClothWrapArgs& args) {
		const ClothGrid& grid = args.cut.grid;
		const size_t	 lastRow = args.firstRow + args.rowCount;
		const size_t	 stride = grid.columns.size();
		const float		 stepAcross = kSlopeAcross / 2.0F * (grid.columns.back() - grid.columns.front());
		const glm::vec3	 ray = viewRay(args.view);

		// The corners of the rows asked for, by side.
		std::array<std::vector<Seen>, 2> corners;
		float							 bottomNearer = 0.0F;
		for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
			if (args.cut.sides[static_cast<size_t>(side)].pieces.empty()) {
				continue;
			}
			std::vector<Seen>& seen = corners[static_cast<size_t>(side)];
			seen.reserve(stride * (args.rowCount + 1));
			for (size_t line = args.firstRow; line <= lastRow; ++line) {
				const float y = grid.rows[line];
				// At an end the cloth can close to a point, so its slope is taken a little way in.
				const float inside = std::clamp(y, grid.rows.front() + kSlopeDown / 2.0F, grid.rows.back() - kSlopeDown / 2.0F);
				for (const float x : grid.columns) {
					const glm::vec3 at = args.place(side, {x, y});
					const glm::vec3 across = args.place(side, {x + stepAcross, inside}) - args.place(side, {x - stepAcross, inside});
					const glm::vec3 down = args.place(side, {x, inside + kSlopeDown / 2.0F}) - args.place(side, {x, inside - kSlopeDown / 2.0F});
					const glm::vec3 outward = args.mirrored ? glm::cross(down, across) : glm::cross(across, down);
					const float		size = glm::length(outward);
					seen.push_back({.at = projectToView(at, args.view), .facing = size > 0.0F ? glm::dot(outward, ray) / size : 0.0F});
					if (line == args.firstRow || line == lastRow) {
						bottomNearer += line == lastRow ? viewDepth(at, args.view) : -viewDepth(at, args.view);
					}
				}
			}
		}
		const auto place = [&](SlotSide side, size_t row, size_t column, glm::vec2 at) {
			const std::vector<Seen>& seen = corners[static_cast<size_t>(side)];
			const size_t			 corner = (row - args.firstRow) * stride + column;
			const float				 across = (at.x - grid.columns[column]) / (grid.columns[column + 1] - grid.columns[column]);
			const float				 down = (at.y - grid.rows[row]) / (grid.rows[row + 1] - grid.rows[row]);
			return between(between(seen[corner], seen[corner + 1], across), between(seen[corner + stride], seen[corner + stride + 1], across), down);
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
				if (piece.row >= args.firstRow && piece.row < lastRow) {
					byRow[static_cast<size_t>(side)][piece.row - args.firstRow].push_back(&piece);
				}
			}
		}
		std::vector<Seen> ring;
		for (size_t step = 0; step < args.rowCount; ++step) {
			const size_t row = bottomNearer >= 0.0F ? step : args.rowCount - 1 - step;
			for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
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
						out.nearSide.push_back({.ring = convexHull(std::move(near)), .color = colorOf(shapes[piece.shape])});
					}
					if (args.keepFarSide) {
						if (std::vector<glm::vec2> away = facingPart(ring, -1.0F); away.size() >= 3) {
							out.farSide.push_back({.ring = convexHull(std::move(away)), .color = colorOf(shapes[piece.shape])});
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
					if (start.row < args.firstRow || start.row >= lastRow) {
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
