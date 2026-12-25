#include "ChunkPicture.h"

#include <world/globe/GroundAmounts.h>
#include <world/globe/GroundMesh.h>
#include <world/globe/Groves.h>
#include <world/globe/RowLattice.h>

#include <glm/geometric.hpp>
#include <math/DeterministicMath.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>
#include <span>
#include <stdexcept>
#include <utility>

namespace worldview::globe {

	using world::globe::ChunkGround;
	using world::globe::MeshPoint;
	using world::globe::MeshWindow;

	namespace {

		constexpr double	  kSquareMeters = 2.0;
		constexpr std::size_t kGrounds = world::globe::kGroundSurfaces.size();

		// No point of a triangle of the mesh is further than this from the triangle's furthest corner.
		constexpr double kTriangleMeters = 1.45;

		inline glm::dvec2 flatOf(const geometry::globe::Frame& frame, double radius, const glm::dvec3& spot) {
			const double scale = radius / glm::dot(spot, frame.up());
			return {glm::dot(spot, frame.east()) * scale, glm::dot(spot, frame.south()) * scale};
		}

		// A triangle's area over the sum of its squared sides, below 0 for one that is turned over. The right way round is
		// counter-clockwise seen from above, and y runs south.
		double widthOf(const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c) {
			const glm::dvec2 first = b - a;
			const glm::dvec2 second = c - b;
			const glm::dvec2 third = a - c;
			return (first.y * second.x - first.x * second.y) / (glm::dot(first, first) + glm::dot(second, second) + glm::dot(third, third));
		}

		// The triangles that fill a polygon of a few corners with the thinnest of them as wide as can be, found for every run of
		// its corners from the short runs up. `corners` are numbers into `at`. Answers how wide the thinnest is.
		template <typename Triangle>
		double fill(const std::vector<std::size_t>& corners, const std::vector<glm::dvec2>& at, const Triangle& triangle) {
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
						const double width = widthOf(at[corners[from]], at[corners[tip]], at[corners[to]]);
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
			return runs[count - 1].thinnest;
		}

		// By packGround, of the bytes of a point's amounts. One ground is here, with 128 or more, and what it has and what the
		// nearest other has add up to 255 (GroundAmounts.h).
		std::uint16_t nearestGrounds(const std::uint8_t* amounts) {
			constexpr std::uint64_t kLowBits = 0x0101010101010101U;
			constexpr std::uint64_t kHighBits = 0x8080808080808080U;
			static_assert(kGrounds == 9 && std::endian::native == std::endian::little);
			std::uint64_t firstEight = 0;
			std::memcpy(&firstEight, amounts, sizeof(firstEight));
			// The number of the lowest byte marked, or the ninth where none is.
			const auto lowest = [](std::uint64_t marked) {
				return static_cast<std::size_t>(std::countr_zero(marked)) / 8U;
			};
			const std::size_t	here = lowest(firstEight & kHighBits);
			const std::uint8_t	amount = amounts[here];
			const std::uint64_t unlike = firstEight ^ (kLowBits * static_cast<std::uint8_t>(255 - amount));
			const std::size_t	other = lowest((unlike - kLowBits) & ~unlike & kHighBits);
			assert(amounts[here] >= 128 && amounts[other] == 255 - amount);
			return packGround(here, other, amount);
		}

		// For each point of the chunk's window.
		std::vector<std::uint16_t> nearestGrounds(const ChunkGround& ground) {
			std::vector<std::uint16_t> out(ground.points.size());
			for (std::size_t number = 0; number < out.size(); ++number) {
				out[number] = nearestGrounds(&ground.amounts[number * kGrounds]);
			}
			return out;
		}

		void meshRows(
			const ChunkPictureArgs&			  args,
			const geometry::globe::Frame&	  frame,
			const std::vector<std::uint16_t>& nearest,
			ChunkPicture&					  out
		) {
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
				// A row's ends go on to the sheet's.
				const auto		   from = nearest.begin() + static_cast<std::ptrdiff_t>(run.offset);
				const auto		   to = out.points.begin() + static_cast<std::ptrdiff_t>(i) * out.pointsSize.x;
				const std::int64_t before = middleColumn - lines[i].middle;
				std::fill_n(to, before, *from);
				std::copy_n(from, run.count, to + before);
				std::fill(to + before + run.count, to + out.pointsSize.x, from[run.count - 1]);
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

		// Those that are so even where the border lies by a millimetre or two otherwise, as its places are rounded to one.
		std::vector<bool> surelyCoveredBy(const std::vector<glm::dvec2>& border, FlatSquares squares) {
			// Aside from the ways most borders run.
			constexpr glm::dvec2 kAside{0.01, 0.007};
			squares.origin += kAside;
			std::vector<bool> out = coveredBy(border, squares);
			squares.origin -= 2.0 * kAside;
			const std::vector<bool> other = coveredBy(border, squares);
			for (std::size_t square = 0; square < out.size(); ++square) {
				out[square] = out[square] && other[square];
			}
			return out;
		}

		// The one ground of each square, or kEdgeNear.
		std::vector<std::uint8_t> groundOfSquares(
			const ChunkPictureArgs&			  args,
			const geometry::globe::Frame&	  frame,
			const std::vector<std::uint16_t>& nearest,
			const FlatSquares&				  squares
		) {
			constexpr std::uint8_t	  kNothing = 255;
			std::vector<std::uint8_t> out(squares.size(), kNothing);
			const auto&				  mesh = args.chunks.mesh();
			const double			  radius = mesh.rows().radiusMeters();
			const MeshWindow&		  window = args.ground.points;

			// Some neighbouring points of a row with one ground, and as long as none goes past these, all their triangles reach
			// into the same rows of squares.
			struct Stretch {
				std::uint8_t ground = kNothing;
				double		 west = 0.0;
				double		 east = 0.0;
				int			 firstRow = 0;
				int			 lastRow = -1;
				double		 north = 0.0;
				double		 south = 0.0;
			};
			const auto squareAt = [](double meters, double origin) {
				return static_cast<int>(std::floor((meters - origin) / kSquareMeters));
			};
			const auto begin = [&](std::uint8_t ground, const glm::dvec2& at) {
				const double top = squares.origin.y;
				Stretch		 stretch{.ground = ground, .west = at.x, .east = at.x};
				stretch.firstRow = squareAt(at.y - kTriangleMeters, top);
				stretch.lastRow = squareAt(at.y + kTriangleMeters, top);
				stretch.north =
					top + std::max(stretch.firstRow * kSquareMeters + kTriangleMeters, stretch.lastRow * kSquareMeters - kTriangleMeters);
				stretch.south =
					top + kSquareMeters +
					std::min(stretch.firstRow * kSquareMeters + kTriangleMeters, stretch.lastRow * kSquareMeters - kTriangleMeters);
				return stretch;
			};
			const auto mark = [&](const Stretch& stretch) {
				const int first = std::max(squareAt(stretch.west - kTriangleMeters, squares.origin.x), 0);
				const int last = std::min(squareAt(stretch.east + kTriangleMeters, squares.origin.x), squares.count.x - 1);
				for (int row = std::max(stretch.firstRow, 0); row <= std::min(stretch.lastRow, squares.count.y - 1); ++row) {
					for (int column = first; column <= last; ++column) {
						std::uint8_t& square = out[squares.at(column, row)];
						square = square == kNothing || square == stretch.ground ? stretch.ground : kEdgeNear;
					}
				}
			};
			// Worked out for one point in so many and turned on from there, which is micrometres off at most.
			constexpr std::int64_t kTurned = 32;
			for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
				const MeshWindow::Run& run = window.run(row);
				const auto			   line = mesh.row(row);
				const double		   step = 2.0 * std::numbers::pi / static_cast<double>(run.points);
				const double		   cosine = foundation::det_math::cos(step);
				const double		   sine = foundation::det_math::sin(step);
				const std::uint16_t*   packed = nearest.data() + run.offset;
				Stretch				   stretch;
				for (std::int64_t from = 0; from < run.count; from += kTurned) {
					glm::dvec3	 spot = line.spot(run.first + from);
					const double upward = spot.z * frame.up().z;
					const double southward = spot.z * frame.south().z;
					for (std::int64_t i = from; i < std::min(from + kTurned, run.count); ++i) {
						const double	 scale = radius / (spot.x * frame.up().x + spot.y * frame.up().y + upward);
						const glm::dvec2 at{
							(spot.x * frame.east().x + spot.y * frame.east().y) * scale,
							(spot.x * frame.south().x + spot.y * frame.south().y + southward) * scale
						};
						const bool edge = world::globe::metersOf(static_cast<std::uint8_t>(128 + (packed[i] >> 8U))) < kEdgeReachMeters;
						const std::uint8_t ground = edge ? kEdgeNear : static_cast<std::uint8_t>(packed[i] & 15U);
						if (ground == stretch.ground && at.y >= stretch.north && at.y < stretch.south) {
							stretch.west = std::min(stretch.west, at.x);
							stretch.east = std::max(stretch.east, at.x);
						} else {
							mark(stretch);
							stretch = begin(ground, at);
						}
						spot = {spot.x * cosine - spot.y * sine, spot.x * sine + spot.y * cosine, spot.z};
					}
				}
				mark(stretch);
			}
			std::ranges::replace(out, kNothing, kEdgeNear);
			return out;
		}

		inline std::uint8_t unitByte(float share) {
			// The float below 0.5: with 0.5 itself what is a hair less would be rounded up twice.
			return static_cast<std::uint8_t>(std::clamp(share, 0.0F, 1.0F) * 255.0F + 0.49999997F);
		}

		// Today's GroundMacro and forest floor, their noises read from the globe instead of a sheet.
		std::vector<glm::u8vec4> tintsOver(const ChunkPictureArgs& args, const geometry::globe::Frame& frame, const FlatSquares& squares) {
			namespace groves = world::globe;
			const double radius = args.chunks.mesh().rows().radiusMeters();
			const auto	 noise = [&](double waveMeters, std::uint32_t salt, int turn = 0) {
				  return LatticeNoise({
					  .radiusMeters = radius,
					  .waveMeters = waveMeters,
					  .seed = groves::groveSeed(args.planet.world().params.seed, salt),
					  .frame = frame,
					  .reachMeters = glm::length(glm::dvec2(squares.count)) * squares.metersPerSquare + 150.0,
					  .turn = turn,
				  });
			};
			LatticeNoise coarse = noise(36.0, 0x3AC20001U);
			LatticeNoise mixed = noise(14.0, 0x3AC20002U);
			LatticeNoise mid = noise(10.0, 0x3AC20003U);
			LatticeNoise fine = noise(6.0, 0x3AC20004U);
			const auto	 waveOf = [&](const groves::GroveWave& wave) {
				  return noise(wave.meters, wave.salt, wave.turn);
			};
			const auto wavesOf = [&](std::span<const groves::GroveWave> waves) {
				std::vector<LatticeNoise> each;
				std::ranges::transform(waves, std::back_inserter(each), waveOf);
				return each;
			};
			LatticeNoise			  standBend = waveOf(groves::kStandBendWave);
			std::vector<LatticeNoise> stand = wavesOf(groves::kStandWaves);
			std::vector<LatticeNoise> standFine = wavesOf(groves::kStandFineWaves);
			std::vector<LatticeNoise> gap = wavesOf(groves::kGapWaves);
			std::vector<LatticeNoise> gapFine = wavesOf(groves::kGapFineWaves);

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
					float							   sum = 0.0F;
					const worldgen::globe::BiomeShares shares =
						args.planet.at(spotOf(squares.origin + glm::dvec2{column, row} * (kCoverStride * squares.metersPerSquare)));
					for (const worldgen::globe::BiomeShare& entry : shares.all()) {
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
				if (at(i, j) == at(i + 1, j) && at(i, j) == at(i, j + 1) && at(i, j) == at(i + 1, j + 1)) {
					return at(i, j);
				}
				return std::lerp(std::lerp(at(i, j), at(i + 1, j), u), std::lerp(at(i, j + 1), at(i + 1, j + 1), u), v);
			};

			const glm::dmat2x3 axes(frame.east(), frame.south());
			const auto		   floorAt = [&](const glm::dvec2& flat, float covered, float fine, float gaps) {
				const glm::dvec2 bend = groves::standBend(standBend.at(flat)) * axes;
				float			 sum = 0.0F;
				for (LatticeNoise& wave : stand) {
					sum += wave.firstAt(flat + bend);
				}
				return groves::forestFloor(covered, groves::twoWaves(groves::evenly(sum, stand.size()), fine), gaps);
			};

			// A row at a time.
			const auto wide = static_cast<std::size_t>(size.x);
			const auto rowOf = [&](LatticeNoise& of, int row, std::vector<float>& values) {
				values.resize(wide);
				of.firstsAlong(squares.origin + glm::dvec2{0, row} * squares.metersPerSquare, squares.metersPerSquare, values);
			};
			std::vector<float> one;
			const auto		   rowOfAll = [&](std::vector<LatticeNoise>& of, int row, std::vector<float>& values) {
				values.assign(wide, 0.0F);
				for (LatticeNoise& wave : of) {
					rowOf(wave, row, one);
					std::ranges::transform(values, one, values.begin(), std::plus());
				}
				for (float& value : values) {
					value = groves::evenly(value, of.size());
				}
			};
			std::vector<float>		 coarses;
			std::vector<float>		 mixeds;
			std::vector<float>		 mids;
			std::vector<float>		 fines;
			std::vector<float>		 covers(wide);
			std::vector<float>		 standFines;
			std::vector<float>		 gaps;
			std::vector<float>		 fineGaps;
			std::vector<glm::u8vec4> out;
			out.reserve(wide * static_cast<std::size_t>(size.y));
			for (int row = 0; row < size.y; ++row) {
				rowOf(coarse, row, coarses);
				rowOf(mixed, row, mixeds);
				rowOf(mid, row, mids);
				rowOf(fine, row, fines);
				bool hasFloor = false;
				for (int column = 0; column < size.x; ++column) {
					covers[static_cast<std::size_t>(column)] = coverAt(column, row);
					hasFloor = hasFloor || covers[static_cast<std::size_t>(column)] > 0.0F;
				}
				if (hasFloor) {
					rowOfAll(standFine, row, standFines);
					rowOfAll(gap, row, gaps);
					rowOfAll(gapFine, row, fineGaps);
				}
				for (std::size_t i = 0; i < wide; ++i) {
					const float lush = 0.65F * coarses[i] + 0.35F * mixeds[i];
					float		floor = 0.0F;
					if (covers[i] > 0.0F) {
						const glm::dvec2 flat = squares.origin + glm::dvec2{i, row} * squares.metersPerSquare;
						floor = floorAt(flat, covers[i], standFines[i], groves::twoWaves(gaps[i], fineGaps[i]));
					}
					out.emplace_back(unitByte(0.5F + 1.2F * (lush - 0.5F)), unitByte(mids[i]), unitByte(fines[i]), unitByte(floor));
				}
			}
			return out;
		}

	} // namespace

	std::uint16_t packGround(std::size_t here, std::size_t other, std::uint8_t amount) {
		assert(here < 16 && other < 16 && amount >= 128);
		return static_cast<std::uint16_t>(here | other << 4U | static_cast<std::size_t>(amount - 128) << 8U);
	}

	// A rim that takes in every mesh point of the border, round a coarser fan, so that few triangles are thin. A border goes up
	// to a metre aside in a row, so a rim of plain fans would fold over itself.
	ChunkOutline outlineOf(const world::globe::GroundChunks& chunks, world::globe::ChunkName name) {
		constexpr std::size_t kStride = 8;
		constexpr double	  kMostRimMeters = 4.0;
		constexpr double	  kThinnest = 1e-4;

		const auto&					 mesh = chunks.mesh();
		const geometry::globe::Frame frame = chunks.frame(name);
		ChunkOutline				 out;
		for (const MeshPoint& point : chunks.border(name)) {
			out.border.push_back(flatOf(frame, mesh.rows().radiusMeters(), mesh.row(point.row).spot(point.index)));
		}
		const std::vector<glm::dvec2>& border = out.border;
		const std::size_t			   count = border.size();

		out.corners.reserve(count + count / kStride + 2);
		for (std::size_t i = 0; i < count; ++i) {
			// The border runs counter-clockwise seen from above, which has the outside on its right.
			const glm::dvec2 along = glm::normalize(border[(i + 1) % count] - border[(i + count - 1) % count]);
			out.corners.push_back({.flat = glm::vec2(border[i]), .outward = glm::vec2(-along.y, along.x)});
		}

		// The last band may be a row or two high, with its middle on its border and no room for a rim.
		if (count <= 2 * kStride) {
			std::vector<std::size_t> all(count);
			std::iota(all.begin(), all.end(), std::size_t{0});
			fill(all, border, [&](std::size_t a, std::size_t b, std::size_t c) {
				for (const std::size_t corner : {a, b, c}) {
					out.triangles.push_back(static_cast<std::uint16_t>(corner));
				}
			});
			return out;
		}

		// From the border point nearest the middle, where the border is the most nearly square to the way out.
		const std::size_t start = static_cast<std::size_t>(
			std::ranges::min_element(border, {}, [](const glm::dvec2& at) { return glm::dot(at, at); }) - border.begin()
		);
		const double rimMeters = std::min(kMostRimMeters, 0.5 * glm::length(border[start]));

		// The border's points, then each one's spot on the rim's inner side, then the middle.
		std::vector<glm::dvec2> flat = border;
		for (const glm::dvec2& at : border) {
			flat.push_back(at * (1.0 - rimMeters / glm::length(at)));
		}
		flat.emplace_back(0.0);
		const std::size_t middle = 2 * count;

		using Triangle = std::array<std::size_t, 3>;
		// The part of the chunk between two border points, counted from the start, or nothing where a triangle would turn over.
		const auto partOver = [&](std::size_t from, std::size_t to) {
			std::vector<std::size_t> strip;
			for (std::size_t i = from; i <= to; ++i) {
				strip.push_back((start + i) % count);
			}
			const std::size_t inner = count + (start + from) % count;
			const std::size_t nextInner = count + (start + to) % count;
			strip.insert(strip.end(), {nextInner, inner});
			std::vector<Triangle> part{{inner, nextInner, middle}};
			const double		  thinnest = std::min(
				 widthOf(flat[inner], flat[nextInner], flat[middle]),
				 fill(strip, flat, [&](std::size_t a, std::size_t b, std::size_t c) { part.push_back({a, b, c}); })
			 );
			if (thinnest < kThinnest) {
				part.clear();
			}
			return part;
		};

		// Strides as long as can be, shorter where the border turns under one, and back a stride where none goes on.
		struct Stride {
			std::size_t			  from = 0;
			std::size_t			  length = 0;
			std::vector<Triangle> part;
		};
		std::vector<Stride> strides;
		std::vector<bool>	isDeadEnd(count, false);
		std::size_t			at = 0;
		std::size_t			longest = kStride;
		while (at < count) {
			Stride next{.from = at, .length = std::min(longest, count - at)};
			for (; next.length > 0; --next.length) {
				const std::size_t to = at + next.length;
				if (to < count && isDeadEnd[to]) {
					continue;
				}
				next.part = partOver(at, to);
				if (!next.part.empty()) {
					break;
				}
			}
			if (next.length > 0) {
				at += next.length;
				strides.push_back(std::move(next));
				longest = kStride;
				continue;
			}
			isDeadEnd[at] = true;
			if (strides.empty()) {
				throw std::runtime_error("no triangles fill the chunk");
			}
			at = strides.back().from;
			longest = strides.back().length - 1;
			strides.pop_back();
		}

		std::vector<std::uint16_t> cornerAt(flat.size());
		std::iota(cornerAt.begin(), cornerAt.begin() + static_cast<std::ptrdiff_t>(count), std::uint16_t{0});
		const auto addCorner = [&](std::size_t number) {
			cornerAt[number] = static_cast<std::uint16_t>(out.corners.size());
			out.corners.push_back({.flat = glm::vec2(flat[number])});
		};
		for (const Stride& stride : strides) {
			addCorner(count + (start + stride.from) % count);
		}
		addCorner(middle);
		for (const Stride& stride : strides) {
			for (const Triangle& triangle : stride.part) {
				for (const std::size_t corner : triangle) {
					out.triangles.push_back(cornerAt[corner]);
				}
			}
		}
		return out;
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

		ChunkOutline				   outline = outlineOf(args.chunks, args.ground.name);
		const std::vector<glm::dvec2>& border = outline.border;
		for (const glm::dvec2& at : border) {
			out.reachMeters = std::max(out.reachMeters, glm::length(at));
		}
		out.corners = std::move(outline.corners);
		out.triangles = std::move(outline.triangles);

		const GlobeLattice lattice(out.radiusMeters, kGroundCellMeters);
		out.latticeSteps = lattice.steps();
		out.faces = lattice.facesNear(frame, out.reachMeters);
		const std::vector<std::uint16_t> nearest = nearestGrounds(args.ground);
		meshRows(args, frame, nearest, out);

		out.mask = squaresOver(border);
		out.squares = groundOfSquares(args, frame, nearest, out.mask);
		out.tints = tintsOver(args, frame, out.mask);
		out.shore = makeShorePicture(
			{.chunks = args.chunks,
			 .planet = args.planet,
			 .ground = args.ground,
			 .neighbours = args.neighbours,
			 .rivers = args.rivers,
			 .frame = frame,
			 .mask = out.mask,
			 .covered = surelyCoveredBy(border, out.mask)}
		);
		for (std::size_t i = 0; i < out.squares.size(); ++i) {
			out.squares[i] = packSquare(out.squares[i], out.shore.water[i]);
		}
		return out;
	}

} // namespace worldview::globe
