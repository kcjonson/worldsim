#include "ChunkGround.h"

#include "BiomeContest.h"
#include "GroundSpecks.h"
#include "MeshSlope.h"
#include "SeaPatch.h"
#include "WaterDepth.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace world::globe {

	using geometry::globe::GroundLine;
	using geometry::globe::GroundPatch;
	using geometry::globe::WaterOutline;

	namespace {

		// Part of the planet round a spot, by straight lines through it, in metres.
		struct Cap {
			glm::dvec3 middle{0.0};
			double	   reach = 0.0;
		};

		Cap capOver(const glm::dvec3& middle, const std::vector<glm::dvec3>& corners) {
			Cap out{.middle = middle};
			for (const glm::dvec3& corner : corners) {
				out.reach = std::max(out.reach, glm::length(corner - middle));
			}
			return out;
		}

		// The patches that may have ground within kChunkWaterMeters of the chunk. What takes them can't look right round the
		// planet. A cap smaller than half of it has all the ground between its corners, so none that matters is left out.
		std::vector<GroundPatch> inReach(const ChunkGroundArgs& args, std::span<const GroundPatch> patches) {
			std::vector<GroundPatch> out;
			if (patches.empty()) {
				return out;
			}
			const GroundMesh& mesh = args.chunks.mesh();
			const double	  radius = mesh.rows().radiusMeters();
			const auto		  spotToward = [&](const glm::dvec3& direction) {
				   return direction * (radius / glm::length(direction));
			};
			std::vector<glm::dvec3> corners;
			for (const MeshPoint& point : args.chunks.border(args.name)) {
				corners.push_back(spotToward(glm::dvec3(directionOf(mesh.place(point)))));
			}
			const Cap chunk = capOver(args.chunks.frame(args.name).up() * radius, corners);
			for (const GroundPatch& patch : patches) {
				corners.clear();
				glm::dvec3 sum(0.0);
				for (const std::vector<geometry::globe::Place>& loop : patch.loops) {
					for (const geometry::globe::Place& place : loop) {
						corners.push_back(spotToward(glm::dvec3(directionOf(place))));
						sum += corners.back();
					}
				}
				if (corners.empty()) {
					continue;
				}
				const bool hasMiddle = glm::length(sum) > 0.0;
				const Cap  water = capOver(hasMiddle ? spotToward(sum) : corners.front(), corners);
				const bool isSmall = water.reach < radius;
				if (!isSmall || glm::length(water.middle - chunk.middle) <= water.reach + chunk.reach + kChunkWaterMeters) {
					out.push_back(patch);
				}
			}
			return out;
		}

		// Of values for each point of a window, those of some of its points.
		template <typename Value>
		std::vector<Value> ofPoints(const std::vector<Value>& values, const MeshWindow& window, const MeshWindow& points) {
			const std::size_t  each = values.size() / window.size();
			std::vector<Value> out;
			out.reserve(points.size() * each);
			for (std::int64_t row = points.firstRow(); row <= points.lastRow(); ++row) {
				const MeshWindow::Run& run = window.run(row);
				const std::int64_t	   first = run.within(points.run(row).first);
				const std::int64_t	   count = points.run(row).count;
				const std::int64_t	   beforeEnd = std::min(count, run.count - first);
				const auto			   add = [&](std::int64_t from, std::int64_t to) {
					const auto start = values.begin() + static_cast<std::ptrdiff_t>(run.offset * each);
					out.insert(out.end(), start + from * static_cast<std::ptrdiff_t>(each), start + to * static_cast<std::ptrdiff_t>(each));
				};
				add(first, first + beforeEnd);
				add(0, count - beforeEnd); // round a pole
			}
			return out;
		}

		// The land and the water of a smaller window.
		void cutTo(const MeshWindow& smaller, const MeshWindow& window, BiomeRegions& biomes) {
			const auto cut = [&](std::vector<float>& values) {
				if (!values.empty()) {
					values = ofPoints(values, window, smaller);
				}
			};
			for (std::vector<BiomeRegions::Region>* regions : {&biomes.land, &biomes.water}) {
				for (BiomeRegions::Region& region : *regions) {
					cut(region.meters);
				}
			}
			cut(biomes.sea);
		}

		std::size_t linksHeld(const WaterOutline& water) {
			return water.shores.capacity() + water.coveredBorder.capacity() + water.shoresBeyond.capacity();
		}

		// How far into it each point of the window is. Empty without any.
		std::vector<float> takeSea(BiomeRegions& biomes, const MeshWindow& window) {
			return biomes.allWater ? std::vector<float>(window.size(), kFarthestFromEdge) : std::move(biomes.sea);
		}

		// Joins water into the chunk's part of its outline.
		class ChunkOutliner {
		  public:
			ChunkOutliner(const ChunkGroundArgs& args, const MeshWindow& window)
				: mesh(args.chunks.mesh()),
				  near(args.chunks.window(args.name, kShoresBeyondMeters)) {
				for (const MeshPoint& point : args.chunks.border(args.name)) {
					ground.loops.front().push_back(mesh.place(point));
				}
				for (const ChunkName neighbour : args.chunks.neighbours(args.name)) {
					const std::vector<MeshPoint> border = args.chunks.border(neighbour);
					for (std::size_t i = 0; i < border.size(); ++i) {
						const MeshPoint& from = border[i];
						const MeshPoint& to = border[(i + 1) % border.size()];
						if (window.has(from) || window.has(to)) {
							neighbourBorders.push_back({.from = mesh.place(from), .to = mesh.place(to)});
						}
					}
				}
			}

			WaterOutline of(std::span<const GroundPatch> patches, bool hasShoresBeyond) const {
				WaterOutline outline = geometry::globe::waterOutline(
					{.planet = mesh.planet(), .water = patches, .chunk = ground, .neighbourBorders = neighbourBorders}
				);
				std::erase_if(outline.shoresBeyond, [&](const geometry::globe::ShoreLink& shore) {
					return !hasShoresBeyond || !isNear(shore.from) || !isNear(shore.to);
				});
				outline.shoresBeyond.shrink_to_fit(); // = {} would keep the memory
				outline.shores.shrink_to_fit();
				outline.coveredBorder.shrink_to_fit();
				return outline;
			}

		  private:
			bool isNear(const geometry::globe::Place& place) const {
				const RoughSpot	   rough = roughSpot(mesh.rows().radiusMeters(), glm::dvec3(directionOf(place)));
				const auto		   between = mesh.rows().rowsRound(rough.northMeters);
				const std::int64_t row = between.row + (between.share < 0.5 ? 0 : 1);
				const auto		   points = static_cast<double>(mesh.rows().pointsIn(row));
				return near.has({.row = row, .index = static_cast<std::int64_t>(std::floor(rough.turn * points + 0.5))});
			}

			const GroundMesh&		mesh;
			MeshWindow				near;
			GroundPatch				ground{.loops = {{}}};
			std::vector<GroundLine> neighbourBorders;
		};

		ChunkGround makeGround(const ChunkGroundArgs& args, const MeshWindow& window, BiomeRegions biomes, PointBiomes pointBiomes) {
			const GroundChunks& chunks = args.chunks;
			const GroundMesh&	mesh = chunks.mesh();

			std::vector<float>			   sea = takeSea(biomes, window);
			std::vector<GroundPatch>	   deep = inReach(args, args.water);
			const std::vector<GroundPatch> waded = inReach(args, args.wadedWater);
			std::vector<GroundPatch>	   water = deep;
			water.insert(water.end(), waded.begin(), waded.end());
			std::vector<float> depth = waterDepth(mesh, window, water);
			if (!sea.empty()) {
				GroundPatch patch = seaPatch(mesh, window, sea);
				if (!patch.loops.empty()) {
					water.push_back(patch);
					deep.push_back(std::move(patch));
				}
			}

			ChunkGround out{.name = args.name, .points = chunks.window(args.name), .amounts = {}, .biomes = std::move(pointBiomes)};
			if (!water.empty()) {
				const ChunkOutliner outliner(args, window);
				out.water = outliner.of(water, true);
				if (!waded.empty()) {
					out.wadedWater = outliner.of(waded, false);
					if (!out.wadedWater.shores.empty() || !out.wadedWater.coveredBorder.empty()) {
						out.deepWater = outliner.of(deep, false);
					}
				}
			}

			if (depth.empty()) {
				depth = std::move(sea);
			} else if (!sea.empty()) {
				for (std::size_t number = 0; number < depth.size(); ++number) {
					depth[number] = std::max(depth[number], sea[number]);
				}
			}
			GroundCover cover =
				groundCover({.mesh = mesh, .window = window, .biomes = biomes, .depth = depth, .worldSeed = args.planet.world().params.seed}
				);
			dropSpecks(cover, mesh, window);
			out.edges = groundEdges({.chunks = chunks, .name = args.name, .window = window, .cover = cover});

			out.amounts = ofPoints(cover.amounts, window, out.points);
			out.noiseSamples = biomes.noiseSamples + cover.noiseSamples;
			return out;
		}

	} // namespace

	std::size_t ChunkGround::bytes() const {
		return amounts.capacity() + biomes.bytes() + edges.runs.capacity() * sizeof(GroundEdges::Run) +
			   edges.steps.capacity() * sizeof(GroundEdges::Step) +
			   static_cast<std::size_t>(points.lastRow() - points.firstRow() + 1) * sizeof(MeshWindow::Run) +
			   (linksHeld(water) + linksHeld(deepWater) + linksHeld(wadedWater)) * sizeof(geometry::globe::ShoreLink);
	}

	ChunkGround makeChunkGround(const ChunkGroundArgs& args) {
		const MeshWindow wide = args.chunks.window(args.name, kBiomesBeyondMeters + kSlopeBeyondMeters);
		const MeshWindow window = args.chunks.window(args.name, kGroundEdgeMeters);
		BiomeRegions	 biomes = biomeRegions({.mesh = args.chunks.mesh(), .window = wide, .planet = args.planet});
		PointBiomes		 pointBiomes(wide, args.chunks.window(args.name, kBiomesBeyondMeters), biomes.biomes);
		cutTo(window, wide, biomes);
		return makeGround(args, window, std::move(biomes), std::move(pointBiomes));
	}

	ChunkWater makeChunkWater(const ChunkGroundArgs& args) {
		const GroundMesh&		 mesh = args.chunks.mesh();
		const MeshWindow		 wide = args.chunks.window(args.name, kGroundEdgeMeters + kSlopeBeyondMeters);
		const MeshWindow		 window = args.chunks.window(args.name, kGroundEdgeMeters);
		const BiomeRegionsArgs	 regions{.mesh = mesh, .window = wide, .planet = args.planet};
		ChunkWater				 out;
		std::vector<GroundPatch> water = inReach(args, args.water);
		std::ranges::copy(inReach(args, args.wadedWater), std::back_inserter(water));
		if (hasBiomeWater(regions)) {
			BiomeRegions biomes = biomeRegions(regions);
			cutTo(window, wide, biomes);
			out.biomes.emplace(wide, window, biomes.biomes);
			if (GroundPatch sea = seaPatch(mesh, window, takeSea(biomes, window)); !sea.loops.empty()) {
				water.push_back(std::move(sea));
			}
		}
		if (!water.empty()) {
			out.outline = ChunkOutliner(args, window).of(water, true);
		}
		return out;
	}

	ChunkGround makeChunkGround(const ChunkGroundArgs& args, const MeshWindow& window) {
		BiomeRegions biomes = biomeRegions({.mesh = args.chunks.mesh(), .window = window, .planet = args.planet});
		PointBiomes	 pointBiomes(window, args.chunks.window(args.name, kBiomesBeyondMeters), biomes.biomes);
		return makeGround(args, window, std::move(biomes), std::move(pointBiomes));
	}

} // namespace world::globe
