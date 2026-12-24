#include "ChunkPicture.h"

#include <world/globe/GroundAmounts.h>
#include <world/globe/GroundMesh.h>
#include <world/globe/RowLattice.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <numbers>
#include <optional>

namespace worldview::globe {

	using world::globe::ChunkGround;
	using world::globe::MeshPoint;
	using world::globe::MeshWindow;

	namespace {

		constexpr double	  kSquareMeters = 2.0;
		constexpr std::size_t kGrounds = world::globe::kGroundSurfaces.size();

		// No point of a triangle of the mesh is further than this from the triangle's furthest corner.
		constexpr double kTriangleMeters = 1.45;

		glm::dvec2 flatOf(const geometry::globe::Frame& frame, double radius, const glm::dvec3& spot) {
			const double scale = radius / glm::dot(spot, frame.up());
			return {glm::dot(spot, frame.east()) * scale, glm::dot(spot, frame.south()) * scale};
		}

		// A triangle's area over the sum of its squared sides, below 0 for one that is turned over.
		double widthOf(const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c, double turn) {
			const glm::dvec2 first = b - a;
			const glm::dvec2 second = c - b;
			const glm::dvec2 third = a - c;
			return turn * (first.x * second.y - first.y * second.x) /
				   (glm::dot(first, first) + glm::dot(second, second) + glm::dot(third, third));
		}

		// The triangles that fill a polygon of a few corners with the thinnest of them as wide as can be, found for every run of
		// its corners from the short runs up. `corners` are numbers into `at`, and `turn` is 1 or -1 for the polygon's way round.
		template <typename Triangle>
		void fill(const std::vector<std::size_t>& corners, const std::vector<glm::dvec2>& at, double turn, const Triangle& triangle) {
			struct Run {
				double		thinnest = std::numeric_limits<double>::max();
				std::size_t tip = 0;
			};
			const std::size_t count = corners.size();
			std::vector<Run>  runs(count * count);
			for (std::size_t length = 2; length < count; ++length) {
				for (std::size_t from = 0; from + length < count; ++from) {
					const std::size_t to = from + length;
					Run				  best{.thinnest = std::numeric_limits<double>::lowest()};
					for (std::size_t tip = from + 1; tip < to; ++tip) {
						const double width = widthOf(at[corners[from]], at[corners[tip]], at[corners[to]], turn);
						const double thinnest = std::min({width, runs[from * count + tip].thinnest, runs[tip * count + to].thinnest});
						best = thinnest > best.thinnest ? Run{.thinnest = thinnest, .tip = tip} : best;
					}
					runs[from * count + to] = best;
				}
			}
			const auto cut = [&](const auto& self, std::size_t from, std::size_t to) -> void {
				if (to - from < 2) {
					return;
				}
				const std::size_t tip = runs[from * count + to].tip;
				triangle(corners[from], corners[tip], corners[to]);
				self(self, from, tip);
				self(self, tip, to);
			};
			cut(cut, 0, count - 1);
		}

		// A rim that takes in every mesh point of the border, round a coarser fan, so that few triangles are thin. A border goes up
		// to a metre aside in a row, so a rim of plain fans would fold over itself.
		void outline(const std::vector<glm::dvec2>& border, ChunkPicture& out) {
			constexpr std::size_t kStride = 8;
			constexpr double	  kRimMeters = 4.0;
			const std::size_t	  count = border.size();
			const std::size_t	  spokes = (count + kStride - 1) / kStride;
			out.corners.reserve(count + spokes + 1);
			for (std::size_t i = 0; i < count; ++i) {
				// The border runs counter-clockwise seen from above, which has the outside on its right.
				const glm::dvec2 along = glm::normalize(border[(i + 1) % count] - border[(i + count - 1) % count]);
				out.corners.push_back({.flat = glm::vec2(border[i]), .outward = glm::vec2(-along.y, along.x)});
			}
			std::vector<glm::dvec2> flat = border;
			for (std::size_t spoke = 0; spoke < spokes; ++spoke) {
				const glm::dvec2& at = border[spoke * kStride];
				flat.push_back(at * (1.0 - kRimMeters / glm::length(at)));
				out.corners.push_back({.flat = glm::vec2(flat.back())});
			}
			out.corners.push_back({});
			const auto middle = static_cast<std::uint16_t>(count + spokes);
			const auto triangle = [&](std::size_t a, std::size_t b, std::size_t c) {
				out.triangles.insert(
					out.triangles.end(), {static_cast<std::uint16_t>(a), static_cast<std::uint16_t>(b), static_cast<std::uint16_t>(c)}
				);
			};
			const double turn = border[0].x * border[1].y - border[0].y * border[1].x > 0.0 ? 1.0 : -1.0;
			for (std::size_t spoke = 0; spoke < spokes; ++spoke) {
				const std::size_t		 inner = count + spoke;
				const std::size_t		 nextInner = count + (spoke + 1) % spokes;
				const std::size_t		 last = std::min((spoke + 1) * kStride, count);
				std::vector<std::size_t> strip;
				for (std::size_t i = spoke * kStride; i <= last; ++i) {
					strip.push_back(i % count);
				}
				strip.insert(strip.end(), {nextInner, inner});
				fill(strip, flat, turn, triangle);
				triangle(inner, nextInner, middle);
			}
		}

		struct Nearest {
			std::uint8_t here = 0;
			std::uint8_t other = 0;
			std::uint8_t amount = 255;
		};

		Nearest nearestGrounds(const std::uint8_t* amounts) {
			Nearest out;
			for (std::size_t i = 1; i < kGrounds; ++i) {
				if (amounts[i] > amounts[out.here]) {
					out.here = static_cast<std::uint8_t>(i);
				}
			}
			out.other = out.here == 0 ? 1 : 0;
			for (std::size_t i = 0; i < kGrounds; ++i) {
				if (i != out.here && amounts[i] > amounts[out.other]) {
					out.other = static_cast<std::uint8_t>(i);
				}
			}
			out.amount = amounts[out.here];
			return out;
		}

		void meshRows(const ChunkPictureArgs& args, const geometry::globe::Frame& frame, ChunkPicture& out) {
			const auto&		   mesh = args.chunks.mesh();
			const auto&		   lattice = mesh.rows();
			const MeshWindow&  window = args.ground.points;
			const std::int64_t first = window.firstRow();
			const std::int64_t last = window.lastRow();
			const auto		   rowCount = static_cast<std::size_t>(last - first + 1);
			const std::int64_t middleRow = (first + last) / 2;
			const std::int32_t chunksInBand = args.chunks.chunksIn(args.ground.name.band);
			const auto		   middlePoints = lattice.pointsIn(middleRow);
			const std::int64_t middleIndex = world::globe::Meridian{
				.part = 2 * std::int64_t{args.ground.name.number} + 1, .whole = 2 * std::int64_t{chunksInBand}
			}.nearestPoint(middlePoints);
			const world::globe::Meridian meridian{.part = middleIndex, .whole = middlePoints};

			struct Row {
				std::int64_t middle = 0; // the column of the point nearest the meridian, from the run's west end
				glm::vec2	 line{0.0F};
			};
			std::vector<Row> lines(rowCount);
			std::int64_t	 west = 0;
			std::int64_t	 east = 0;
			for (std::size_t i = 0; i < rowCount; ++i) {
				const MeshWindow::Run& run = window.run(first + static_cast<std::int64_t>(i));
				lines[i].middle = run.points == 1 ? 0 : run.within(meridian.nearestPoint(run.points));
				west = std::max(west, lines[i].middle);
				east = std::max(east, run.count - 1 - lines[i].middle);
			}
			// One column more on each side, for the hair's breadth that is drawn past the border.
			const std::int64_t middleColumn = west + 1;
			out.pointsSize = {static_cast<int>(west + east + 3), static_cast<int>(rowCount)};
			out.points.resize(static_cast<std::size_t>(out.pointsSize.x) * rowCount);

			for (std::size_t i = 0; i < rowCount; ++i) {
				const MeshWindow::Run& run = window.run(first + static_cast<std::int64_t>(i));
				if (run.points == 1) {
					lines[i].line = {static_cast<float>(middleColumn), -1.0F};
				} else {
					// The meridian's own place in the row, whole points and the rest, in whole numbers until the end.
					const std::int64_t whole = meridian.nearestPoint(run.points);
					const double	   rest =
						static_cast<double>(meridian.part * run.points - whole * meridian.whole) / static_cast<double>(meridian.whole);
					lines[i].line = {
						static_cast<float>(static_cast<double>(middleColumn) + rest),
						static_cast<float>(static_cast<double>(run.points) / (2.0 * std::numbers::pi))
					};
				}
				for (std::int64_t column = 0; column < out.pointsSize.x; ++column) {
					const std::int64_t point = std::clamp<std::int64_t>(column - middleColumn + lines[i].middle, 0, run.count - 1);
					const Nearest nearest = nearestGrounds(&args.ground.amounts[(run.offset + static_cast<std::size_t>(point)) * kGrounds]);
					out.points[i * static_cast<std::size_t>(out.pointsSize.x) + static_cast<std::size_t>(column)] =
						packGround(nearest.here, nearest.other, nearest.amount);
				}
			}
			out.rows.reserve(rowCount - 1);
			for (std::size_t i = 0; i + 1 < rowCount; ++i) {
				out.rows.emplace_back(lines[i].line, lines[i + 1].line);
			}

			out.firstStripMeters = static_cast<float>(lattice.northMeters(first + 1) - lattice.northMeters(first));
			out.lastStripMeters = static_cast<float>(lattice.northMeters(last) - lattice.northMeters(last - 1));
			// Rows are a metre apart but for the poles, which the strips' own heights see to.
			const double north =
				std::atan2(frame.up().z, std::sqrt(frame.up().x * frame.up().x + frame.up().y * frame.up().y)) * lattice.radiusMeters();
			out.originRow = static_cast<float>(north - lattice.northMeters(middleRow) + static_cast<double>(middleRow - first));
		}

		FlatSquares squaresOver(const std::vector<glm::dvec2>& border) {
			glm::dvec2 low = border.front();
			glm::dvec2 high = border.front();
			for (const glm::dvec2& at : border) {
				low = glm::min(low, at);
				high = glm::max(high, at);
			}
			low = glm::floor(low / kSquareMeters - 0.5);
			high = glm::ceil(high / kSquareMeters + 0.5);
			return {.origin = low * kSquareMeters, .metersPerSquare = kSquareMeters, .count = glm::i32vec2(high - low)};
		}

		// The squares whose middles are inside a closed border.
		std::vector<bool> coveredBy(const std::vector<glm::dvec2>& border, const FlatSquares& squares) {
			std::vector<std::vector<double>> crossings(static_cast<std::size_t>(squares.count.y));
			for (std::size_t i = 0; i < border.size(); ++i) {
				glm::dvec2 from = (border[i] - squares.origin) / squares.metersPerSquare - 0.5;
				glm::dvec2 to = (border[(i + 1) % border.size()] - squares.origin) / squares.metersPerSquare - 0.5;
				if (from.y > to.y) {
					std::swap(from, to);
				}
				for (int row = std::max(0, static_cast<int>(std::ceil(from.y))); row < std::min<double>(squares.count.y, to.y); ++row) {
					crossings[static_cast<std::size_t>(row)].push_back(std::lerp(from.x, to.x, (row - from.y) / (to.y - from.y)));
				}
			}
			std::vector<bool> out(squares.size(), false);
			for (int row = 0; row < squares.count.y; ++row) {
				std::vector<double>& along = crossings[static_cast<std::size_t>(row)];
				std::ranges::sort(along);
				for (std::size_t i = 0; i + 1 < along.size(); i += 2) {
					for (int column = std::max(0, static_cast<int>(std::ceil(along[i])));
						 column < squares.count.x && column <= along[i + 1];
						 ++column) {
						out[squares.at(column, row)] = true;
					}
				}
			}
			return out;
		}

		// The one ground of each square, or kEdgeNear.
		std::vector<std::uint8_t>
		groundOfSquares(const ChunkPictureArgs& args, const geometry::globe::Frame& frame, const FlatSquares& squares) {
			constexpr std::uint8_t	  kNothing = 255;
			std::vector<std::uint8_t> out(squares.size(), kNothing);
			const auto&				  mesh = args.chunks.mesh();
			const double			  radius = mesh.rows().radiusMeters();
			const MeshWindow&		  window = args.ground.points;
			const auto				  squareAt = [&](double meters, double origin, int count) {
				   return std::clamp(static_cast<int>(std::floor((meters - origin) / squares.metersPerSquare)), 0, count - 1);
			};
			for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
				const auto line = mesh.row(row);
				window.eachIn(row, [&](std::int64_t index, double, std::size_t number) {
					const Nearest	   nearest = nearestGrounds(&args.ground.amounts[number * kGrounds]);
					const bool		   edge = world::globe::metersOf(nearest.amount) < kEdgeReachMeters;
					const std::uint8_t ground = edge ? kEdgeNear : nearest.here;
					const glm::dvec2   at = flatOf(frame, radius, line.spot(index));
					const int		   lastColumn = squareAt(at.x + kTriangleMeters, squares.origin.x, squares.count.x);
					const int		   lastRow = squareAt(at.y + kTriangleMeters, squares.origin.y, squares.count.y);
					for (int j = squareAt(at.y - kTriangleMeters, squares.origin.y, squares.count.y); j <= lastRow; ++j) {
						for (int i = squareAt(at.x - kTriangleMeters, squares.origin.x, squares.count.x); i <= lastColumn; ++i) {
							std::uint8_t& square = out[squares.at(i, j)];
							square = square == kNothing || square == ground ? ground : kEdgeNear;
						}
					}
				});
			}
			std::ranges::replace(out, kNothing, kEdgeNear);
			return out;
		}

		std::uint8_t unitByte(float share) {
			return static_cast<std::uint8_t>(std::lround(std::clamp(share, 0.0F, 1.0F) * 255.0F));
		}

		// Today's GroundMacro and forest floor, their noises read from the globe instead of a sheet.
		std::vector<glm::u8vec4> tintsOver(const ChunkPictureArgs& args, const geometry::globe::Frame& frame, const FlatSquares& squares) {
			const double radius = args.chunks.mesh().rows().radiusMeters();
			const auto	 seed = static_cast<std::uint32_t>(args.planet.world().params.seed ^ args.planet.world().params.seed >> 32U);
			const auto	 noise = [&](double waveMeters, std::uint32_t salt) {
				  return LatticeNoise({
					  .radiusMeters = radius,
					  .waveMeters = waveMeters,
					  .seed = seed ^ salt,
					  .frame = frame,
					  .reachMeters = glm::length(glm::dvec2(squares.count)) * squares.metersPerSquare + 150.0,
				  });
			};
			const LatticeNoise coarse = noise(36.0, 0x3AC20001U);
			const LatticeNoise mixed = noise(14.0, 0x3AC20002U);
			const LatticeNoise mid = noise(10.0, 0x3AC20003U);
			const LatticeNoise fine = noise(6.0, 0x3AC20004U);
			const LatticeNoise groveBend = noise(world::grove::kFeatureMeters / 0.6, 0x6A0F0001U);
			const LatticeNoise grove = noise(world::grove::kFeatureMeters, 0x6A0F0002U);
			const LatticeNoise groveFine = noise(world::grove::kFeatureMeters / 2.1, 0x6A0F0003U);
			const LatticeNoise gap = noise(world::grove::kGapFeatureMeters, 0x6A0F0004U);
			const LatticeNoise gapFine = noise(world::grove::kGapFeatureMeters / 2.1, 0x6A0F0005U);

			// The share of tree cover changes over hundreds of metres.
			constexpr int	   kCoverStride = 16;
			const glm::i32vec2 size = squares.count + 1;
			const glm::i32vec2 coverSize = (size - 1) / kCoverStride + 2;
			std::vector<float> cover;
			cover.reserve(static_cast<std::size_t>(coverSize.x) * static_cast<std::size_t>(coverSize.y));
			const auto spotOf = [&](const glm::dvec2& flat) {
				return glm::normalize(frame.up() * radius + frame.east() * flat.x + frame.south() * flat.y);
			};
			for (int row = 0; row < coverSize.y; ++row) {
				for (int column = 0; column < coverSize.x; ++column) {
					float sum = 0.0F;
					for (const worldgen::globe::BiomeShare& entry :
						 args.planet.at(spotOf(squares.origin + glm::dvec2{column, row} * (kCoverStride * squares.metersPerSquare)))
							 .all()) {
						sum += entry.share * args.canopy.at(entry.biome);
					}
					cover.push_back(sum);
				}
			}
			const auto coverAt = [&](int column, int row) {
				const int	i = column / kCoverStride;
				const int	j = row / kCoverStride;
				const float u = static_cast<float>(column % kCoverStride) / kCoverStride;
				const float v = static_cast<float>(row % kCoverStride) / kCoverStride;
				const auto	at = [&](int x, int y) {
					 return cover[static_cast<std::size_t>(y * coverSize.x + x)];
				};
				return std::lerp(std::lerp(at(i, j), at(i + 1, j), u), std::lerp(at(i, j + 1), at(i + 1, j + 1), u), v);
			};

			const glm::dmat2x3 axes(frame.east(), frame.south());
			const auto		   floorAt = [&](const glm::dvec2& flat, float covered) {
				if (covered <= 0.0F) {
					return 0.0F;
				}
				namespace groves = world::grove;
				// Bent on the planet's axes, so that every chunk bends it alike.
				const glm::dvec2 bend = (glm::dvec3(groveBend.at(flat)) - 0.5) * axes * (1.1 * groves::kFeatureMeters);
				const float		 stand = 0.65F * grove.at(flat + bend).x + 0.35F * groveFine.at(flat).x;
				const float		 edge = groves::smooth01(groves::kFloorEdgeLo, groves::kFloorEdgeHi, stand);
				if (edge <= 0.0F) {
					return 0.0F;
				}
				const float open =
					groves::smooth01(groves::kGapBandLo, groves::kGapBandHi, 0.65F * gap.at(flat).x + 0.35F * gapFine.at(flat).x);
				return covered * edge * std::lerp(groves::kFloorLoose, 1.0F, groves::gladeWeight(stand)) *
					   std::lerp(groves::kFloorInGap, 1.0F, open);
			};

			std::vector<glm::u8vec4> out;
			out.reserve(static_cast<std::size_t>(size.x) * static_cast<std::size_t>(size.y));
			for (int row = 0; row < size.y; ++row) {
				for (int column = 0; column < size.x; ++column) {
					const glm::dvec2 flat = squares.origin + glm::dvec2{column, row} * squares.metersPerSquare;
					const float		 lush = 0.65F * coarse.at(flat).x + 0.35F * mixed.at(flat).x;
					out.emplace_back(
						unitByte(0.5F + 1.2F * (lush - 0.5F)),
						unitByte(mid.at(flat).x),
						unitByte(fine.at(flat).x),
						unitByte(floorAt(flat, coverAt(column, row)))
					);
				}
			}
			return out;
		}

	} // namespace

	std::uint16_t packGround(std::size_t here, std::size_t other, std::uint8_t amount) {
		assert(here < 16 && other < 16 && amount >= 128);
		return static_cast<std::uint16_t>(here | other << 4U | static_cast<std::size_t>(amount - 128) << 8U);
	}

	std::size_t ChunkPicture::bytes() const {
		return corners.size() * sizeof(Corner) + triangles.size() * sizeof(std::uint16_t) + points.size() * sizeof(std::uint16_t) +
			   rows.size() * sizeof(glm::vec4) + squares.size() + tints.size() * sizeof(glm::u8vec4) + shore.bytes();
	}

	ChunkPicture makeChunkPicture(const ChunkPictureArgs& args) {
		const auto&					 mesh = args.chunks.mesh();
		const geometry::globe::Frame frame = args.chunks.frame(args.ground.name);
		ChunkPicture				 out;
		out.name = args.ground.name;
		out.up = frame.up();
		out.east = frame.east();
		out.south = frame.south();
		out.radiusMeters = mesh.rows().radiusMeters();

		std::vector<glm::dvec2> border;
		for (const MeshPoint& point : args.chunks.border(args.ground.name)) {
			border.push_back(flatOf(frame, out.radiusMeters, mesh.row(point.row).spot(point.index)));
			out.reachMeters = std::max(out.reachMeters, glm::length(border.back()));
		}
		outline(border, out);

		const GlobeLattice lattice(out.radiusMeters, kGroundCellMeters);
		out.latticeSteps = lattice.steps();
		out.faces = lattice.facesNear(frame, out.reachMeters);
		meshRows(args, frame, out);

		out.mask = squaresOver(border);
		out.squares = groundOfSquares(args, frame, out.mask);
		out.tints = tintsOver(args, frame, out.mask);
		out.shore = makeShorePicture(
			{.chunks = args.chunks,
			 .planet = args.planet,
			 .ground = args.ground,
			 .neighbours = args.neighbours,
			 .rivers = args.rivers,
			 .frame = frame,
			 .mask = out.mask,
			 .covered = coveredBy(border, out.mask)}
		);
		for (std::size_t i = 0; i < out.squares.size(); ++i) {
			out.squares[i] = packSquare(out.squares[i], out.shore.water[i]);
		}
		return out;
	}

} // namespace worldview::globe
