#include "ChunkGround.h"

#include "BiomeContest.h"
#include "MeshSlope.h"
#include "SeaPatch.h"
#include "WaterDepth.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace world::globe {

	using geometry::globe::GroundLine;
	using geometry::globe::GroundPatch;
	using geometry::globe::Place;

	namespace {

		ChunkGround::Step stepBetween(const Place& from, const Place& to) {
			// Thinning makes no line longer than kLongestThinnedLineMeters, and places are at most 3 times as far apart as the
			// ground between them.
			static_assert(geometry::globe::kLongestThinnedLineMeters * 3000.0 < 32767.0);
			return {
				static_cast<std::int16_t>(to.x - from.x), static_cast<std::int16_t>(to.y - from.y), static_cast<std::int16_t>(to.z - from.z)
			};
		}

		void joinIntoRuns(std::span<const GroundEdge> edges, ChunkGround& out) {
			struct Ends {
				std::size_t arriving = 0;
				std::size_t leaving = 0;
				std::size_t next = 0;
			};
			std::unordered_map<Place, Ends> ends;
			for (std::size_t i = 0; i < edges.size(); ++i) {
				++ends[edges[i].to].arriving;
				Ends& from = ends[edges[i].from];
				++from.leaving;
				from.next = i;
			}
			const auto goesOn = [&](const Place& place) {
				const Ends& at = ends.at(place);
				return at.arriving == 1 && at.leaving == 1;
			};
			std::vector<bool> done(edges.size(), false);
			const auto		  follow = [&](std::size_t start) {
				   ChunkGround::EdgeRun run{
						   .start = edges[start].from,
						   .firstStep = static_cast<std::uint32_t>(out.edgeSteps.size()),
						   .left = edges[start].left,
						   .right = edges[start].right
				   };
				   for (std::size_t i = start; !done[i];) {
					   done[i] = true;
					   out.edgeSteps.push_back(stepBetween(edges[i].from, edges[i].to));
					   if (!goesOn(edges[i].to)) {
						   break;
					   }
					   i = ends.at(edges[i].to).next;
				   }
				   run.stepCount = static_cast<std::uint32_t>(out.edgeSteps.size()) - run.firstStep;
				   out.edges.push_back(run);
			};
			out.edgeSteps.reserve(edges.size());
			for (std::size_t i = 0; i < edges.size(); ++i) {
				if (!goesOn(edges[i].from)) {
					follow(i);
				}
			}
			for (std::size_t i = 0; i < edges.size(); ++i) {
				if (!done[i]) {
					follow(i);
				}
			}
			out.edges.shrink_to_fit();
		}

	} // namespace

	std::size_t ChunkGround::bytes() const {
		return amounts.capacity() + edges.capacity() * sizeof(EdgeRun) + edgeSteps.capacity() * sizeof(Step) +
			   static_cast<std::size_t>(points.lastRow() - points.firstRow() + 1) * sizeof(MeshWindow::Run) +
			   (water.shores.capacity() + water.coveredBorder.capacity() + water.shoresBeyond.capacity()) *
				   sizeof(geometry::globe::ShoreLink);
	}

	ChunkGround makeChunkGround(const ChunkGroundArgs& args) {
		const GroundChunks& chunks = args.chunks;
		const GroundMesh&	mesh = chunks.mesh();
		const MeshWindow	window = chunks.window(args.name, kGroundEdgeMeters);
		const BiomeRegions	biomes = biomeRegions({.mesh = mesh, .window = window, .planet = args.planet});

		std::vector<float> sea = biomes.sea;
		if (biomes.allWater) {
			sea.assign(window.size(), kFarthestFromEdge);
		}
		std::vector<GroundPatch> water(args.water.begin(), args.water.end());
		if (!sea.empty()) {
			GroundPatch patch = seaPatch(mesh, window, sea);
			if (!patch.loops.empty()) {
				water.push_back(std::move(patch));
			}
		}

		ChunkGround out{.name = args.name, .points = chunks.window(args.name)};
		if (!water.empty()) {
			GroundPatch ground{.loops = {{}}};
			for (const MeshPoint& point : chunks.border(args.name)) {
				ground.loops.front().push_back(mesh.place(point));
			}
			std::vector<GroundLine> neighbourBorders;
			for (const ChunkName neighbour : chunks.neighbours(args.name)) {
				const std::vector<MeshPoint> border = chunks.border(neighbour);
				for (std::size_t i = 0; i < border.size(); ++i) {
					const MeshPoint& from = border[i];
					const MeshPoint& to = border[(i + 1) % border.size()];
					if (window.has(from) || window.has(to)) {
						neighbourBorders.push_back({.from = mesh.place(from), .to = mesh.place(to)});
					}
				}
			}
			out.water = geometry::globe::waterOutline(
				{.planet = mesh.planet(), .water = water, .chunk = ground, .neighbourBorders = neighbourBorders}
			);
			out.water.shoresBeyond = {};
			out.water.shores.shrink_to_fit();
			out.water.coveredBorder.shrink_to_fit();
		}

		std::vector<float> depth = waterDepth(mesh, window, args.water);
		if (depth.empty()) {
			depth = std::move(sea);
		} else if (!sea.empty()) {
			for (std::size_t number = 0; number < depth.size(); ++number) {
				depth[number] = std::max(depth[number], sea[number]);
			}
		}
		const GroundCover cover =
			groundCover({.mesh = mesh, .window = window, .biomes = biomes, .depth = depth, .worldSeed = args.planet.world().params.seed});
		joinIntoRuns(groundEdges({.chunks = chunks, .name = args.name, .window = window, .cover = cover}), out);

		constexpr std::size_t kGrounds = kGroundSurfaces.size();
		out.amounts.reserve(out.points.size() * kGrounds);
		for (std::int64_t row = out.points.firstRow(); row <= out.points.lastRow(); ++row) {
			out.points.eachIn(row, [&](std::int64_t index, double, std::size_t) {
				const std::size_t from = window.number({.row = row, .index = index}) * kGrounds;
				out.amounts.insert(
					out.amounts.end(),
					cover.amounts.begin() + static_cast<std::ptrdiff_t>(from),
					cover.amounts.begin() + static_cast<std::ptrdiff_t>(from + kGrounds)
				);
			});
		}
		out.noiseSamples = biomes.noiseSamples + cover.noiseSamples;
		return out;
	}

} // namespace world::globe
