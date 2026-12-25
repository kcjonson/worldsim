#pragma once

#include <world/Biome.h>
#include <world/Surface.h>
#include <world/chunk/SurfaceFieldParams.h>
#include <world/globe/BiomeContest.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/GroundAnswers.h>
#include <world/globe/GroundChunks.h>
#include <world/globe/MeshTriangle.h>

#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/WaterOutline.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace assets::globe {

	// How much further than the border GroundAround::metersToBorder may be.
	inline constexpr double kBorderSlackMeters = 5.0;

	// How far off water has a say in what the land is, with room for the mesh points that a spot goes by.
	inline constexpr double kWaterByLandMeters = 12.0;

	// The ground in a chunk and past its border, as whatever grows there finds it. An answer comes from the place alone: any two
	// chunks give the same for one place, so neither has to ask the other what grows by their border. What the chunk's own
	// ground holds is read from it. The rest is made a square at a time, where it is asked for. Not for two threads at once.
	class GroundAround {
	  public:
		struct Args {
			const world::globe::GroundChunks&			  chunks;
			const worldgen::globe::PlanetBiomes&		  planet;
			std::span<const geometry::globe::GroundPatch> water; // all within `meters` of the chunk; more changes nothing
			std::span<const geometry::globe::GroundPatch> wadedWater;
			const world::globe::ChunkGround&			  ground;
			const world::globe::GroundAnswers&			  answers;
			const world::SurfaceFieldParams&			  field;

			// How far past the border it is asked about, and kWaterByLandMeters more where that is about the land.
			double meters = 0.0;
		};
		explicit GroundAround(const Args& args);
		~GroundAround();

		const geometry::globe::Frame& frame() const { return flat; }

		// How far past the border a spot of another chunk is, or up to kBorderSlackMeters more, so that what is within reach of it is told
		// from what may not be. A spot of the chunk's own is told the same way.
		double metersToBorder(const glm::dvec2& at) const;

		// Of the nearest mesh point, as GroundAnswers has it.
		world::Biome biomeAt(const geometry::globe::Place& place);

		// By the water before its shores are thinned, which moves them by a centimetre.
		bool isWet(const geometry::globe::Place& place);

		// Whether there is any such ground, or water, within so many metres.
		bool isNear(const geometry::globe::Place& place, world::Surface surface, double meters);

	  private:
		// A river's or a pond's patch in a flat frame of its own, so that a place is in it or not whoever asks.
		class Patch;
		// Some of the mesh, with what stands at its points.
		struct Square;

		Square&						  squareWith(const world::globe::MeshPoint& point);
		world::Biome				  biomeOf(const world::globe::MeshPoint& point);
		bool						  isInSea(const world::globe::MeshTriangle& triangle);
		std::optional<world::Surface> landAt(const geometry::globe::Place& place);

		// Whether the water that mud lies by can be within so many metres of a spot. Only where the chunk's own ground can't
		// tell is it yes for want of knowing.
		bool mayHaveMud(const geometry::globe::Place& place, double meters);
		void markWater();

		// The cells of ground that a box comes into, of those there are.
		template <typename Visit>
		void eachCell(const glm::dvec2& low, const glm::dvec2& high, const Visit& visit) const;

		Args											 args;
		geometry::globe::Frame							 flat;
		std::vector<glm::dvec2>							 border; // every few points of it
		std::vector<Patch>								 patches;
		std::vector<const geometry::globe::GroundPatch*> water; // the same, as they came
		std::optional<world::Biome>						 all;	// where there is one biome in all that the chunk holds

		// The patches by the cells of ground that they come into.
		glm::dvec2								corner{0.0};
		std::int64_t							columns = 0;
		std::int64_t							rows = 0;
		std::vector<std::vector<std::uint32_t>> cells;
		std::vector<std::uint8_t>				isByWater; // once asked for: whether a cell has any water within kMudMeters

		std::map<std::pair<std::int64_t, std::int64_t>, std::unique_ptr<Square>> squares;
	};

} // namespace assets::globe
