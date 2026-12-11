// Bumping: a chain selected on a rung that bumps takes its target from holders on lower rungs who have not begun their
// work on it, and their tasks end. See /docs/technical/task-claims.md (Bumping).

#include "AIDecisionSystem.h"

#include "ChainClaims.h"

#include "../World.h"
#include "../components/Action.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Task.h"

#include <utils/Log.h>

#include <algorithm>

namespace ecs {

	void AIDecisionSystem::bumpLowerRungs(EntityID bumper, const Task& task) {
		const uint8_t		 rung = task.rankedTier(m_rungs.idle);
		const ClaimExclusion self = ClaimExclusion::of(task);
		const ChainTarget&	 walked = task.chain.stepTarget;
		for (const Claim& claim : task.claims) {
			if (claim.kind() != ClaimKind::Use && claim.kind() != ClaimKind::SourceQuantity) {
				continue;
			}
			bumpCandidates.clear();
			bool	 keptByOthers = false;
			uint64_t othersClaimed = 0;
			m_claims.forEachClaimant(claim, self, [&](const Claim& held, const ClaimHolder& holder) {
				othersClaimed += held.quantity();
				if (bumpable(holder, rung)) {
					bumpCandidates.push_back({.holder = holder, .quantity = held.quantity()});
				} else {
					keptByOthers = true;
				}
			});
			if (bumpCandidates.empty()) {
				continue;
			}
			std::size_t bumped = bumpCandidates.size();
			if (claim.kind() == ClaimKind::Use) {
				// A use is exclusive: while a holder it may not bump keeps it, bumping the others frees nothing.
				if (keptByOthers) {
					continue;
				}
			} else {
				// A share of a source is taken back only as far as the source falls short of every claim on it with this one,
				// from the lowest-ranked, latest holder up, so a holder whose share still fits keeps it.
				const bool storage = walked.kind == ChainTarget::Kind::StorageContainer;
				const uint64_t walkedKey = walked.claimKey != 0 ? walked.claimKey : storage ? static_cast<uint64_t>(walked.entity) : walked.key;
				if (m_loosePiles == nullptr || claim.target() != walkedKey || claim.itemDefNameId() != walked.item) {
					continue;
				}
				const bool					  work = task.chain.entryKind == ChainEntryKind::Work;
				const std::optional<uint32_t> live = takeableUnits(*world, *m_loosePiles, m_registry, walked, work);
				const uint64_t				  wanted = claim.quantity() + othersClaimed;
				if (!live.has_value() || wanted <= *live) {
					continue;
				}
				std::ranges::sort(bumpCandidates, [](const BumpCandidate& first, const BumpCandidate& second) {
					return outranks(second.holder, first.holder);
				});
				const uint64_t shortfall = wanted - *live;
				uint64_t	   freed = 0;
				bumped = 0;
				while (bumped < bumpCandidates.size() && freed < shortfall) {
					freed += bumpCandidates[bumped++].quantity;
				}
				if (freed < shortfall) {
					continue;
				}
			}
			for (std::size_t index = 0; index < bumped; ++index) {
				bumpHolder(bumpCandidates[index].holder, bumper);
			}
		}
	}

	void AIDecisionSystem::bumpHolder(const ClaimHolder& holder, EntityID bumper) {
		auto* task = world->getComponent<Task>(holder.colonist);
		// A holder with two claims under one key is bumped once.
		if (task == nullptr || !task->isActive() || task->instanceId != holder.instanceId) {
			return;
		}
		m_claims.retire(task->instanceId);
		dropRoute(*task);
		if (auto* action = world->getComponent<Action>(holder.colonist)) {
			action->clear();
		}
		if (auto* navPath = world->getComponent<NavPath>(holder.colonist)) {
			navPath->valid = false;
		}
		if (auto* movementTarget = world->getComponent<MovementTarget>(holder.colonist)) {
			movementTarget->active = false;
		}
		task->clear();
		requestDecision(*task);
		LOG_INFO(
			Engine, "[AI] Entity %llu: bumped by entity %llu", static_cast<unsigned long long>(holder.colonist),
			static_cast<unsigned long long>(bumper)
		);
	}

} // namespace ecs
