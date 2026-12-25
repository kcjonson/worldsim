#pragma once

#include "GroundChunks.h"

#include <globe/Frame.h>
#include <globe/Place.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <shared_mutex>
#include <span>
#include <unordered_map>
#include <vector>

namespace world::globe {

	struct ChunkNear {
		ChunkName name;
		double	  meters = 0.0;			  // from the outline, 0 for a chunk that has any of its inside
		double	  metersFromMiddle = 0.0; // of the outline
		bool	  isAhead = false;		  // within reach of where it is going
	};

	struct ChunkNameHash {
		std::size_t operator()(const ChunkName& name) const noexcept {
			const std::uint64_t mixed =
				(std::uint64_t{static_cast<std::uint32_t>(name.band)} << 32U | static_cast<std::uint32_t>(name.number)) *
				0x9E3779B97F4A7C15U;
			return static_cast<std::size_t>(mixed ^ mixed >> 32U);
		}
	};

	// Chunks' borders, frames, and neighbours, kept from one search to the next, as working them out is most of a search. What
	// hasn't been asked for in a while is dropped. For any number of threads at once: none waits for another to work one out.
	class ChunkBorders {
	  public:
		explicit ChunkBorders(const GroundChunks& chunks)
			: allChunks(chunks) {}

		// In metres from the planet's centre.
		struct Border {
			geometry::globe::Frame	frame;
			std::vector<glm::dvec3> corners; // a few of its points
			glm::dvec3				middle{0.0};
			double					reachMeters = 0.0;	// from its middle to its farthest ground, or a little more
			double					insideMeters = 0.0; // from its middle, where all the ground is its own
			std::vector<ChunkName>	neighbours;

			// The box round its corners in its frame.
			glm::dvec2 low{0.0};
			glm::dvec2 high{0.0};
		};

		// Holds off the dropping while it lasts, so it is for one search. A thread has one at a time.
		class Reading {
		  public:
			explicit Reading(ChunkBorders& borders)
				: borders(borders),
				  lock(borders.mutex) {}

			// Good until the next call.
			const Border& of(ChunkName name);

		  private:
			ChunkBorders&						borders;
			std::shared_lock<std::shared_mutex> lock;
		};

		geometry::globe::Frame frame(ChunkName name) { return Reading(*this).of(name).frame; }

		// The place so many metres east and south of a chunk's middle.
		geometry::globe::Place place(ChunkName name, const glm::dvec2& meters) { return frame(name).toPlace(meters); }

		const GroundChunks& chunks() const { return allChunks; }

		std::int64_t workedOut() const { return made; }
		std::size_t	 kept() const;

	  private:
		// After so many new ones, those that nobody asked for since the last time go.
		static constexpr int kNewBeforeDropping = 1024;

		struct Entry {
			explicit Entry(Border border)
				: border(std::move(border)) {}

			Border					  border;
			mutable std::atomic<bool> isAskedFor{true}; // since the last time some were dropped
		};

		void keep(ChunkName name, Border border);

		const GroundChunks&									allChunks;
		mutable std::shared_mutex							mutex;
		std::unordered_map<ChunkName, Entry, ChunkNameHash> entries;
		int													newOnes = 0;
		std::atomic<std::int64_t>							made = 0;
	};

	// Where an outline goes from here, x east and y south at its middle, and how far to each side of all it passes over.
	struct GroundAhead {
		glm::dvec2 meters{0.0};
		double	   marginMeters = 0.0;
	};

	// Chunks to find as far out as `meters`, where that is farther than the rest are looked for.
	struct ChunksHeld {
		std::span<const ChunkName> names; // sorted
		double					   meters = 0.0;
	};

	// Every chunk with ground within `meters` of an outline or inside it, or ahead of it, the nearest to its middle first. The
	// outline is one place, the two ends of a line, or the corners of a shape that doesn't cross itself, all within a
	// sixteenth of the way round the planet of each other. Distances are never too long, so none that belongs is left out.
	// They are up to kChunksNearSlackMeters short, and those from a wide outline a little more: by a hundredth for one that
	// reaches a sixtieth of the way round to each side of its middle. So a chunk that barely misses may be there.
	//
	// It goes from chunk to neighbour, so a pole, longitude 0, and a chunk with many neighbours are nothing special to it.
	inline constexpr double kChunksNearSlackMeters = 2.0;
	std::vector<ChunkNear>	chunksNear(
		 ChunkBorders&							 borders,
		 std::span<const geometry::globe::Place> outline,
		 double									 meters,
		 const GroundAhead&						 ahead = {},
		 const ChunksHeld&						 held = {}
	 );

	// The same for a search that comes once.
	std::vector<ChunkNear>
	chunksNear(const GroundChunks& chunks, std::span<const geometry::globe::Place> outline, double meters, const GroundAhead& ahead = {});

} // namespace world::globe
