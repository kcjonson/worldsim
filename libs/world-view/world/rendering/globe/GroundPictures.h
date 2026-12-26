#pragma once

#include "ChunkPicture.h"
#include "GroundCamera.h"

#include <globe/Place.h>
#include <globe/SpaceGrid.h>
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

	// Whether anything of the ground in a box can show: by either of these, or all of it where `lasting` is empty.
	struct CanShow {
		using Ask = std::function<bool(const geometry::globe::SpaceBox&)>;

		// What the answers of `lasting` hang on. They are kept while it stays the same.
		struct Version {
			const void*	  source = nullptr;
			std::uint64_t epoch = 0;
			std::int64_t  reachMillimeters = 0;

			bool operator==(const Version&) const = default;
		};

		Version version;
		Ask		lasting;
		Ask		passing; // asked at each look, and may be empty
	};

	struct GroundPicturesArgs {
		world::globe::GroundKeeper& keeper;

		// A chunk's picture from its ground and its neighbours', called on several workers at once, and never once the pictures
		// have gone.
		using Make = std::function<
			ChunkPicture(const world::globe::ChunkGround& ground, std::span<const world::globe::ChunkGround* const> neighbours)>;
		Make make;
	};

	// Keeps the ground round a view made, and the pictures it is drawn from. A chunk's shores are drawn by its neighbours' too,
	// so its picture waits for their ground, and is made again when any of it is. Until then the old one stays, and those of
	// neighbours change in one update.
	//
	// One whose making throws is tried again after as many updates as ground is, and as often. Its neighbours don't wait for
	// that. Given up, it stays as it was until its ground or a neighbour's is made again, or it goes out of reach and comes back.
	class GroundPictures {
	  public:
		using ChunkName = world::globe::ChunkName;
		using Picture = std::shared_ptr<const ChunkPicture>;

		explicit GroundPictures(GroundPicturesArgs args);
		// Waits for the pictures a worker is in the middle of, at most one each.
		~GroundPictures();
		GroundPictures(const GroundPictures&) = delete;
		GroundPictures& operator=(const GroundPictures&) = delete;

		// Holds what the camera shows and is about to, by how fast it goes over the ground, x east and y south. A chunk that
		// can't show is passed over, unless a neighbour that can is drawn from its ground.
		void look(const GroundCamera& camera, const glm::dvec2& metersPerSecond, CanShow canShow = {});

		// Where the view may jump to at any moment. What it would show there as it looks now has its pictures made too, after
		// all it shows or is about to. One within a kilometre of the view has the ground there held, and one further off is drawn
		// from what others hold. A place is looked round again when it has moved a few metres, or the view's size or what can show
		// has changed.
		void standBy(std::span<const geometry::globe::Place> places);

		// Once a frame, after the keeper's update.
		void update();

		// The chunks the camera shows that can, the nearest to its middle first.
		std::vector<ChunkName> inView(const GroundCamera& camera) const;

		// Those of these chunks that are made.
		std::vector<Picture> of(std::span<const ChunkName> names) const;

		// Those of the chunks in view, then of the ones it is about to show, and then of those standing by.
		std::vector<Picture> all() const { return of(wanted); }

		// How often a place was looked round for what stands by.
		std::int64_t standByLooks() const { return looks; }

		// The chunks that can't be drawn, and why.
		const std::map<ChunkName, std::string>& failures() const { return failed; }

	  private:
		struct Making {
			world::ChunkJob<Picture> job;
			Picture					 picture;
			Picture					 next;				 // made, and waiting for its neighbours
			bool					 isAskedFor = false; // of the ground there is now
			bool					 canWait = false;	 // as it was asked for
			int						 attempts = 0;		 // that threw
			int						 updatesToWait = 0;	 // before the next try

			// Neighbours' new pictures wait for it.
			bool isBeingRemade() const { return picture != nullptr && next == nullptr && attempts == 0 && (!isAskedFor || job.valid()); }
		};
		struct Showing {
			geometry::globe::SpaceBox box;
			bool					  isLasting = false;
		};
		bool shows(ChunkName name) const;
		void askFor(ChunkName name, bool canWait);
		void takeFinished(ChunkName name, Making& making);
		void showNext();

		world::globe::GroundKeeper&					 keeper;
		GroundPicturesArgs::Make					 make;
		std::shared_ptr<world::globe::GroundChanges> changes;

		struct StandBy {
			geometry::globe::Place							  place;
			std::vector<ChunkName>							  chunks;
			std::optional<world::globe::GroundKeeper::HoldId> hold;
		};
		void letGo(StandBy& place);

		std::vector<geometry::globe::Place>				  corners; // of the view
		std::optional<GroundCamera>						  looking;
		std::vector<StandBy>							  standing;
		glm::dvec2										  standingHalfMeters{0.0}; // of the view they were looked round for
		CanShow::Version								  standingVersion{};
		std::int64_t									  looks = 0;
		CanShow											  canShow;
		mutable std::map<ChunkName, Showing>			  showing; // as asked for this version
		glm::dvec2										  speed{0.0};
		double											  pictureMeters = 0.0; // round the view, that pictures are made for
		std::optional<world::globe::GroundKeeper::HoldId> view;
		std::map<ChunkName, Making>						  made; // of those wanted
		std::vector<ChunkName>							  wanted;
		std::map<ChunkName, std::string>				  failed;
		world::LetGoJobs<Picture>						  letGoOf; // last, so that no job outlives what `make` reads
	};

} // namespace worldview::globe
