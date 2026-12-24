#include "assets/figure/FigureCloth.h"

#include "assets/ConvexFill.h"
#include "assets/PartsAsset.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

namespace assets {

	namespace {

		// The surface's slope at a corner is taken over this share of the template's width, and down over this share of
		// the row it is the corner of.
		constexpr float kSlopeAcross = 0.01F;
		constexpr float kSlopeDown = 0.2F;
		constexpr float kLeastFacing = 0.01F;
		// How much of a full row beside a bare one keeps its skin.
		constexpr float kBesideBare = 0.25F;
		// A shape's row is painted whole when its pieces cover this share of the shape round them.
		constexpr float kWholeRow = 0.9F;
		// A joined shape goes without a corner that holds less than this share of it.
		constexpr float kLeastCorner = 0.01F;
		// View metres: two pieces this near each other touch.
		constexpr float kTouching = 1.0e-4F;

		/// A place on the cloth as the viewer has it.
		struct Seen {
			glm::vec2 at{0.0F};
			float	  facing = 0.0F; ///< above 0 toward the viewer
		};

		Seen between(const Seen& from, const Seen& to, float share) {
			return {.at = glm::mix(from.at, to.at, share), .facing = std::lerp(from.facing, to.facing, share)};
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

		/// The cuts on one grid: two garments' can differ when the garments fit different figures, and their cells are
		/// then not each other's.
		std::vector<WornCut> onGrid(std::span<const WornCut> cuts, const ClothGrid& grid) {
			std::vector<WornCut> alike;
			std::ranges::copy_if(cuts, std::back_inserter(alike), [&](const WornCut& cut) { return cut.cut->grid == grid; });
			return alike;
		}

	} // namespace

	CoveredCells coveredCells(const WornCut& inner, std::span<const WornCut> over) {
		const ClothGrid& grid = inner.cut->grid;
		const size_t	 across = grid.columnCount();
		const size_t	 rows = grid.rowCount();
		const std::vector<WornCut> alike = onGrid(over, grid);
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
						std::ranges::any_of(alike, [&](const WornCut& outer) { return hides(outer, row, round); }) ? 1 : 0;
				}
			}
		}
		return covered;
	}

	CoveredCells clothedCells(const WornCut& one, std::span<const WornCut> others) {
		const ClothGrid& grid = one.cut->grid;
		const size_t	 across = grid.columnCount();
		CoveredCells	 clothed;
		for (std::vector<uint8_t>& side : clothed) {
			side.assign(grid.rowCount() * across, 0);
		}
		for (const WornCut& other : onGrid(others, grid)) {
			for (size_t side = 0; side < clothed.size(); ++side) {
				for (const ClothPiece& piece : other.cut->sides[side].pieces) {
					clothed[side][grid.cell(piece.row, other.mirrored != one.mirrored ? across - 1 - piece.column : piece.column)] = 1;
				}
			}
		}
		return clothed;
	}

	std::vector<BareSpan> bareSpans(std::span<const WornCut> all) {
		if (all.empty()) {
			return {};
		}
		const ClothGrid&  grid = all.front().cut->grid;
		const std::vector<WornCut> worn = onGrid(all, grid);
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

	namespace {

		/// The corners of the rows asked for, as the viewer has them.
		class SeenCorners {
		  public:
			explicit SeenCorners(const ClothWrapArgs& newArgs)
				: args(newArgs),
				  ray(viewRay(newArgs.view)),
				  stride(newArgs.cut.grid.columns.size()),
				  stepAcross(kSlopeAcross / 2.0F * (newArgs.cut.grid.columns.back() - newArgs.cut.grid.columns.front())) {
				for (size_t row = args.firstRow; row < args.firstRow + args.rowCount; ++row) {
					addRow(row);
				}
			}

			[[nodiscard]] Seen place(SlotSide side, size_t row, size_t column, glm::vec2 at) const {
				const ClothGrid&		 grid = args.cut.grid;
				const std::vector<Seen>& seen = corners[static_cast<size_t>(side)];
				const size_t			 corner = 2 * (row - args.firstRow) * stride + column;
				const float				 across = (at.x - grid.columns[column]) / (grid.columns[column + 1] - grid.columns[column]);
				const float				 down = (at.y - grid.rows[row]) / (grid.rows[row + 1] - grid.rows[row]);
				return between(between(seen[corner], seen[corner + 1], across), between(seen[corner + stride], seen[corner + stride + 1], across), down);
			}

			/// Whether a row's back is nearer the viewer than its front.
			[[nodiscard]] bool backNearer(size_t row) const { return backs[row - args.firstRow] != 0; }
			/// Whether the last row's bottom is nearer the viewer than the first's top.
			[[nodiscard]] bool bottomNearer() const { return endsApart >= 0.0F; }

		  private:
			/// The cloth between a row's top and bottom at one of the grid's columns, straight, as it is drawn.
			struct Fall {
				size_t	  side = 0;
				size_t	  top = 0; ///< of the side's corners; the bottom one is a stride on
				glm::vec3 across{0.0F};
				glm::vec3 down{0.0F};
			};

			[[nodiscard]] float facing(glm::vec3 across, glm::vec3 down) const {
				const glm::vec3 outward = args.mirrored ? glm::cross(down, across) : glm::cross(across, down);
				const float		size = glm::length(outward);
				return size > 0.0F ? glm::dot(outward, ray) / size : 0.0F;
			}

			void addRow(size_t row) {
				falls.clear();
				std::array<float, 2> depths{};
				const float			 upper = args.cut.grid.rows[row];
				const float			 lower = args.cut.grid.rows[row + 1];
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
						const float x = args.cut.grid.columns[column];
						const auto	acrossAt = [&](float y) { return args.place(side, {x + stepAcross, y}) - args.place(side, {x - stepAcross, y}); };
						const glm::vec3 top = args.place(side, {x, upper});
						const glm::vec3 bottom = args.place(side, {x, lower});
						const glm::vec3 acrossTop = acrossAt(upper + into / 2.0F);
						const glm::vec3 acrossBottom = acrossAt(lower - into / 2.0F);
						const float		topDepth = viewDepth(top, args.view);
						const float		bottomDepth = viewDepth(bottom, args.view);
						seen[first + column] = {
							.at = projectToView(top, args.view),
							.facing = facing(acrossTop, args.place(side, {x, upper + into}) - top),
						};
						seen[first + stride + column] = {
							.at = projectToView(bottom, args.view),
							.facing = facing(acrossBottom, bottom - args.place(side, {x, lower - into})),
						};
						depths[index] += topDepth + bottomDepth;
						falls.push_back({.side = index, .top = first + column, .across = acrossTop + acrossBottom, .down = bottom - top});
						endsApart += (row + 1 == args.firstRow + args.rowCount ? bottomDepth : 0.0F) - (row == args.firstRow ? topDepth : 0.0F);
					}
				}
				backs.push_back(depths[1] > depths[0] ? 1 : 0);
				glm::vec3 along{0.0F};
				for (const Fall& fall : falls) {
					along += fall.down;
				}
				for (const Fall& fall : falls) {
					// What is drawn between two corners is straight, so the straight line says which side of it is seen, and
					// their slopes only how far each is from turning. Cloth that runs against the rest of its row is the
					// fold at the inside of a bend, which is in under the cloth beside it. A ball has none.
					const bool	folded = !args.ball && glm::dot(fall.down, along) < 0.0F;
					const float sign = facing(fall.across, fall.down) > 0.0F && !folded ? 1.0F : -1.0F;
					for (const size_t corner : {fall.top, fall.top + stride}) {
						float& turned = corners[fall.side][corner].facing;
						turned = sign * std::max(sign * turned, kLeastFacing);
					}
				}
			}

			const ClothWrapArgs&			 args;
			glm::vec3						 ray;
			size_t							 stride;
			float							 stepAcross;
			std::array<std::vector<Seen>, 2> corners; ///< by side: each row's along its top, then along its bottom
			std::vector<Fall>				 falls;	  ///< of the row being added
			std::vector<uint8_t>			 backs;
			float							 endsApart = 0.0F;
		};

		/// Which way a face's cloth is turned, and what isn't drawn of it.
		struct FaceArgs {
			float				sign = 1.0F; ///< of the facing it keeps
			const CoveredCells* leftOut = nullptr;
		};

		bool isIn(const CoveredCells* cells, const ClothWrapArgs& args, SlotSide side, size_t row, size_t column) {
			return cells != nullptr && (*cells)[static_cast<size_t>(side)][args.cut.grid.cell(row, column)] != 0;
		}

		/// Whether a ring turns the same way at every corner.
		bool isConvex(std::span<const glm::vec2> ring) {
			bool left = true;
			bool right = true;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 before = ring[(i + 1) % ring.size()] - ring[i];
				const glm::vec2 after = ring[(i + 2) % ring.size()] - ring[(i + 1) % ring.size()];
				const float		turn = before.x * after.y - before.y * after.x;
				left = left && turn > 0.0F;
				right = right && turn < 0.0F;
			}
			return left || right;
		}

		/// Whether a corner of `ring` is on or inside a hull.
		bool touches(std::span<const glm::vec2> hull, std::span<const glm::vec2> ring) {
			const float turn = signedArea(hull) < 0.0F ? -1.0F : 1.0F;
			return std::ranges::any_of(ring, [&](glm::vec2 point) {
				for (size_t corner = 0; corner < hull.size(); ++corner) {
					const glm::vec2 edge = hull[(corner + 1) % hull.size()] - hull[corner];
					const glm::vec2 to = point - hull[corner];
					if (turn * (edge.x * to.y - edge.y * to.x) < -kTouching * glm::length(edge)) {
						return false;
					}
				}
				return true;
			});
		}

		/// Hulls round a shape's patches in a row, few of them, and none across a slit, or across a hollow whose mean
		/// depth (its area over the hull's length) is more than `hollow`, as under a hem that bends. Away from the
		/// shape's edge a hollow has the next row's cloth in it.
		void outlinePatches(std::span<const ClothPatch> patches, float hollow, std::vector<std::vector<glm::vec2>>& hulls) {
			struct Outline {
				std::vector<glm::vec2> hull;
				float				   cloth = 0.0F; ///< the area of the patches in it
				bool				   atEdge = false;
			};
			std::vector<Outline> outlines;
			for (const ClothPatch& patch : patches) {
				const float area = std::abs(signedArea(patch.ring));
				const bool	joined = std::ranges::any_of(outlines, [&](Outline& outline) {
					 if (!touches(outline.hull, patch.ring) && !touches(patch.ring, outline.hull)) {
						 return false;
					 }
					 std::vector<glm::vec2> both = outline.hull;
					 both.insert(both.end(), patch.ring.begin(), patch.ring.end());
					 both = convexHull(std::move(both));
					 float length = 0.0F;
					 for (const glm::vec2 corner : both) {
						 length = std::max(length, glm::distance(corner, both.front()));
					 }
					 const bool atEdge = outline.atEdge || patch.atEdge;
					 if (atEdge && std::abs(signedArea(both)) - outline.cloth - area > hollow * length) {
						 return false;
					 }
					 outline = {.hull = std::move(both), .cloth = outline.cloth + area, .atEdge = atEdge};
					 return true;
				 });
				if (!joined) {
					outlines.push_back({.hull = patch.ring, .cloth = area, .atEdge = patch.atEdge});
				}
			}
			for (Outline& outline : outlines) {
				hulls.push_back(std::move(outline.hull));
			}
		}

		/// One drawing's pieces in one row, painted shape by shape.
		void wrapRow(
			const ClothWrapArgs& args, const FaceArgs& face, const SeenCorners& corners, SlotSide side, std::span<const ClothPiece* const> pieces, ClothFace& out
		) {
			std::vector<Seen>	   ring;
			std::vector<glm::vec2> part;
			// Bent, a convex piece can be a little dented.
			const auto addPart = [&](const ClothShape& shape, uint32_t index, bool atEdge) {
				keptPart(std::span<const Seen>(ring), &Seen::at, [&](const Seen& corner) { return face.sign * corner.facing; }, part);
				if (part.size() < 3) {
					return;
				}
				std::vector<glm::vec2> whole = isConvex(part) ? part : convexHull(part);
				if (whole.size() < 3) {
					return;
				}
				const cedar::Color color = shape.color.garmentColor.has_value() ? args.colors[*shape.color.garmentColor] : shape.color.fixed;
				out.patches.push_back({.ring = std::move(whole), .color = color, .big = shape.big, .stroke = shape.stroke, .shape = index, .atEdge = atEdge});
			};
			for (size_t first = 0; first < pieces.size();) {
				const uint32_t	  index = pieces[first]->shape;
				const ClothShape& shape = args.cut.sides[static_cast<size_t>(side)].shapes[index];
				const size_t	  firstPatch = out.patches.size();
				size_t			  end = first;
				for (; end < pieces.size() && pieces[end]->shape == index; ++end) {
					if (isIn(face.leftOut, args, side, pieces[end]->row, pieces[end]->column)) {
						continue;
					}
					ring.clear();
					for (const glm::vec2 corner : pieces[end]->ring) {
						ring.push_back(corners.place(side, pieces[end]->row, pieces[end]->column, corner));
					}
					addPart(shape, index, pieces[end]->atEdge);
				}
				first = end;
				const std::span<const ClothPatch> patches = std::span<const ClothPatch>(out.patches).subspan(firstPatch);
				if (shape.big) {
					outlinePatches(patches, args.hollow, out.hulls);
				}
				// A stroke's pieces lie over each other, so their areas don't say how much of a row it covers.
				if (args.joined == JoinedPatches::None || shape.stroke || patches.size() < 2) {
					continue;
				}
				std::vector<glm::vec2> all;
				float				   area = 0.0F;
				for (const ClothPatch& patch : patches) {
					all.insert(all.end(), patch.ring.begin(), patch.ring.end());
					area += std::abs(signedArea(patch.ring));
				}
				std::vector<glm::vec2> hull = convexHull(std::move(all));
				if (area >= kWholeRow * std::abs(signedArea(hull))) {
					out.patches[firstPatch].ring = std::move(hull);
					out.patches.resize(firstPatch + 1);
				}
			}
		}

		/// The runs of a drawn edge that are on a face.
		void wrapLine(const ClothWrapArgs& args, const FaceArgs& face, const SeenCorners& corners, SlotSide side, const ClothLine& line, ClothFace& out) {
			std::vector<glm::vec2> run;
			const auto			   closeRun = [&] {
				if (run.size() > 1) {
					out.lines.push_back(std::move(run));
				}
				run.clear();
			};
			for (size_t index = 0; index + 1 < line.points.size(); ++index) {
				const ClothLine::Point& start = line.points[index];
				if (start.row < args.firstRow || start.row >= args.firstRow + args.rowCount || isIn(face.leftOut, args, side, start.row, start.column) ||
					isIn(args.linesLeftOut, args, side, start.row, start.column)) {
					closeRun();
					continue;
				}
				Seen from = corners.place(side, start.row, start.column, start.at);
				Seen to = corners.place(side, start.row, start.column, line.points[index + 1].at);
				from.facing *= face.sign;
				to.facing *= face.sign;
				if (from.facing <= 0.0F) {
					closeRun();
					if (to.facing <= 0.0F) {
						continue;
					}
				}
				const bool	leaves = to.facing <= 0.0F;
				const float turn = from.facing != to.facing ? from.facing / (from.facing - to.facing) : 0.0F;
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

		/// Drops the corners of a convex ring that hold next to none of it, the least first.
		void dropSmallCorners(std::vector<glm::vec2>& ring) {
			const float least = kLeastCorner * std::abs(signedArea(ring));
			while (ring.size() > 3) {
				size_t smallest = 0;
				float  held = least;
				for (size_t corner = 0; corner < ring.size(); ++corner) {
					const std::array around = {ring[(corner + ring.size() - 1) % ring.size()], ring[corner], ring[(corner + 1) % ring.size()]};
					if (const float area = std::abs(signedArea(around)); area < held) {
						held = area;
						smallest = corner;
					}
				}
				if (held >= least) {
					return;
				}
				ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(smallest));
			}
		}

		/// Whether two convex rings have no more than an edge in common.
		bool apart(std::span<const glm::vec2> one, std::span<const glm::vec2> other) {
			const auto pastAnEdge = [](std::span<const glm::vec2> ring, std::span<const glm::vec2> points) {
				const float turn = signedArea(ring) < 0.0F ? -1.0F : 1.0F;
				for (size_t corner = 0; corner < ring.size(); ++corner) {
					const glm::vec2 edge = ring[(corner + 1) % ring.size()] - ring[corner];
					const float		slack = kTouching * glm::length(edge);
					if (std::ranges::all_of(points, [&](glm::vec2 point) {
							const glm::vec2 to = point - ring[corner];
							return turn * (edge.x * to.y - edge.y * to.x) <= slack;
						})) {
						return true;
					}
				}
				return false;
			};
			return pastAnEdge(one, other) || pastAnEdge(other, one);
		}

		/// Joins patches of one colour, over the rows and the two sides, where that stays about convex. The later one goes
		/// down to the earlier one's place, so it never passes another colour that it covers.
		void joinPatches(std::vector<ClothPatch>& patches) {
			struct Joined {
				ClothPatch patch;
				float	   area = 0.0F; ///< of the cloth in it, no more than its ring's
			};
			std::vector<Joined> all;
			for (ClothPatch& patch : patches) {
				const float area = std::abs(signedArea(patch.ring));
				all.push_back({.patch = std::move(patch), .area = area});
			}
			std::vector<glm::vec2> both;
			// Puts a patch into one under it that it can be joined with.
			const auto sinks = [&](size_t from) {
				const Joined& next = all[from];
				for (size_t under = from; under > 0 && !next.patch.stroke;) {
					Joined&	   other = all[--under];
					const bool alike = !other.patch.stroke && other.patch.color.r == next.patch.color.r && other.patch.color.g == next.patch.color.g &&
									   other.patch.color.b == next.patch.color.b;
					if (!alike) {
						if (!apart(other.patch.ring, next.patch.ring)) {
							return false;
						}
						continue;
					}
					both = other.patch.ring;
					both.insert(both.end(), next.patch.ring.begin(), next.patch.ring.end());
					both = convexHull(std::move(both));
					if (other.area + next.area >= kWholeRow * std::abs(signedArea(both))) {
						other.patch.ring = both;
						// Cloth over cloth counts once, or a gap beside it would pass for covered.
						other.area = std::min(other.area + next.area, std::abs(signedArea(both)));
						all.erase(all.begin() + static_cast<std::ptrdiff_t>(from));
						return true;
					}
				}
				return false;
			};
			// What was joined can take in more than its halves could.
			for (size_t before = all.size() + 1; all.size() < before;) {
				before = all.size();
				for (size_t from = 1; from < all.size();) {
					from += sinks(from) ? 0 : 1;
				}
			}
			patches.clear();
			for (Joined& entry : all) {
				dropSmallCorners(entry.patch.ring);
				patches.push_back(std::move(entry.patch));
			}
		}

	} // namespace

	WrappedCloth wrapCloth(const ClothWrapArgs& args) {
		constexpr std::array kSides = {SlotSide::Front, SlotSide::Back};
		const SeenCorners	 corners(args);

		std::array<std::vector<std::vector<const ClothPiece*>>, 2> byRow;
		for (const SlotSide side : kSides) {
			byRow[static_cast<size_t>(side)].resize(args.rowCount);
			for (const ClothPiece& piece : args.cut.sides[static_cast<size_t>(side)].pieces) {
				if (piece.row >= args.firstRow && piece.row < args.firstRow + args.rowCount) {
					byRow[static_cast<size_t>(side)][piece.row - args.firstRow].push_back(&piece);
				}
			}
		}
		const auto wrapFace = [&](const FaceArgs& face, ClothFace& out) {
			// Rows are painted from the far end of the cloth to the near one.
			for (size_t step = 0; step < args.rowCount; ++step) {
				const size_t row = corners.bottomNearer() ? step : args.rowCount - 1 - step;
				// The nearer side last: at a sharp bend a little of the other can face the viewer from inside it.
				const bool backLast = corners.backNearer(args.firstRow + row);
				for (const SlotSide side : {backLast ? SlotSide::Front : SlotSide::Back, backLast ? SlotSide::Back : SlotSide::Front}) {
					wrapRow(args, face, corners, side, byRow[static_cast<size_t>(side)][row], out);
				}
			}
			if (args.joined == JoinedPatches::All) {
				joinPatches(out.patches);
			}
			std::erase_if(out.hulls, [](const std::vector<glm::vec2>& hull) { return hull.size() < 3; });
			for (const SlotSide side : kSides) {
				for (const ClothLine& line : args.cut.sides[static_cast<size_t>(side)].lines) {
					wrapLine(args, face, corners, side, line, out);
				}
			}
		};
		WrappedCloth out;
		wrapFace({.sign = 1.0F, .leftOut = args.leftOut}, out.nearSide);
		if (args.keepFarSide) {
			wrapFace({.sign = -1.0F}, out.farSide);
		}
		return out;
	}

} // namespace assets
