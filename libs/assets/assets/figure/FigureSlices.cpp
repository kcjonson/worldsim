#include "assets/figure/FigureSlices.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <unordered_map>
#include <utility>

namespace assets {

	namespace {

		using Ring = std::vector<glm::vec2>;

		// A strip's spheres stand on a grid over each of its parts: as far apart as the part's shorter side, between
		// these bounds, and this share of that across.
		constexpr float kLeastProxySpacing = 0.05F;
		constexpr float kMostProxySpacing = 0.2F;
		constexpr float kProxyRadiusShare = 0.6F;
		constexpr float kLeastProxyRadius = 0.02F;
		constexpr float kMostProxyRadius = 0.14F;

		/// How far the side of a cut painted later runs past the column, metres. The item's own strips end on that column too,
		/// rounded their own way, and one painted between the two sides would show through a pixel wide.
		constexpr float kCutOverlap = 0.0005F;

		/// The part of the convex `ring` with x from `low` to `high`.
		Ring clippedToColumns(const Ring& ring, float low, float high) {
			const auto keep = [](const Ring& from, float edge, float sign) {
				Ring out;
				for (size_t i = 0; i < from.size(); ++i) {
					const glm::vec2 current = from[i];
					const glm::vec2 next = from[(i + 1) % from.size()];
					const float		currentSide = sign * (current.x - edge);
					const float		nextSide = sign * (next.x - edge);
					if (currentSide >= 0.0F) {
						out.push_back(current);
					}
					if ((currentSide >= 0.0F) != (nextSide >= 0.0F)) {
						out.push_back(current + (next - current) * (currentSide / (currentSide - nextSide)));
					}
				}
				return out;
			};
			Ring out = ring;
			if (std::isfinite(low)) {
				out = keep(out, low, 1.0F);
			}
			if (std::isfinite(high)) {
				out = keep(out, high, -1.0F);
			}
			return out.size() >= 3 ? out : Ring{};
		}

		bool holds(const Ring& ring, glm::vec2 point) {
			bool left = false;
			bool right = false;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 edge = ring[(i + 1) % ring.size()] - ring[i];
				const glm::vec2 toPoint = point - ring[i];
				const float		side = edge.x * toPoint.y - edge.y * toPoint.x;
				left = left || side > 0.0F;
				right = right || side < 0.0F;
			}
			return ring.size() >= 3 && !(left && right);
		}

		float distanceToEdge(const Ring& ring, glm::vec2 point) {
			float nearest = std::numeric_limits<float>::max();
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 from = ring[i];
				const glm::vec2 edge = ring[(i + 1) % ring.size()] - from;
				const float		length = glm::dot(edge, edge);
				const float		along = length > 0.0F ? std::clamp(glm::dot(point - from, edge) / length, 0.0F, 1.0F) : 0.0F;
				nearest = std::min(nearest, glm::distance(point, from + edge * along));
			}
			return nearest;
		}

		/// The bands' edges of a seat, ascending: between two neighbours, and outside the first and last, the same
		/// strips are drawn in every column.
		std::vector<float> cutsOf(const FigureSeat& seat) {
			std::vector<float> cuts;
			for (const SeatStrip& strip : seat.strips) {
				for (const float x : {strip.minX, strip.maxX}) {
					if (std::isfinite(x)) {
						cuts.push_back(x);
					}
				}
			}
			std::ranges::sort(cuts);
			cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
			return cuts;
		}

		/// Which stretch between cuts holds `x`: 0 before the first cut, and one more past each.
		size_t stretchOf(const std::vector<float>& cuts, float x) {
			return static_cast<size_t>(std::ranges::upper_bound(cuts, x) - cuts.begin());
		}

		struct Box {
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};

			void take(glm::vec2 point) {
				low = glm::min(low, point);
				high = glm::max(high, point);
			}
			[[nodiscard]] bool meets(const Box& other) const {
				return low.x <= other.high.x && other.low.x <= high.x && low.y <= other.high.y && other.low.y <= high.y;
			}
		};

		/// A vertex's place and colour, bit for bit.
		struct Weld {
			std::array<uint32_t, 6> bits{};

			Weld(glm::vec2 position, const cedar::Color& color) {
				const std::array<float, 6> values = {position.x, position.y, color.r, color.g, color.b, color.a};
				std::memcpy(bits.data(), values.data(), sizeof(bits));
			}
			bool operator==(const Weld&) const = default;
		};

		struct WeldHash {
			size_t operator()(const Weld& weld) const {
				size_t hash = 0;
				for (const uint32_t value : weld.bits) {
					hash ^= std::hash<uint32_t>{}(value) + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
				}
				return hash;
			}
		};

		struct Corner {
			glm::vec2	 position;
			cedar::Color color;
		};

		/// What is drawn at one place among the item's strips. A part is filled in fans that run its whole width, so
		/// many of its triangles are cut, and the vertices the cut ones share along a cut are kept once. Its triangles
		/// are in runs of no more vertices than a slice holds, each a slice of its own.
		struct Bucket {
			struct Run {
				TriangleWork								 work;
				std::unordered_map<Weld, uint32_t, WeldHash> welded;
			};
			FigureSlice		  slice;
			std::vector<Run>  runs;
			std::vector<Ring> hulls;

			void fill(const std::vector<Corner>& fan, size_t mostVertices) {
				if (runs.empty() || runs.back().work.positions.size() + fan.size() > mostVertices) {
					runs.emplace_back();
				}
				Run&	   run = runs.back();
				const auto vertex = [&run](const Corner& corner) {
					const auto [place, added] = run.welded.try_emplace(Weld(corner.position, corner.color), static_cast<uint32_t>(run.work.positions.size()));
					if (added) {
						run.work.add(corner.position, corner.color);
					}
					return place->second;
				};
				const uint32_t base = vertex(fan[0]);
				uint32_t	   previous = vertex(fan[1]);
				for (size_t i = 2; i < fan.size(); ++i) {
					const uint32_t current = vertex(fan[i]);
					run.work.indices.insert(run.work.indices.end(), {base, previous, current});
					previous = current;
				}
			}
		};

		/// The part of the convex `shape` on one side of the column `edge`, its colours carried along the cut.
		void keepSide(std::vector<Corner>& shape, float edge, float sign) {
			std::vector<Corner> out;
			for (size_t i = 0; i < shape.size(); ++i) {
				const Corner& current = shape[i];
				const Corner& next = shape[(i + 1) % shape.size()];
				const float	  currentSide = sign * (current.position.x - edge);
				const float	  nextSide = sign * (next.position.x - edge);
				if (currentSide >= 0.0F) {
					out.push_back(current);
				}
				if ((currentSide >= 0.0F) != (nextSide >= 0.0F)) {
					const float share = currentSide / (currentSide - nextSide);
					out.push_back({
						current.position + (next.position - current.position) * share,
						{
							std::lerp(current.color.r, next.color.r, share),
							std::lerp(current.color.g, next.color.g, share),
							std::lerp(current.color.b, next.color.b, share),
							std::lerp(current.color.a, next.color.a, share),
						},
					});
				}
			}
			shape = std::move(out);
		}

	} // namespace

	FigureSeat figureSeat(const PartsAsset& parts, const StripLayout& layout, float turnRadians, glm::vec2 itemFromFigure) {
		FigureSeat seat;
		for (uint32_t index = 0; index < layout.strips.size(); ++index) {
			const ItemStrip& strip = layout.strips[index];
			if (strip.flat) {
				continue;
			}
			SeatStrip& placed = seat.strips.emplace_back();
			placed.layoutStrip = index;
			placed.anchorLocalY = strip.anchorLocalY;
			placed.minX = strip.bandMinX + itemFromFigure.x;
			placed.maxX = strip.bandMaxX + itemFromFigure.x;
			for (const StripPiece& piece : strip.pieces) {
				const PartDefinition& part = parts.parts[parts.placements[piece.placement].part];
				const Ring			  footprint = clippedToColumns(
					turnedFootprint(parts, piece.placement, turnRadians), std::max(piece.minX, strip.bandMinX), std::min(piece.maxX, strip.bandMaxX)
				);
				if (part.flat() || footprint.empty()) {
					continue;
				}
				const glm::vec2 size = part.boundsMax - part.boundsMin;
				const float		spacing = std::clamp(std::min(size.x, size.y), kLeastProxySpacing, kMostProxySpacing);
				const float		radius = std::clamp(kProxyRadiusShare * spacing, kLeastProxyRadius, kMostProxyRadius);
				Box				box;
				glm::vec2		middle{0.0F};
				for (const glm::vec2 point : footprint) {
					box.take(point);
					middle += point / static_cast<float>(footprint.size());
				}
				std::vector<glm::vec2> ground;
				const glm::vec2		   span = box.high - box.low;
				const glm::ivec2	   count{std::max(1, static_cast<int>(std::ceil(span.x / spacing))), std::max(1, static_cast<int>(std::ceil(span.y / spacing)))};
				for (int column = 0; column < count.x; ++column) {
					for (int row = 0; row < count.y; ++row) {
						const glm::vec2 point = box.low + span * glm::vec2{(static_cast<float>(column) + 0.5F) / static_cast<float>(count.x),
																		   (static_cast<float>(row) + 0.5F) / static_cast<float>(count.y)};
						if (holds(footprint, point)) {
							ground.push_back(point);
						}
					}
				}
				if (ground.empty()) {
					ground.push_back(middle);
				}
				const float height = part.topMeters - part.bottomMeters;
				const int	levels = std::max(1, static_cast<int>(std::ceil(height / kMostProxySpacing)));
				for (const glm::vec2 point : ground) {
					for (int level = 0; level < levels; ++level) {
						const float up = part.bottomMeters + height * (static_cast<float>(level) + 0.5F) / static_cast<float>(levels);
						placed.proxies.push_back({.point = {point.x + itemFromFigure.x, point.y + itemFromFigure.y, up}, .radius = radius});
					}
				}
			}
			// A strip of outline alone, past a footprint's end, orders nothing. A piece is in a strip's list for its
			// outline's reach too, and only what of its footprint is in the strip's own bands stands for it.
			if (placed.proxies.empty()) {
				seat.strips.pop_back();
			}
		}
		return seat;
	}

	SlicedFigure sliceFigure(
		const TriangleWork& work, std::span<const std::vector<glm::vec2>> hulls, std::span<const SlicePiece> pieces, const FigureSeat& seat,
		const ViewProjection& view, size_t mostSliceVertices
	) {
		const std::vector<float> cuts = cutsOf(seat);
		const size_t			 stretches = cuts.size() + 1;
		const auto				 lowOf = [&](size_t stretch) { return stretch == 0 ? -std::numeric_limits<float>::infinity() : cuts[stretch - 1]; };
		const auto				 highOf = [&](size_t stretch) { return stretch == cuts.size() ? std::numeric_limits<float>::infinity() : cuts[stretch]; };
		// The strips each stretch is drawn in, in key order.
		std::vector<std::vector<size_t>> stripsIn(stretches);
		for (size_t stretch = 0; stretch < stretches; ++stretch) {
			for (size_t strip = 0; strip < seat.strips.size(); ++strip) {
				if (seat.strips[strip].minX <= lowOf(stretch) && highOf(stretch) <= seat.strips[strip].maxX) {
					stripsIn[stretch].push_back(strip);
				}
			}
		}

		// A place among the strips: 0 is before them all, and one more is after each. What is before every strip of
		// its own columns is before the whole item, and what is after every one of them is after the whole item, so a
		// part clear of the item, or wholly over it, is one run of triangles and not cut at all.
		const size_t		places = seat.strips.size() + 1;
		std::vector<Bucket> buckets(places);
		for (size_t place = 0; place < places; ++place) {
			const SeatStrip& strip = seat.strips[place == 0 ? 0 : place - 1];
			buckets[place].slice.layoutStrip = strip.layoutStrip;
			buckets[place].slice.anchorLocalY = strip.anchorLocalY;
			buckets[place].slice.before = place == 0;
			buckets[place].slice.afterItem = place == places - 1;
			buckets[place].slice.frontY = std::numeric_limits<float>::lowest();
		}

		struct Painted {
			Box	   box;
			size_t place = 0;
		};
		std::vector<std::vector<Painted>> painted(stretches);
		std::vector<Box>				  boxes(stretches);
		std::vector<size_t>				  placeIn(stretches);
		std::vector<int>				  nearerThan(seat.strips.size());

		for (const SlicePiece& piece : pieces) {
			// Where it paints in each stretch, at most: each triangle's and hull's height over the columns it crosses.
			std::ranges::fill(boxes, Box{});
			const auto reach = [&](std::span<const glm::vec2> points) {
				Box all;
				for (const glm::vec2 point : points) {
					all.take(point);
				}
				// Nothing, or no number: it paints nowhere.
				if (!(all.low.x <= all.high.x && all.low.y <= all.high.y)) {
					return;
				}
				for (size_t stretch = stretchOf(cuts, all.low.x); stretch <= std::min(stretchOf(cuts, all.high.x), stretches - 1); ++stretch) {
					boxes[stretch].take({std::max(all.low.x, lowOf(stretch)), all.low.y});
					boxes[stretch].take({std::min(all.high.x, highOf(stretch)), all.high.y});
				}
			};
			for (size_t triangle = piece.firstIndex; triangle + 2 < piece.firstIndex + piece.indexCount; triangle += 3) {
				reach(std::array{work.positions[work.indices[triangle]], work.positions[work.indices[triangle + 1]], work.positions[work.indices[triangle + 2]]});
			}
			for (size_t hull = piece.firstHull; hull < piece.firstHull + piece.hullCount; ++hull) {
				reach(hulls[hull]);
			}
			for (size_t strip = 0; strip < seat.strips.size(); ++strip) {
				nearerThan[strip] = nearerPart(piece.proxies, seat.strips[strip].proxies, view);
			}
			for (size_t stretch = 0; stretch < stretches; ++stretch) {
				if (boxes[stretch].low.x > boxes[stretch].high.x) {
					continue;
				}
				const std::vector<size_t>& strips = stripsIn[stretch];
				size_t					   level = 0;
				for (size_t at = 0; at < strips.size(); ++at) {
					if (nearerThan[strips[at]] > 0) {
						level = at + 1;
					}
				}
				size_t place = level == strips.size() ? places - 1 : level == 0 ? 0 : strips[level - 1] + 1;
				// What was painted before it where it paints stays under it.
				for (const Painted& earlier : painted[stretch]) {
					if (earlier.place > place && earlier.box.meets(boxes[stretch])) {
						place = earlier.place;
					}
				}
				painted[stretch].push_back({boxes[stretch], place});
				placeIn[stretch] = place;
				for (const OrderProxy& proxy : piece.proxies) {
					buckets[place].slice.frontY = std::max(buckets[place].slice.frontY, proxy.point.y);
				}
			}

			// Cut only where its place changes from one stretch to the next.
			const auto cutInto = [&](std::vector<Corner> shape, size_t first, size_t last, float overlap, const auto& emit) {
				for (size_t from = first; from <= last;) {
					size_t to = from;
					while (to < last && placeIn[to + 1] == placeIn[from]) {
						++to;
					}
					if (from == first && to == last) {
						emit(buckets[placeIn[from]], shape);
						return;
					}
					std::vector<Corner> within = shape;
					if (from > first) {
						keepSide(within, lowOf(from) - (placeIn[from] > placeIn[from - 1] ? overlap : 0.0F), 1.0F);
					}
					if (to < last) {
						keepSide(within, highOf(to) + (placeIn[to] > placeIn[to + 1] ? overlap : 0.0F), -1.0F);
					}
					if (within.size() >= 3) {
						emit(buckets[placeIn[from]], within);
					}
					from = to + 1;
				}
			};
			const auto stretchesOf = [&](const std::vector<Corner>& shape) {
				float low = shape.front().position.x;
				float high = low;
				for (const Corner& corner : shape) {
					low = std::min(low, corner.position.x);
					high = std::max(high, corner.position.x);
				}
				return std::pair{stretchOf(cuts, low), std::min(stretchOf(cuts, high), stretches - 1)};
			};
			for (size_t triangle = piece.firstIndex; triangle + 2 < piece.firstIndex + piece.indexCount; triangle += 3) {
				std::vector<Corner> shape;
				for (size_t corner = 0; corner < 3; ++corner) {
					shape.push_back({work.positions[work.indices[triangle + corner]], work.colors[work.indices[triangle + corner]]});
				}
				// A triangle with a corner that is no number paints nothing.
				if (!std::ranges::all_of(shape, [](const Corner& corner) { return std::isfinite(corner.position.x) && std::isfinite(corner.position.y); })) {
					continue;
				}
				const auto [first, last] = stretchesOf(shape);
				cutInto(std::move(shape), first, last, kCutOverlap, [mostSliceVertices](Bucket& bucket, const std::vector<Corner>& fan) {
					bucket.fill(fan, mostSliceVertices);
				});
			}
			for (size_t hull = piece.firstHull; hull < piece.firstHull + piece.hullCount; ++hull) {
				if (hulls[hull].size() < 3) {
					continue;
				}
				std::vector<Corner> shape;
				for (const glm::vec2 point : hulls[hull]) {
					shape.push_back({point, {}});
				}
				const auto [first, last] = stretchesOf(shape);
				cutInto(std::move(shape), first, last, 0.0F, [](Bucket& bucket, const std::vector<Corner>& ring) {
					Ring& kept = bucket.hulls.emplace_back();
					for (const Corner& corner : ring) {
						kept.push_back(corner.position);
					}
				});
			}
		}

		// A place that holds only an outline's rim, past the fill, gives it to the place drawn before it.
		for (size_t place = places; place-- > 1;) {
			if (buckets[place].runs.empty() && !buckets[place].hulls.empty()) {
				std::ranges::move(buckets[place].hulls, std::back_inserter(buckets[place - 1].hulls));
				buckets[place].hulls.clear();
			}
		}
		SlicedFigure sliced;
		for (Bucket& bucket : buckets) {
			// The first place's rim alone, past the fill, is of the first slice there is: the one drawn next.
			const auto slice = static_cast<uint32_t>(sliced.slices.size());
			for (Ring& hull : bucket.hulls) {
				sliced.hulls.push_back(std::move(hull));
				sliced.hullSlices.push_back(slice);
			}
			for (Bucket::Run& run : bucket.runs) {
				bucket.slice.firstVertex = static_cast<uint32_t>(sliced.work.positions.size());
				bucket.slice.vertexCount = static_cast<uint32_t>(run.work.positions.size());
				bucket.slice.firstIndex = static_cast<uint32_t>(sliced.work.indices.size());
				bucket.slice.indexCount = static_cast<uint32_t>(run.work.indices.size());
				sliced.work.positions.insert(sliced.work.positions.end(), run.work.positions.begin(), run.work.positions.end());
				sliced.work.colors.insert(sliced.work.colors.end(), run.work.colors.begin(), run.work.colors.end());
				sliced.work.indices.insert(sliced.work.indices.end(), run.work.indices.begin(), run.work.indices.end());
				sliced.slices.push_back(bucket.slice);
			}
		}
		// A figure with no triangle has no slice, and so no outline to share out.
		if (sliced.slices.empty()) {
			sliced.hulls.clear();
			sliced.hullSlices.clear();
		}
		return sliced;
	}

	std::vector<std::vector<std::vector<glm::vec2>>> sliceOutline(
		std::span<const std::vector<glm::vec2>> rings, std::span<const std::vector<glm::vec2>> hulls, std::span<const uint32_t> hullSlices, size_t sliceCount
	) {
		std::vector<std::vector<std::vector<glm::vec2>>> lines(sliceCount);
		if (sliceCount == 0) {
			return lines;
		}
		// The hulls were cut at the bands' edges, so where one ends on a vertical edge is a cut.
		std::vector<Box> boxes;
		boxes.reserve(hulls.size());
		for (const Ring& hull : hulls) {
			Box& box = boxes.emplace_back();
			for (const glm::vec2 point : hull) {
				box.take(point);
			}
		}
		// A line lies on the hull whose edge it is nearest, of those whose columns hold it.
		const auto ownerAt = [&](glm::vec2 point) {
			uint32_t best = 0;
			float	 nearest = std::numeric_limits<float>::max();
			for (size_t hull = 0; hull < hulls.size(); ++hull) {
				if (point.x < boxes[hull].low.x || point.x > boxes[hull].high.x) {
					continue;
				}
				const float distance = distanceToEdge(hulls[hull], point);
				if (distance < nearest) {
					nearest = distance;
					best = hullSlices[hull];
				}
			}
			return best;
		};
		std::vector<float> cuts;
		for (const Box& box : boxes) {
			cuts.push_back(box.low.x);
			cuts.push_back(box.high.x);
		}
		std::ranges::sort(cuts);
		cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

		struct Run {
			glm::vec2 from;
			glm::vec2 to;
			uint32_t  slice = 0;
		};
		for (const Ring& ring : rings) {
			if (ring.size() < 2) {
				continue;
			}
			std::vector<Run> runs;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2		   from = ring[i];
				const glm::vec2		   to = ring[(i + 1) % ring.size()];
				const float			   lowX = std::min(from.x, to.x);
				const float			   highX = std::max(from.x, to.x);
				std::vector<glm::vec2> stops{from};
				std::vector<glm::vec2> inner;
				for (auto at = std::ranges::upper_bound(cuts, lowX); at != cuts.end() && *at < highX; ++at) {
					inner.push_back(from + (to - from) * ((*at - from.x) / (to.x - from.x)));
				}
				if (from.x > to.x) {
					std::ranges::reverse(inner);
				}
				stops.insert(stops.end(), inner.begin(), inner.end());
				stops.push_back(to);
				for (size_t stop = 0; stop + 1 < stops.size(); ++stop) {
					runs.push_back({.from = stops[stop], .to = stops[stop + 1], .slice = ownerAt((stops[stop] + stops[stop + 1]) * 0.5F)});
				}
			}
			// Begun where the owner changes, so no line wraps round the ring's first point.
			size_t start = 0;
			for (size_t run = 0; run < runs.size(); ++run) {
				if (runs[run].slice != runs[(run + runs.size() - 1) % runs.size()].slice) {
					start = run;
					break;
				}
			}
			for (size_t offset = 0; offset < runs.size();) {
				const Run&			   first = runs[(start + offset) % runs.size()];
				std::vector<glm::vec2> line{first.from};
				size_t				   length = 0;
				while (offset + length < runs.size() && runs[(start + offset + length) % runs.size()].slice == first.slice) {
					line.push_back(runs[(start + offset + length) % runs.size()].to);
					++length;
				}
				lines[first.slice].push_back(std::move(line));
				offset += length;
			}
		}
		return lines;
	}

} // namespace assets
