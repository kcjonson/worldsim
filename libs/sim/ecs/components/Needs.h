#pragma once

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

	/// The most needs a creature has, held inline so no creature's needs are on the heap.
	inline constexpr std::size_t kNeedCapacity = 16;

	/// One bit per slot of a creature's need list.
	using NeedMask = uint16_t;
	static_assert(kNeedCapacity <= 16, "a NeedMask holds one bit per slot");

	/// A need's slot when the creature lacks it.
	inline constexpr uint8_t kNoNeedSlot = 0xFF;

	[[nodiscard]] constexpr NeedMask slotBit(std::size_t slot) {
		return static_cast<NeedMask>(1U << slot);
	}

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

		/// Below the urgent threshold: it interrupts work.
		[[nodiscard]] bool isUrgent() const { return value < urgentThreshold; }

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

	/// A creature's own needs: one slot per need of its list, in the creature's order, each with its value; the list holds
	/// each slot's need id. Every colonist's list is the human's, so a slot (and a NeedMask bit) means the same need for
	/// every colonist. At run time a need is a slot: a library's interned need id resolves to one through NeedSlots, which
	/// matches names once per list.
	struct NeedsComponent {
		/// Every need of `levels`' list full, with its decay rate, thresholds, and mood cost.
		explicit NeedsComponent(const NeedLevels& levels);

		/// The needs, by slot.
		[[nodiscard]] std::span<Need>		all() { return std::span(needs.data(), count); }
		[[nodiscard]] std::span<const Need> all() const { return std::span(needs.data(), count); }

		[[nodiscard]] Need&		  at(std::size_t slot) { return needs[slot]; }
		[[nodiscard]] const Need& at(std::size_t slot) const { return needs[slot]; }

		/// The need's id as written (hunger) and its label (Hunger), from the creature's entries.
		[[nodiscard]] const std::string& nameOf(std::size_t slot) const;
		[[nodiscard]] const std::string& labelOf(std::size_t slot) const;
		/// The label of the behavior that brings the need (Eating); empty for a creature's own need, and for a behavior that
		/// gives none.
		[[nodiscard]] const std::string& behaviorLabelOf(std::size_t slot) const;

		// slotOf, get, and bitOf are read by tests and benches only; the sim reaches a need by slot.

		/// The slot of the need whose id is `needId` (hunger); none for a need the creature lacks.
		[[nodiscard]] std::optional<std::size_t> slotOf(std::string_view needId) const;

		/// A need the creature has; one it may lack is asked of slotOf. Asking for a need the creature lacks stops the game.
		[[nodiscard]] Need&		  get(std::string_view needId) { return needs[actionableSlot(needId)]; }
		[[nodiscard]] const Need& get(std::string_view needId) const { return needs[actionableSlot(needId)]; }

		/// The need's bit in this list; 0 for a need the creature lacks.
		[[nodiscard]] NeedMask bitOf(std::string_view needId) const {
			const std::optional<std::size_t> slot = slotOf(needId);
			return slot ? slotBit(*slot) : NeedMask{0};
		}

		/// The creature's list this was built from, which every colonist of the creature shares: what a system holding
		/// entries of a library resolves their need ids against once (NeedSlots).
		[[nodiscard]] const std::shared_ptr<const NeedList>& list() const { return needList; }

	  private:
		[[nodiscard]] std::size_t actionableSlot(std::string_view needId) const {
			const std::optional<std::size_t> slot = slotOf(needId);
			if (!slot) {
				assert(false && "the creature has the need asked for");
				std::abort();
			}
			return *slot;
		}

		// The values are inline: the decision, the decay, and mood read them every tick, without following the shared list.
		std::array<Need, kNeedCapacity> needs{};
		uint8_t							count = 0;
		/// The creature's list, one per creature and never reloaded while colonists live (a new game loads a new one): the
		/// names and labels the UI and the dev tools show, and the key a system resolves its entries' need ids by.
		std::shared_ptr<const NeedList> needList;
	};

} // namespace ecs
