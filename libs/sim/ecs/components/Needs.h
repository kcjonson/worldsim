#pragma once

#include <assets/Entries.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ecs {

	/// The hand-written needs code's handle for the needs it names, each resolved at load to its slot in the creature's
	/// need list (NeedLevels). A creature's list holds whatever needs its behaviors bring; these are only the ones the old
	/// code reaches by name.
	enum class NeedType : uint8_t {
		Hunger = 0,
		Thirst,
		Energy,
		Bladder,
		Digestion,
		Hygiene,
		Recreation,
		Temperature,
		Count
	};

	inline constexpr std::size_t kNeedTypeCount = static_cast<std::size_t>(NeedType::Count);

	/// The most needs a creature has, held inline so no creature's needs are on the heap.
	inline constexpr std::size_t kNeedCapacity = 16;

	/// One bit per slot of a creature's need list.
	using NeedMask = uint16_t;
	static_assert(kNeedCapacity <= 16, "a NeedMask holds one bit per slot");

	/// A need type's slot when the creature lacks it.
	inline constexpr uint8_t kNoNeedSlot = 0xFF;

	[[nodiscard]] constexpr NeedMask slotBit(std::size_t slot) {
		return static_cast<NeedMask>(1U << slot);
	}

	/// A need type's id, as the behaviors' <need> entries and the conditions write it (hunger).
	[[nodiscard]] std::string needIdOf(NeedType need);

	/// The need type of a need id; none for a need the hand-written code does not name.
	[[nodiscard]] std::optional<NeedType> trackedNeed(std::string_view needId);

	struct NeedList;
	class NeedLevels;

	/// One need: its value, and its decay, thresholds, and mood cost from data (NeedLevels). See
	/// /docs/technical/interruptable-crafts.md (Needs in three levels).
	struct Need {
		float value;			 // Current value 0-100%
		float decayRate;		 // Percent per game-minute
		float seekThreshold;	 // AI seeks fulfillment below this ("slightly hungry")
		float urgentThreshold;	 // Interrupts work below this ("very hungry")
		float criticalThreshold; // Emergency behavior below this
		float moodCost;			 // Mood points taken off at its worst (MoodSystem)

		/// Check if need is below seek threshold
		[[nodiscard]] bool needsAttention() const { return value < seekThreshold; }

		/// Check if need is critical
		[[nodiscard]] bool isCritical() const { return value < criticalThreshold; }

		/// 0 at or above the seek threshold, and one more below each of seek, urgent, and critical.
		[[nodiscard]] std::size_t level() const {
			return static_cast<std::size_t>(value < seekThreshold) + static_cast<std::size_t>(value < urgentThreshold) +
				   static_cast<std::size_t>(value < criticalThreshold);
		}

		/// Apply decay over time (clamped to 0)
		void decay(float gameMinutes) {
			value -= decayRate * gameMinutes;
			if (value < 0.0f) {
				value = 0.0f;
			}
		}

		/// Move the need by a signed amount: a rise stops at 100, a fall at 0.
		void move(float amount) {
			value += amount;
			if (amount > 0.0F) {
				value = std::min(value, 100.0F);
			} else {
				value = std::max(value, 0.0F);
			}
		}
	};

	/// A creature's own needs: one slot per need of its list, in the creature's order, each with its id and its value.
	/// Every colonist's list is the human's, so a slot (and a NeedMask bit) means the same need for every colonist.
	/// At run time a need is found by its interned id or its slot; names are matched only when a system resolves its
	/// entries against a list (NeedSlots).
	struct NeedsComponent {
		/// Every need of `levels`' list full, with its decay rate, thresholds, and mood cost.
		explicit NeedsComponent(const NeedLevels& levels);

		/// The needs the hand-written needs code meets, which every colonist's creature has (NeedLevels refuses one
		/// without them); a `<satisfiedBy>` row names the rest (AIDecisionSystem::actsOn).
		static constexpr std::array<NeedType, 6> kActionableNeeds = {
			NeedType::Hunger,
			NeedType::Thirst,
			NeedType::Energy,
			NeedType::Bladder,
			NeedType::Digestion,
			NeedType::Hygiene,
		};

		/// The needs, by slot.
		[[nodiscard]] std::span<Need>		all() { return std::span(needs.data(), count); }
		[[nodiscard]] std::span<const Need> all() const { return std::span(needs.data(), count); }

		[[nodiscard]] Need&		  at(std::size_t slot) { return needs[slot]; }
		[[nodiscard]] const Need& at(std::size_t slot) const { return needs[slot]; }

		/// The need's id as written (hunger) and its label (Hunger), from the creature's entries.
		[[nodiscard]] const std::string& nameOf(std::size_t slot) const;
		[[nodiscard]] const std::string& labelOf(std::size_t slot) const;
		/// The need type the hand-written code names the slot by; Count for a need it does not name.
		[[nodiscard]] NeedType typeOf(std::size_t slot) const;

		/// By the need's id interned in the library the list was loaded from.
		[[nodiscard]] std::optional<std::size_t> slotOf(assets::NeedId id) const {
			const auto found = std::ranges::find(ids.begin(), ids.begin() + count, id);
			return found == ids.begin() + count ? std::nullopt : std::optional<std::size_t>(found - ids.begin());
		}
		/// None for a need the creature lacks, and for NeedType::Count.
		[[nodiscard]] std::optional<std::size_t> slotOf(NeedType type) const {
			if (type >= NeedType::Count) {
				return std::nullopt;
			}
			const uint8_t slot = typeSlots[static_cast<std::size_t>(type)];
			return slot == kNoNeedSlot ? std::nullopt : std::optional<std::size_t>(slot);
		}

		/// The need, or null when the creature lacks it.
		[[nodiscard]] Need*		  find(assets::NeedId id) { return pointerAt(slotOf(id)); }
		[[nodiscard]] const Need* find(assets::NeedId id) const { return pointerAt(slotOf(id)); }
		[[nodiscard]] Need*		  find(NeedType type) { return pointerAt(slotOf(type)); }
		[[nodiscard]] const Need* find(NeedType type) const { return pointerAt(slotOf(type)); }

		/// One of kActionableNeeds, which every colonist's creature has (NeedLevels refuses one without them). Any other
		/// need type may be missing: ask find. Asking for a need the creature lacks stops the game.
		[[nodiscard]] Need&		  get(NeedType type) { return needs[actionableSlot(type)]; }
		[[nodiscard]] const Need& get(NeedType type) const { return needs[actionableSlot(type)]; }

		/// The need's bit in this list; 0 for a need the creature lacks.
		[[nodiscard]] NeedMask bitOf(NeedType type) const {
			const std::optional<std::size_t> slot = slotOf(type);
			return slot ? slotBit(*slot) : NeedMask{0};
		}

		/// Convenience accessors for the hand-written needs code
		[[nodiscard]] Need& hunger() { return get(NeedType::Hunger); }
		[[nodiscard]] Need& thirst() { return get(NeedType::Thirst); }
		[[nodiscard]] Need& energy() { return get(NeedType::Energy); }
		[[nodiscard]] Need& bladder() { return get(NeedType::Bladder); }
		[[nodiscard]] Need& digestion() { return get(NeedType::Digestion); }
		[[nodiscard]] Need& hygiene() { return get(NeedType::Hygiene); }

		[[nodiscard]] const Need& hunger() const { return get(NeedType::Hunger); }
		[[nodiscard]] const Need& thirst() const { return get(NeedType::Thirst); }
		[[nodiscard]] const Need& energy() const { return get(NeedType::Energy); }
		[[nodiscard]] const Need& bladder() const { return get(NeedType::Bladder); }
		[[nodiscard]] const Need& digestion() const { return get(NeedType::Digestion); }
		[[nodiscard]] const Need& hygiene() const { return get(NeedType::Hygiene); }

		/// The creature's list this was built from, which every colonist of the creature shares: what a system holding
		/// entries of a library resolves their need ids against once (NeedSlots).
		[[nodiscard]] const std::shared_ptr<const NeedList>& list() const { return needList; }

	  private:
		[[nodiscard]] Need*		  pointerAt(std::optional<std::size_t> slot) { return slot ? &needs[*slot] : nullptr; }
		[[nodiscard]] const Need* pointerAt(std::optional<std::size_t> slot) const { return slot ? &needs[*slot] : nullptr; }
		[[nodiscard]] std::size_t actionableSlot(NeedType type) const {
			const std::optional<std::size_t> slot = slotOf(type);
			if (!slot) {
				assert(false && "the creature has every need of kActionableNeeds");
				std::abort();
			}
			return *slot;
		}

		// The values, ids, and need types' slots are inline: the decision, the decay, and mood read them every tick,
		// without following the shared list.
		std::array<Need, kNeedCapacity>			  needs{};
		std::array<assets::NeedId, kNeedCapacity> ids{};
		std::array<uint8_t, kNeedTypeCount>		  typeSlots{};
		uint8_t									  count = 0;
		/// The creature's list, one per creature and never reloaded while colonists live (a new game loads a new one): the
		/// names and labels the UI and the dev tools show, and the key a system resolves its entries' need ids by.
		std::shared_ptr<const NeedList> needList;
	};

} // namespace ecs
