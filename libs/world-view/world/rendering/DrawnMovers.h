#pragma once

// Where colonists and animals are drawn (docs/technical/simulation-threading.md). Each update of the simulation is
// recorded once, and whatever draws a mover, or follows one on the screen, asks here and not the simulation, so the
// picture can run behind the simulation and blend between two of its updates.

#include <ecs/CreaturePose.h>
#include <ecs/EntityID.h>
#include <ecs/components/FacingDirection.h>
#include <world/coordinates/WorldPoint.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace ecs {
	class World;
}

namespace worldview {

	/// A mover as it is drawn at one moment.
	struct DrawnMover {
		/// What it has in both arms: a packaged thing it lifted, or an armful of one two-hand good.
		struct Load {
			ecs::EntityID crate = ecs::kInvalidEntity; ///< the packaged thing; none for an armful
			uint32_t	  defNameId = 0;			   ///< what is in the crate, or what the armful is of
			uint32_t	  quantity = 0;				   ///< of an armful
			ecs::EntityID uniqueItem = ecs::kInvalidEntity; ///< the armful's one unique thing
			bool		  operator==(const Load&) const = default;
		};

		world::WorldPoint					  place;
		float								  headingRadians = 0.0F; ///< ecs::Rotation's
		float								  speed = 0.0F;			 ///< metres a second of play
		std::optional<ecs::CardinalDirection> facing;				 ///< none for a mover with no FacingDirection
		ecs::CreaturePose					  pose;
		std::optional<Load>					  load;

		/// Where it is seen: where its pose puts it (a bed, a chair), else its place.
		[[nodiscard]] world::WorldPoint drawnAt() const { return pose.point.value_or(place); }
	};

	/// The last updates of every mover. Times are seconds of play since the record began, which stand still in a pause.
	/// A mover is an entity with an AgentRadius; one that is gone from the world is gone from here at the next record.
	/// A pose views action values and item definitions (ecs::CreaturePose), so those must outlive the records. The asset
	/// registry's may be cleared or loaded again: the next record() drops every older one, and until then nothing may be
	/// asked for.
	class DrawnMovers {
	  public:
		/// Takes every mover as it is now, `seconds` of play after the last record. One of no time (a pause) replaces the
		/// last, and one moved more than 0.25 m by hand in it loses his older records, so he shows at his new place at once.
		void record(ecs::World& world, double seconds);

		/// The time of the last record.
		[[nodiscard]] double latest() const { return clock; }

		/// The time the picture shows, which shown() answers for.
		void				 showAt(double seconds);
		[[nodiscard]] double shownTime() const { return shownSeconds; }

		/// `entity` as the picture shows it; none for what is no mover.
		[[nodiscard]] std::optional<DrawnMover> shown(ecs::EntityID entity) const { return at(entity, shownSeconds); }

		/// Whether a mover, as the picture shows it, has the packaged thing `crate` in its arms. The thing is then drawn
		/// there and nowhere else, whatever the simulation has done with it since.
		[[nodiscard]] bool carries(ecs::EntityID crate) const;

		/// `entity` at a time, blended between the records on either side of it. A time past the last record is the last,
		/// and one before the first it has is the first. It is never blended across a jump: it stays where it was until
		/// the record that has it elsewhere.
		[[nodiscard]] std::optional<DrawnMover> at(ecs::EntityID entity, double seconds) const;

	  private:
		// The picture runs 50 ms of real time behind, which at 10x is ten ticks of 0.05 s of play: eleven records, and one
		// over.
		static constexpr std::size_t kRecordsKept = 12;

		struct Record {
			DrawnMover mover;
			double	   seconds = 0.0;
			bool	   jumped = false; ///< it did not walk here from the record before
		};

		/// One mover's records, the oldest overwritten by the newest.
		class History {
		  public:
			void						add(const DrawnMover& mover, double seconds);
			[[nodiscard]] std::size_t	size() const { return count; }
			/// The record so many before the newest.
			[[nodiscard]] const Record& back(std::size_t steps) const { return records[(newest + kRecordsKept - steps) % kRecordsKept]; }
			[[nodiscard]] bool			hasCrate() const;

			uint64_t recording = 0; ///< the last record() that found it in the world

		  private:
			std::array<Record, kRecordsKept> records;
			std::size_t						 newest = 0;
			std::size_t						 count = 0;
		};

		[[nodiscard]] static bool		isJump(const DrawnMover& before, const DrawnMover& after, double seconds);
		[[nodiscard]] static DrawnMover between(const Record& earlier, const Record& later, double seconds);

		void findCarried();

		std::unordered_map<ecs::EntityID, History> histories;
		std::vector<ecs::EntityID>				   crateCarriers; ///< movers with a crate in any record kept
		std::vector<ecs::EntityID>				   carried;		  ///< the crates in arms at the time shown, sorted
		double									   clock = 0.0;
		double									   shownSeconds = 0.0;
		uint64_t								   recording = 0;
		uint64_t								   registryGeneration = 0;
	};

} // namespace worldview
