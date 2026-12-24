#pragma once

// WorkQueue Component
// Per-station job queue for crafting work.
// Stores player-queued crafting jobs that colonists can pick up and execute.
//
// See /docs/design/game-systems/colonists/technology-discovery.md for design details.

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace ecs {

/// A single crafting job in the queue
struct CraftingJob {
	std::string recipeDefName;	///< Recipe to craft (e.g., "Recipe_AxePrimitive")
	uint32_t quantity = 1;		///< Total number to craft
	uint32_t completed = 0;		///< Number already completed
	/// Work on the unit in progress, in the recipe's work units. It stays when the crafter leaves, so he or another
	/// colonist carries on from it (interruptable-crafts.md, Work is saved on the thing worked).
	float workDone = 0.0F;
	/// The one material the order is limited to ("in Reed Cloth"), by defNameId; 0 for any the recipe takes.
	uint32_t onlyMaterial = 0;
	/// The material the unit in progress has settled on, of those its recipe has a choice of; 0 while it hasn't.
	uint32_t settledMaterial = 0;
	/// The materials an unsettled unit may still settle on: the colony has enough of each to finish it
	/// (CraftingGoalSystem). The first of them somebody brings, or sets out for, settles it.
	std::vector<uint32_t> openMaterials;

	/// What the unit in progress is made of, where its recipe has a choice; 0 while that isn't settled.
	[[nodiscard]] uint32_t material() const { return onlyMaterial != 0 ? onlyMaterial : settledMaterial; }

	/// Whether the unit in progress is one of `recipe` made of `unitMaterial`.
	[[nodiscard]] bool isFor(const std::string& recipe, uint32_t unitMaterial) const { return recipeDefName == recipe && material() == unitMaterial; }

	/// Let go of the material settled on, with the work done in it.
	void unsettle() {
		settledMaterial = 0;
		workDone = 0.0F;
	}

	/// The unit in progress's share done, 0 to 1, for a recipe of `workAmount`.
	[[nodiscard]] float progress(float workAmount) const { return workAmount > 0.0F ? std::min(workDone / workAmount, 1.0F) : 0.0F; }

	/// Check if this job is finished
	[[nodiscard]] bool isComplete() const { return completed >= quantity; }

	/// Get remaining count
	[[nodiscard]] uint32_t remaining() const { return quantity - completed; }
};

/// Work queue component attached to crafting stations
struct WorkQueue {
	std::vector<CraftingJob> jobs;	///< Queued crafting jobs; only the current one (getNextJob) has work done

	/// Add a new job to the queue, limited to `onlyMaterial` unless that is 0
	void addJob(const std::string& recipeDefName, uint32_t quantity = 1, uint32_t onlyMaterial = 0) {
		// Check if we already have this recipe queued - if so, increase quantity
		for (auto& job : jobs) {
			if (job.recipeDefName == recipeDefName && job.onlyMaterial == onlyMaterial && !job.isComplete()) {
				job.quantity += quantity;
				return;
			}
		}
		// New recipe - add to queue
		jobs.push_back({.recipeDefName = recipeDefName, .quantity = quantity, .onlyMaterial = onlyMaterial});
	}

	/// Get the next incomplete job, or nullptr if queue is empty
	[[nodiscard]] CraftingJob* getNextJob() {
		for (auto& job : jobs) {
			if (!job.isComplete()) {
				return &job;
			}
		}
		return nullptr;
	}

	/// Get the next incomplete job (const version)
	[[nodiscard]] const CraftingJob* getNextJob() const {
		for (const auto& job : jobs) {
			if (!job.isComplete()) {
				return &job;
			}
		}
		return nullptr;
	}

	/// Check if there's any pending work
	[[nodiscard]] bool hasPendingWork() const {
		return getNextJob() != nullptr;
	}

	/// Get total pending item count across all jobs
	[[nodiscard]] uint32_t totalPending() const {
		uint32_t total = 0;
		for (const auto& job : jobs) {
			total += job.remaining();
		}
		return total;
	}

	/// Remove completed jobs from the queue
	void cleanupCompleted() {
		jobs.erase(
			std::remove_if(jobs.begin(), jobs.end(), [](const CraftingJob& job) { return job.isComplete(); }),
			jobs.end()
		);
	}

	/// Remove a job by recipe defName and the material it is limited to; the work done on it goes with it.
	/// @return true if a job was removed
	bool removeJob(const std::string& recipeDefName, uint32_t onlyMaterial = 0) {
		const auto found = std::ranges::find_if(jobs, [&](const CraftingJob& job) {
			return job.recipeDefName == recipeDefName && job.onlyMaterial == onlyMaterial && !job.isComplete();
		});
		if (found == jobs.end()) {
			return false;
		}
		jobs.erase(found);
		return true;
	}
};

} // namespace ecs
