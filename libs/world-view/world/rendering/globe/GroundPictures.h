#pragma once

#include "ChunkPicture.h"
#include "GroundCamera.h"

#include <globe/Place.h>
#include <world/chunk/ChunkJobs.h>
#include <world/globe/GroundKeeper.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace worldview::globe {

	struct GroundPicturesArgs {
		world::globe::GroundKeeper& keeper;

		// A chunk's picture from its ground and its neighbours', called on several workers at once.
		using Make = std::function<
			ChunkPicture(const world::globe::ChunkGround& ground, std::span<const world::globe::ChunkGround* const> neighbours)>;
		Make make;
	};

	// Keeps the ground round a view made, and the pictures it is drawn from. A chunk's shores are drawn by its neighbours' too,
	// so its picture waits for their ground, and is made again when any of it is. Until then the old one stays.
	class GroundPictures {
	  public:
		using ChunkName = world::globe::ChunkName;
		using Picture = std::shared_ptr<const ChunkPicture>;

		explicit GroundPictures(GroundPicturesArgs args);
		~GroundPictures();
		GroundPictures(const GroundPictures&) = delete;
		GroundPictures& operator=(const GroundPictures&) = delete;

		// Holds what the camera shows and is about to, by how fast it goes over the ground, x east and y south.
		void look(const GroundCamera& camera, const glm::dvec2& metersPerSecond);

		// Once a frame, after the keeper's update.
		void update();

		// The chunks the camera shows, the nearest to its middle first.
		std::vector<ChunkName> inView(const GroundCamera& camera) const;

		// Those of these chunks that are made.
		std::vector<Picture> of(std::span<const ChunkName> names) const;

		// Those of the chunks in view, and then of the ones it is about to show.
		std::vector<Picture> all() const { return of(wanted); }

		// The chunks that can't be drawn, and why.
		const std::map<ChunkName, std::string>& failures() const { return failed; }

	  private:
		struct Making {
			world::ChunkJob<Picture> job;
			Picture					 picture;
			bool					 isAskedFor = false; // of the ground there is now
		};
		void askFor(ChunkName name);

		world::globe::GroundKeeper&					 keeper;
		GroundPicturesArgs::Make					 make;
		std::shared_ptr<world::globe::GroundChanges> changes;

		std::vector<geometry::globe::Place>				  corners; // of the view
		glm::dvec2										  speed{0.0};
		double											  pictureMeters = 0.0; // round the view, that pictures are made for
		std::optional<world::globe::GroundKeeper::HoldId> view;
		std::map<ChunkName, Making>						  made; // of those wanted
		std::vector<ChunkName>							  wanted;
		std::map<ChunkName, std::string>				  failed;
	};

} // namespace worldview::globe
