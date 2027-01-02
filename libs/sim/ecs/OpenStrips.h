#pragma once

// The open strips of one field, with what is worked out once for everybody who chooses among them: which lie near each
// other, and what ground their ends are on.

#include "OpenStrip.h"

#include <fields/StripKey.h>
#include <nav/MeshComponents.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ecs {

	class NavigationSystem;

	/// How many ends of strips may still be asked about before the next update of StripSystem, by everybody and for every field
	/// together. A count and never a timer, so every machine knows the same at the same update.
	struct GroundAsks {
		static constexpr std::int32_t kAnUpdate = 200;
		std::int32_t				  left = kAnUpdate; // below 0 when more was asked, which comes off the next update's
	};

	class OpenStrips {
	  public:
		/// Strips near each other.
		struct Block {
			std::int64_t bands = 0; // which ten of them
			std::int32_t segment = 0;
			/// What no strip of the block is better than: the most ground, the least way to storage, past ripe if any is, and both ends
			/// in its middle.
			OpenStrip				   atBest;
			double					   radiusMeters = 0.0; // from its middle, round both ends of every strip
			std::vector<std::uint32_t> strips;			   // indices in all(), ascending
		};

		struct Ground {
			geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
			bool						  isOnMesh = false;

			/// Ground with no label may still be stood beside (routeEndAt).
			[[nodiscard]] bool isJoinedTo(geometry::nav::ComponentLabel his) const {
				return his != geometry::nav::kNoComponent && (label != geometry::nav::kNoComponent ? label == his : isOnMesh);
			}
			bool operator==(const Ground&) const = default;
		};
		/// At a strip's first end and its last, each once it has been asked about.
		using Ends = std::array<std::optional<Ground>, 2>;

		/// In key order.
		[[nodiscard]] std::span<const OpenStrip> all() const { return strips; }
		[[nodiscard]] const OpenStrip*			 find(const fields::StripKey& key) const;
		/// Moves whenever anything all() or blocks() answers does.
		[[nodiscard]] std::uint64_t			 version() const { return changes; }
		[[nodiscard]] std::span<const Block> blocks() const { return inBlocks; }

		/// In place of the one with its key, if there is one.
		void put(const OpenStrip& strip);
		void erase(const fields::StripKey& key);
		void clear();
		/// All those of that patch (StripKey::patch), at once.
		void erasePatch(std::uint32_t patch);
		/// Whether what stands on that patch is losing its yield.
		void setPastRipe(std::uint32_t patch, bool isPastRipe);
		template <typename MetersFrom>
		void measureStorage(const MetersFrom& metersFrom) {
			for (OpenStrip& strip : strips) {
				strip.storageMeters = metersFrom(strip);
			}
			for (Block& block : inBlocks) {
				measure(block);
			}
			++changes;
		}

		/// Forgets what was asked of other ground than the mesh has now. Asked before any of what follows.
		void keepGrounds(const NavigationSystem& navigation);
		/// Null until it has been asked about.
		[[nodiscard]] const Ground* groundAt(std::size_t strip, std::size_t end) const;
		const Ground&				askGround(std::size_t strip, std::size_t end, const NavigationSystem& navigation, GroundAsks& asks);
		/// Whether both ends of that strip have been asked about, and nobody could stand at either.
		[[nodiscard]] bool isOffMesh(const fields::StripKey& key) const;
		/// Whether any end asked about so far is on ground joined to that.
		[[nodiscard]] bool isAnyJoinedTo(geometry::nav::ComponentLabel his) const;
		[[nodiscard]] bool isLookedOver() const { return endsAsked == 2 * strips.size(); }

		/// Somebody on that ground found none joined to it among the best strips: every end is to be looked at.
		void			   awaitLook(geometry::nav::ComponentLabel his);
		[[nodiscard]] bool isAwaited() const { return isLookAwaited; }
		[[nodiscard]] bool isAwaitedFrom(geometry::nav::ComponentLabel his) const;
		/// Asks about the ends not asked about yet. Whether that was all of them.
		bool lookOver(const NavigationSystem& navigation, GroundAsks& asks);

		// For a checksum of the simulation.

		/// As all() is.
		[[nodiscard]] std::span<const Ends> grounds() const { return endGrounds; }
		[[nodiscard]] std::size_t			groundsAwaitedFrom() const { return awaitedFrom.size(); }

	  private:
		Block& blockOf(const fields::StripKey& key);
		void   measure(Block& block) const;
		void   forgetGround(std::size_t strip);

		std::vector<OpenStrip> strips;
		std::vector<Block>	   inBlocks; // by bands, then segment; none empty
		std::uint64_t		   changes = 0;

		std::vector<Ends>							endGrounds;	  // as strips are
		std::vector<std::pair<Ground, std::size_t>> groundsFound; // each ground some end is on, and how many
		std::size_t									endsAsked = 0;
		std::uint64_t								groundEpoch = 0; // NavigationSystem::labelsEpoch they were asked in
		bool										isLookAwaited = false;
		std::vector<geometry::nav::ComponentLabel>	awaitedFrom; // in groundEpoch
	};

} // namespace ecs
