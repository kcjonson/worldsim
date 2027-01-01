#pragma once

// StructureBlueprint Component
//
// Tracks build-progress state for a blueprint entity (foundation, wall segment,
// or opening). Carries:
//   - Material manifest: what is required vs. what has been hauled to site so far.
//   - Work progress: how much construction work has been done out of the total.
//   - Lifecycle phase: which stage of the clear → deliver → build → complete
//     pipeline the blueprint is currently in.
//
// Design notes:
//   - materialsComplete() is the gate for build-task emission: all required items
//     must be on site (delivered >= required for every defName) before builders
//     are sent. recordDelivery caps each material at its requirement and leaves the
//     surplus with the caller.
//   - remaining(defName) is used by haul-goal generation to know how many more
//     units of a given material need to be hauled.
//   - progress() is clamped to [0, 1]. workTotal == 0 returns 0 (not 1) because
//     a freshly created blueprint with no geometry yet computed has done no work;
//     the caller must set workTotal before build tasks begin.
//   - demolishing is a flag rather than a separate BuildPhase value so that
//     demolish state is orthogonal to the forward progression: a Complete
//     structure can be demolished, as can a partially-built one (cancel + remove).
//     A separate DemolishPhase enum or component would be heavier with no benefit
//     at this scope.
//
// Related docs:
//   - /docs/technical/building-construction-architecture.md  (D4, D7)
//   - /docs/design/game-systems/world/building-construction.md  (Construction Loop)

#include "../Goods.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	/// Take `from`'s quantities out of `into`, per defName, none below zero; an entry left at zero goes.
	inline void
	subtractManifest(std::vector<std::pair<std::string, uint32_t>>& into, const std::vector<std::pair<std::string, uint32_t>>& from) {
		for (const auto& [defName, qty] : from) {
			auto entry = std::find_if(into.begin(), into.end(), [&defName](const auto& held) { return held.first == defName; });
			if (entry != into.end()) {
				entry->second -= std::min(entry->second, qty);
			}
		}
		std::erase_if(into, [](const auto& held) { return held.second == 0; });
	}

	struct StructureBlueprint {
		// =========================================================================
		// Lifecycle phase
		// =========================================================================

		enum class BuildPhase {
			Clearing,		   // waiting for footprint to be cleared of obstacles
			AwaitingMaterials, // clear; haul tasks active, build not yet started
			UnderConstruction, // all materials on site; build tasks active
			Complete,		   // fully built
		};

		BuildPhase phase = BuildPhase::Clearing;

		/// True when a deconstruction order is in effect on this entity.
		/// Orthogonal to phase: any phase can be demolished (cancel a blueprint,
		/// or tear down a built structure). ConstructionSystem handles the cascade.
		bool demolishing = false;

		// =========================================================================
		// Material manifest
		// =========================================================================

		/// defName → quantity required to begin construction.
		/// Set once when the blueprint is placed (geometry × material config).
		std::vector<std::pair<std::string, uint32_t>> required;

		/// defName → quantity that has been hauled to the site so far.
		/// Incremented by ActionSystem when a haul task deposits materials.
		std::vector<std::pair<std::string, uint32_t>> delivered;

		// =========================================================================
		// Work progress
		// =========================================================================

		/// Total work units to complete construction (area/length × material factor).
		float workTotal = 0.0F;

		/// Work units completed so far by builders.
		float workDone = 0.0F;

		/// True once deconstruct work has gone into the structure: a Deconstruct taking it up after that
		/// resumes the teardown rather than starting it.
		bool teardownBegun = false;

		// =========================================================================
		// Query helpers
		// =========================================================================

		/// True when every required defName has been delivered in sufficient quantity.
		/// recordDelivery never takes delivered past required; what a cut leaves over it counts as enough.
		[[nodiscard]] bool materialsComplete() const {
			for (const auto& [defName, qty] : required) {
				uint32_t have = deliveredQuantity(defName);
				if (have < qty) {
					return false;
				}
			}
			return true;
		}

		/// How many more units of defName still need to be hauled to the site.
		/// Returns 0 if the requirement is already met or if defName is not in
		/// the required manifest at all.
		[[nodiscard]] uint32_t remaining(const std::string& defName) const {
			uint32_t need = 0;
			for (const auto& [name, qty] : required) {
				if (name == defName) {
					need = qty;
					break;
				}
			}
			if (need == 0) {
				return 0;
			}
			uint32_t have = deliveredQuantity(defName);
			return (have >= need) ? 0 : (need - have);
		}

		/// Record a delivery of `qty` units of `defName` onto the site, capped so delivered
		/// never exceeds the requirement for that material. delivered[] is the authoritative
		/// tracker (a build site holds no Inventory): haul deposits call this, and the material
		/// gate reads it. Over-target deliveries are recorded only up to remaining; the surplus
		/// stays with the caller. Returns the amount actually recorded (<= qty).
		uint32_t recordDelivery(const std::string& defName, uint32_t qty) {
			const uint32_t room = remaining(defName);
			if (room == 0 || qty == 0) {
				return 0; // material not required, already satisfied, or nothing to record
			}
			const uint32_t recorded = std::min(qty, room);
			for (auto& [name, have] : delivered) {
				if (name == defName) {
					have += recorded;
					return recorded;
				}
			}
			delivered.emplace_back(defName, recorded);
			return recorded;
		}

		/// True while the footprint may still be reshaped (foundation Modify in
		/// place): nothing delivered, no work done, not being torn down. Design: a
		/// blueprint is editable until the first material is delivered.
		[[nodiscard]] bool shapeEditable() const {
			if (demolishing || phase == BuildPhase::Complete || workDone > 0.0F) {
				return false;
			}
			return std::none_of(delivered.begin(), delivered.end(), [](const auto& entry) { return entry.second > 0; });
		}

		/// What tearing the structure down returns once the work is done: `refundPercent` of each delivered
		/// quantity, rounded down, leaving out what rounds to nothing.
		[[nodiscard]] std::vector<std::pair<std::string, uint32_t>> salvage(float refundPercent) const {
			std::vector<std::pair<std::string, uint32_t>> returned;
			for (const auto& [defName, qty] : delivered) {
				const auto share = static_cast<uint32_t>(static_cast<float>(qty) * refundPercent / 100.0F);
				if (share > 0) {
					returned.emplace_back(defName, share);
				}
			}
			return returned;
		}

		/// What tearing down `part`, a share of this structure's materials, returns: this structure's salvage
		/// less the salvage of what is left once `part.required` goes, so the two refunds sum to the whole's and
		/// rounding never loses a unit across them.
		[[nodiscard]] std::vector<std::pair<std::string, uint32_t>>
		salvageOfPart(const StructureBlueprint& part, float refundPercent) const {
			StructureBlueprint rest;
			rest.delivered = delivered;
			subtractManifest(rest.delivered, part.required);
			std::vector<std::pair<std::string, uint32_t>> returned = salvage(refundPercent);
			subtractManifest(returned, rest.salvage(refundPercent));
			return returned;
		}

		/// Build progress in [0, 1]. Returns 0 when workTotal == 0 (blueprint
		/// freshly created; total has not been computed yet).
		[[nodiscard]] float progress() const {
			if (workTotal <= 0.0F) {
				return 0.0F;
			}
			return std::clamp(workDone / workTotal, 0.0F, 1.0F);
		}

		/// Fraction to SHOW on a work meter, in [0, 1]. Build fills up (raw progress);
		/// Deconstruct counts workDone back down from workTotal, so its meter must be the
		/// complement -- 0 at the start of demolition climbing to 1 -- not the raw progress.
		[[nodiscard]] float displayProgress(bool deconstruct) const {
			return deconstruct ? 1.0F - progress() : progress();
		}

	  private:
		[[nodiscard]] uint32_t deliveredQuantity(const std::string& defName) const {
			for (const auto& [name, qty] : delivered) {
				if (name == defName) {
					return qty;
				}
			}
			return 0;
		}
	};

	/// Up to `quantity` units of `defName` a site gives back, taken off its deliveries.
	inline Goods liftDelivered(StructureBlueprint& blueprint, const std::string& defName, uint32_t quantity) {
		for (auto entry = blueprint.delivered.begin(); entry != blueprint.delivered.end(); ++entry) {
			if (entry->first == defName) {
				Goods lifted{entry->first, std::min(quantity, entry->second)};
				entry->second -= lifted.quantity();
				if (entry->second == 0) {
					blueprint.delivered.erase(entry);
				}
				return lifted;
			}
		}
		return {};
	}

} // namespace ecs
