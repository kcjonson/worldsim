#include "world/rendering/TilledGroundMesh.h"

#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/MeshBounds.h>
#include <cedar/vector/Tessellator.h>
#include <core/IntegerDivision.h>
#include <polygon/Polygon.h>
#include <random/SplitMix64.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>
#include <utility>

namespace worldview {

	namespace {

		using geometry::RegionPolygon;
		using geometry::Ring;
		using geometry::Vec2i64;

		constexpr auto kMillimeters = static_cast<double>(geometry::kMillimetersPerMeter);

		/// From the middle of a furrow to the middle of the ridge beside it. The tone is even between two such lines.
		constexpr std::int64_t kToneLineMm = kFurrowSpacingMm / 2;

		cedar::Vec2 metersFrom(const Vec2i64& origin, double along, double across) {
			return {
				static_cast<float>((along - static_cast<double>(origin.x)) / kMillimeters),
				static_cast<float>((across - static_cast<double>(origin.y)) / kMillimeters),
			};
		}

		/// The mesh to put `vertices` more into.
		cedar::TessellatedMesh& withRoomFor(std::size_t vertices, std::vector<cedar::TessellatedMesh>& chunks) {
			if (chunks.empty() || chunks.back().vertices.size() + vertices > kTilledChunkVertices) {
				chunks.emplace_back();
			}
			return chunks.back();
		}

		[[nodiscard]] bool appendSoil(const RegionPolygon& polygon, const Vec2i64& origin, std::vector<cedar::TessellatedMesh>& chunks) {
			std::vector<cedar::VectorPath> contours;
			std::size_t					   corners = 0;
			for (const Ring& ring : geometry::RegionRings(polygon)) {
				corners += ring.size();
				cedar::VectorPath& contour = contours.emplace_back();
				for (const Vec2i64& corner : ring) {
					contour.addVertex(metersFrom(origin, static_cast<double>(corner.x), static_cast<double>(corner.y)));
				}
			}
			cedar::TessellatedMesh fill;
			cedar::Tessellator	   tessellator;
			if (!tessellator.Tessellate(std::span<const cedar::VectorPath>(contours), fill)) {
				LOG_ERROR(Engine, "Worked ground with a polygon of %zu corners could not be filled", corners);
				return false;
			}
			cedar::TessellatedMesh& chunk = withRoomFor(fill.vertices.size(), chunks);
			const std::size_t		first = chunk.vertices.size();
			chunk.vertices.insert(chunk.vertices.end(), fill.vertices.begin(), fill.vertices.end());
			chunk.colors.resize(chunk.vertices.size(), cedar::Color::white());
			for (const std::uint16_t index : fill.indices) {
				chunk.indices.push_back(static_cast<std::uint16_t>(first + index));
			}
			return true;
		}

		/// A strip along each edge, over both sides of it and round its ends.
		void appendHem(const RegionPolygon& polygon, const Vec2i64& origin, std::vector<cedar::TessellatedMesh>& chunks) {
			for (const Ring& ring : geometry::RegionRings(polygon)) {
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					const Vec2i64& from = ring[corner];
					const Vec2i64& to = ring[(corner + 1) % ring.size()];
					const auto	   along = static_cast<double>(to.x - from.x);
					const auto	   across = static_cast<double>(to.y - from.y);
					const double   length = std::hypot(along, across);
					if (length == 0.0) {
						continue;
					}
					const double			hemAlong = along / length * static_cast<double>(kSoilHemMm);
					const double			hemAcross = across / length * static_cast<double>(kSoilHemMm);
					cedar::TessellatedMesh& chunk = withRoomFor(4, chunks);
					const std::size_t		first = chunk.vertices.size();
					for (const auto& [end, past] : {std::pair{from, -1.0}, std::pair{to, 1.0}}) {
						for (const double side : {-1.0, 1.0}) {
							chunk.vertices.push_back(metersFrom(
								origin,
								static_cast<double>(end.x) + past * hemAlong - side * hemAcross,
								static_cast<double>(end.y) + past * hemAcross + side * hemAlong
							));
							chunk.colors.push_back(cedar::Color::white());
						}
					}
					for (const std::size_t vertex : {0U, 2U, 3U, 0U, 3U, 1U}) {
						chunk.indices.push_back(static_cast<std::uint16_t>(first + vertex));
					}
				}
			}
		}

		/// An edge that goes from one place across the rows to another.
		struct Edge {
			Vec2i64 top; // the lower across
			Vec2i64 bottom;

			[[nodiscard]] double alongAt(double across) const {
				const double share = (across - static_cast<double>(top.y)) / static_cast<double>(bottom.y - top.y);
				return static_cast<double>(top.x) + share * static_cast<double>(bottom.x - top.x);
			}
		};

		/// Ground from one edge to the next along the rows, and from `top` on across them.
		struct Span {
			std::size_t	 left = 0;
			std::size_t	 right = 0;
			std::int64_t top = 0;
		};

		cedar::Color toneAt(std::int64_t across) {
			const std::int64_t past = across - geometry::floorDiv(across, kFurrowSpacingMm) * kFurrowSpacingMm;
			const std::int64_t fromFurrow = std::min(past, kFurrowSpacingMm - past);
			const float		   tone = 2.0F * static_cast<float>(fromFurrow) / static_cast<float>(kToneLineMm);
			return {tone, tone, tone, 1.0F};
		}

		void appendFurrow(
			const std::vector<Edge>&			 edges,
			const Span&							 span,
			std::int64_t						 bottom,
			const Vec2i64&						 origin,
			std::vector<cedar::TessellatedMesh>& chunks
		) {
			cedar::TessellatedMesh& chunk = withRoomFor(4, chunks);
			const std::size_t		first = chunk.vertices.size();
			for (const std::int64_t line : {span.top, bottom}) {
				const auto across = static_cast<double>(line);
				for (const std::size_t edge : {span.left, span.right}) {
					chunk.vertices.push_back(metersFrom(origin, edges[edge].alongAt(across), across));
					chunk.colors.push_back(toneAt(line));
				}
			}
			for (const std::size_t corner : {0U, 1U, 3U, 0U, 3U, 2U}) {
				chunk.indices.push_back(static_cast<std::uint16_t>(first + corner));
			}
		}

		/// Cuts the polygon across its rows at every line `apart` millimetres from the last, and each piece again only where an
		/// edge of its own ends. Calls `take(edges, span, bottom)` with each.
		template <typename Take>
		void cutAcrossRows(const RegionPolygon& polygon, std::int64_t apart, const Take& take) {
			std::vector<Edge>		  edges;
			std::vector<std::int64_t> lines;
			for (const Ring& ring : geometry::RegionRings(polygon)) {
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					const Vec2i64& from = ring[corner];
					const Vec2i64& to = ring[(corner + 1) % ring.size()];
					lines.push_back(from.y);
					if (from.y != to.y) {
						edges.push_back(from.y < to.y ? Edge{from, to} : Edge{to, from});
					}
				}
			}
			if (edges.empty()) {
				return;
			}
			const auto [lowest, highest] = std::ranges::minmax(lines);
			for (std::int64_t line = geometry::ceilDiv(lowest, apart) * apart; line < highest; line += apart) {
				lines.push_back(line);
			}
			std::ranges::sort(lines);
			lines.erase(std::ranges::unique(lines).begin(), lines.end());
			std::ranges::sort(edges, {}, [](const Edge& edge) { return edge.top.y; });

			std::size_t				 begun = 0;
			std::vector<std::size_t> met; // the edges between two lines, in order along the rows
			std::vector<Span>		 open;
			std::vector<Span>		 next;
			std::vector<std::size_t> openAt(edges.size(), 0); // where in `open` the span from that edge is, if any
			for (std::size_t index = 0; index + 1 < lines.size(); ++index) {
				const std::int64_t top = lines[index];
				std::erase_if(met, [&](std::size_t edge) { return edges[edge].bottom.y <= top; });
				for (; begun < edges.size() && edges[begun].top.y <= top; ++begun) {
					met.push_back(begun);
				}
				const double middle = static_cast<double>(top + lines[index + 1]) / 2.0;
				std::ranges::sort(met, {}, [&](std::size_t edge) { return edges[edge].alongAt(middle); });

				const bool onLine = top % apart == 0;
				next.clear();
				for (std::size_t pair = 0; pair + 1 < met.size(); pair += 2) {
					Span			  span{.left = met[pair], .right = met[pair + 1], .top = top};
					const std::size_t before = openAt[span.left];
					if (!onLine && before < open.size() && open[before].left == span.left && open[before].right == span.right) {
						span.top = open[before].top;
						open[before].top = top; // it goes on, and ends nothing here
					}
					next.push_back(span);
				}
				for (const Span& span : open) {
					if (span.top < top) {
						take(edges, span, top);
					}
				}
				std::swap(open, next);
				for (std::size_t place = 0; place < open.size(); ++place) {
					openAt[open[place].left] = place;
				}
			}
			for (const Span& span : open) {
				take(edges, span, highest);
			}
		}

		void appendFurrows(const RegionPolygon& polygon, const Vec2i64& origin, std::vector<cedar::TessellatedMesh>& chunks) {
			cutAcrossRows(polygon, kToneLineMm, [&](const std::vector<Edge>& edges, const Span& span, std::int64_t bottom) {
				appendFurrow(edges, span, bottom, origin, chunks);
			});
		}

		// Of a straw, in millimetres.
		constexpr double kLeastStrawLength = 70.0;
		constexpr double kMostStrawLength = 230.0;
		constexpr double kLeastStrawWidth = 12.0;
		constexpr double kMostStrawWidth = 20.0;

		// Of the distance between rows, how far to each side of its line a straw's middle is at most.
		constexpr double kMostOffRow = 0.15;
		// From the way the rows run, in radians.
		constexpr double kMostStrawTurn = 50.0 / 180.0 * std::numbers::pi;
		// Of its most straws, how many the barest length of a row has.
		constexpr double kLeastShareOfStraws = 0.3;

		struct Straw {
			std::array<glm::dvec2, 4> corners;	 // in order round it, in millimetres in the rows
			double					  low = 0.0; // across the rows
			double					  high = 0.0;
			float					  tone = 1.0F;
		};

		// Takes the next few bits of a hash as a number from `low` to `high`.
		double takeBetween(std::uint64_t& bits, unsigned count, double low, double high) {
			const std::uint64_t steps = std::uint64_t{1} << count;
			const auto			step = static_cast<double>(bits % steps);
			bits >>= count;
			return std::lerp(low, high, step / static_cast<double>(steps - 1));
		}

		Straw strawFrom(std::uint64_t bits, std::int64_t row, std::int64_t slot, std::int64_t rowMm) {
			const auto	 apart = static_cast<double>(rowMm);
			const double along = (static_cast<double>(slot) + takeBetween(bits, 12, 0.0, 1.0)) * apart;
			// Two halves, so that most lie near the line.
			const double off =
				takeBetween(bits, 10, -kMostOffRow, kMostOffRow) / 2.0 + takeBetween(bits, 10, -kMostOffRow, kMostOffRow) / 2.0;
			const double across = (static_cast<double>(row) + 0.5 + off) * apart;
			const double turn = takeBetween(bits, 10, -kMostStrawTurn, kMostStrawTurn);
			const double halfLength = takeBetween(bits, 10, kLeastStrawLength, kMostStrawLength) / 2.0;
			const double halfWidth = takeBetween(bits, 6, kLeastStrawWidth, kMostStrawWidth) / 2.0;
			const auto	 tone = static_cast<float>(takeBetween(bits, 6, 0.7, 1.0));

			const glm::dvec2 middle(along, across);
			const glm::dvec2 end = glm::dvec2(std::cos(turn), std::sin(turn)) * halfLength;
			const glm::dvec2 side = glm::dvec2(-std::sin(turn), std::cos(turn)) * halfWidth;
			const double	 rise = std::abs(end.y) + std::abs(side.y);
			return {
				.corners = {middle - end - side, middle + end - side, middle + end + side, middle - end + side},
				.low = across - rise,
				.high = across + rise,
				.tone = tone,
			};
		}

		/// Cuts off what of a convex shape `distance`, which is even over the ground, has below 0. `kept` is for its use.
		template <typename Distance>
		void cutBelow(const Distance& distance, std::vector<glm::dvec2>& corners, std::vector<glm::dvec2>& kept) {
			kept.clear();
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const glm::dvec2& from = corners[index];
				const glm::dvec2& to = corners[(index + 1) % corners.size()];
				const double	  atFrom = distance(from);
				const double	  atTo = distance(to);
				if (atFrom >= 0.0) {
					kept.push_back(from);
				}
				if ((atFrom > 0.0 && atTo < 0.0) || (atFrom < 0.0 && atTo > 0.0)) {
					kept.push_back(from + (to - from) * (atFrom / (atFrom - atTo)));
				}
			}
			std::swap(corners, kept);
		}

		/// The ground is cut at the lines midway between rows, so each piece has to do with one row.
		void appendStraws(
			const RegionPolygon&				 polygon,
			const Stubble&						 stubble,
			const Vec2i64&						 origin,
			std::vector<cedar::TessellatedMesh>& chunks
		) {
			const std::int64_t		rowMm = stubble.rowMm;
			const double			rowMeters = static_cast<double>(rowMm) / kMillimeters;
			const double			most = static_cast<double>(stubble.strawsPerSquareMeter) * rowMeters * rowMeters;
			std::vector<glm::dvec2> corners;
			std::vector<glm::dvec2> kept;
			cutAcrossRows(polygon, rowMm, [&](const std::vector<Edge>& edges, const Span& span, std::int64_t bottom) {
				const Edge&			left = edges[span.left];
				const Edge&			right = edges[span.right];
				const auto			top = static_cast<double>(span.top);
				const auto			end = static_cast<double>(bottom);
				const double		west = std::min(left.alongAt(top), left.alongAt(end)) - kMostStrawLength;
				const double		east = std::max(right.alongAt(top), right.alongAt(end)) + kMostStrawLength;
				const std::int64_t	row = geometry::floorDiv(span.top, rowMm);
				const std::int64_t	last = geometry::floorDiv(std::llround(east), rowMm);
				const std::uint64_t rowSeed = foundation::splitMix64(static_cast<std::uint64_t>(row));
				for (std::int64_t slot = geometry::floorDiv(std::llround(west), rowMm); slot <= last; ++slot) {
					const std::uint64_t slotSeed = foundation::deriveSeed(rowSeed, static_cast<std::uint64_t>(slot));
					std::uint64_t		bits = slotSeed;
					const auto			straws = std::llround(most * takeBetween(bits, 12, kLeastShareOfStraws, 1.0));
					for (std::int64_t index = 0; index < straws; ++index) {
						const Straw straw =
							strawFrom(foundation::deriveSeed(slotSeed, static_cast<std::uint64_t>(index)), row, slot, rowMm);
						// Every corner of the ground ends the pieces beside it, so many are thinner than a straw is high.
						if (straw.high <= top || straw.low >= end) {
							continue;
						}
						corners.assign(straw.corners.begin(), straw.corners.end());
						cutBelow([&](const glm::dvec2& at) { return at.y - top; }, corners, kept);
						cutBelow([&](const glm::dvec2& at) { return end - at.y; }, corners, kept);
						cutBelow([&](const glm::dvec2& at) { return at.x - left.alongAt(at.y); }, corners, kept);
						cutBelow([&](const glm::dvec2& at) { return right.alongAt(at.y) - at.x; }, corners, kept);
						if (corners.size() < 3) {
							continue;
						}
						cedar::TessellatedMesh& chunk = withRoomFor(corners.size(), chunks);
						const std::size_t		first = chunk.vertices.size();
						for (const glm::dvec2& corner : corners) {
							chunk.vertices.push_back(metersFrom(origin, corner.x, corner.y));
							chunk.colors.emplace_back(straw.tone, straw.tone, straw.tone, 1.0F);
						}
						for (std::size_t corner = 1; corner + 1 < corners.size(); ++corner) {
							for (const std::size_t at : {std::size_t{0}, corner, corner + 1}) {
								chunk.indices.push_back(static_cast<std::uint16_t>(first + at));
							}
						}
					}
				}
			});
		}

		struct Corner {
			cedar::Vec2 place;
			float		tone = 0.0F;
		};

		/// Cuts off what lies before `line` along the rows, or past it where `way` is -1.
		void cutAt(float line, float way, std::vector<Corner>& corners) {
			std::vector<Corner> kept;
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const Corner& from = corners[index];
				const Corner& to = corners[(index + 1) % corners.size()];
				const float	  fromLine = way * (from.place.x - line);
				const float	  toLine = way * (to.place.x - line);
				if (fromLine >= 0.0F) {
					kept.push_back(from);
				}
				if ((fromLine > 0.0F && toLine < 0.0F) || (fromLine < 0.0F && toLine > 0.0F)) {
					const float share = fromLine / (fromLine - toLine);
					kept.push_back({{line, std::lerp(from.place.y, to.place.y, share)}, std::lerp(from.tone, to.tone, share)});
				}
			}
			corners = std::move(kept);
		}

		std::vector<cedar::TessellatedMesh> partOf(const std::vector<cedar::TessellatedMesh>& whole, float low, float high) {
			std::vector<cedar::TessellatedMesh> part;
			std::vector<Corner>					corners;
			for (const cedar::TessellatedMesh& chunk : whole) {
				for (std::size_t index = 0; index + 2 < chunk.indices.size(); index += 3) {
					corners.clear();
					for (std::size_t corner = index; corner < index + 3; ++corner) {
						const std::uint16_t vertex = chunk.indices[corner];
						corners.push_back({chunk.vertices[vertex], chunk.colors[vertex].r});
					}
					cutAt(low, 1.0F, corners);
					cutAt(high, -1.0F, corners);
					if (corners.size() < 3) {
						continue;
					}
					cedar::TessellatedMesh& mesh = withRoomFor(corners.size(), part);
					const std::size_t		first = mesh.vertices.size();
					for (const Corner& corner : corners) {
						mesh.vertices.push_back(corner.place);
						mesh.colors.emplace_back(corner.tone, corner.tone, corner.tone, 1.0F);
					}
					for (std::size_t corner = 1; corner + 1 < corners.size(); ++corner) {
						for (const std::size_t at : {std::size_t{0}, corner, corner + 1}) {
							mesh.indices.push_back(static_cast<std::uint16_t>(first + at));
						}
					}
				}
			}
			return part;
		}

	} // namespace

	std::optional<TilledGroundMesh> buildTilledGroundMesh(std::span<const RegionPolygon> ground, const std::optional<Stubble>& stubble) {
		TilledGroundMesh mesh;
		if (ground.empty()) {
			return mesh;
		}
		constexpr std::int64_t kFar = std::numeric_limits<std::int64_t>::max();
		Vec2i64				   low{kFar, kFar};
		Vec2i64				   high{-kFar, -kFar};
		for (const RegionPolygon& polygon : ground) {
			for (const Vec2i64& corner : polygon.outer) {
				low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
				high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
			}
		}
		mesh.origin = {(low.x + high.x) / 2, (low.y + high.y) / 2};
		mesh.reachMeters =
			static_cast<float>(std::hypot(static_cast<double>(high.x - low.x), static_cast<double>(high.y - low.y)) / 2.0 / kMillimeters);
		for (const RegionPolygon& polygon : ground) {
			if (!appendSoil(polygon, mesh.origin, mesh.soil)) {
				return std::nullopt;
			}
			appendHem(polygon, mesh.origin, mesh.soil);
			appendFurrows(polygon, mesh.origin, mesh.furrows);
			if (stubble) {
				appendStraws(polygon, *stubble, mesh.origin, mesh.straws);
			}
		}
		for (const cedar::TessellatedMesh& chunk : mesh.straws) {
			mesh.strawBoxes.push_back(cedar::computeBounds(chunk));
		}
		return mesh;
	}

	TilledGroundMesh partBetween(const TilledGroundMesh& whole, std::int64_t low, std::int64_t high) {
		TilledGroundMesh part{.origin = whole.origin, .reachMeters = whole.reachMeters};
		if (low < high) {
			const float lowMeters = metersFrom(whole.origin, static_cast<double>(low), 0.0).x;
			const float highMeters = metersFrom(whole.origin, static_cast<double>(high), 0.0).x;
			part.soil = partOf(whole.soil, lowMeters, highMeters);
			part.furrows = partOf(whole.furrows, lowMeters, highMeters);
			part.straws = partOf(whole.straws, lowMeters, highMeters);
			for (const cedar::TessellatedMesh& chunk : part.straws) {
				part.strawBoxes.push_back(cedar::computeBounds(chunk));
			}
		}
		return part;
	}

} // namespace worldview
