// Bumping: a chain on a rung that bumps takes the target it claims from holders on lower rungs who have not reached it,
// and their tasks end at their next decisions. See /docs/technical/task-claims.md (Bumping).

#include "AIDecisionSystem.h"

#include "ChainClaims.h"

#include "../World.h"
#include "../components/Task.h"

#include <assets/PriorityConfig.h>

#include <utils/Log.h>

#include <algorithm>

namespace ecs {

	void AIDecisionSystem::bumpLowerRungs(EntityID bumper, const Task& task, const ChainTarget& target) {
		const uint8_t rung = task.rankedTier(assets::PriorityConfig::Get().decisionRungs().idle);
		if (!assets::PriorityConfig::Get().bumps(rung) || !target.resolved() || target.kind == ChainTarget::Kind::Place) {
			return;
		}
		ensureClaimIndex();
		const ClaimExclusion self = ClaimExclusion::of(task);
		const bool			 storage = target.kind == ChainTarget::Kind::StorageContainer;
		const uint64_t		 targetKey = target.claimKey != 0 ? target.claimKey : storage ? static_cast<uint64_t>(target.entity) : target.key;
		for (const Claim& claim : task.claims) {
			if ((claim.kind() != ClaimKind::Use && claim.kind() != ClaimKind::SourceQuantity) || claim.target() != targetKey) {
				continue;
			}
			bumpCandidates.clear();
			bool	 keptByOthers = false;
			uint64_t othersClaimed = 0;
			m_claims.forEachClaimant(claim, self, [&](const Claim& held, const ClaimHolder& holder) {
				othersClaimed += held.quantity();
				if (bumpable(*world, holder, rung)) {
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
			} else if (m_loosePiles != nullptr) {
				// A share of a source is taken back only as far as the source falls short of every claim on it with this one,
				// from the lowest-ranked, latest holder up, so a holder whose share still fits keeps it. A shortfall the
				// bumpable shares cannot cover (the count fell since the reading) bumps nobody: it would strip them all and
				// leave this claim short still. A source whose count is unknown is taken from every bumpable holder, as the
				// reading counted none of their shares as taken.
				const bool					  work = task.chain.entryKind == ChainEntryKind::Work;
				const std::optional<uint32_t> live = takeableUnits(*world, *m_loosePiles, m_registry, target, work);
				const uint64_t				  wanted = claim.quantity() + othersClaimed;
				// With no count, a share a holder it may not bump keeps leaves the reading nothing, as it leaves the bump.
				if ((live.has_value() && wanted <= *live) || (!live.has_value() && keptByOthers)) {
					continue;
				}
				std::ranges::sort(bumpCandidates, [](const BumpCandidate& first, const BumpCandidate& second) {
					return outranks(second.holder, first.holder);
				});
				if (live.has_value()) {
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
			}
			for (std::size_t index = 0; index < bumped; ++index) {
				bumpHolder(bumpCandidates[index].holder, claim, bumper);
			}
		}
	}

	void AIDecisionSystem::bumpHolder(const ClaimHolder& holder, const Claim& taken, EntityID bumper) {
		auto* task = world->getComponent<Task>(holder.colonist);
		if (task == nullptr || !task->isActive() || task->instanceId != holder.instanceId) {
			return;
		}
		// His claims on the target go at once, so whoever reads the claims next reads it as the bumper's. The rest of his
		// task stays, the goods it carries toward their goal still claimed, until his next decision ends it through the
		// switch path, which settles his hands, his record, and his cargo as any interruption does.
		const uint8_t held = task->claims.size();
		task->claims.eraseIf([&taken](const Claim& claim) {
			return (claim.kind() == ClaimKind::Use || claim.kind() == ClaimKind::SourceQuantity) && claim.targetKind() == taken.targetKind() &&
				   claim.target() == taken.target();
		});
		// A holder with two claims under one key is bumped once.
		if (task->claims.size() == held) {
			return;
		}
		m_claims.append(holder.colonist, *task);
		task->bumpedBy = bumper;
		requestDecision(*task);
		LOG_INFO(
			Engine, "[AI] Entity %llu: bumped by entity %llu", static_cast<unsigned long long>(holder.colonist),
			static_cast<unsigned long long>(bumper)
		);
	}

} // namespace ecs
