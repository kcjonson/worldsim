#include "MarkSystem.h"

#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../InventoryMass.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/SourceReachMemo.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/placement/PlacementExecutor.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace ecs {

	void MarkSystem::setPlacementData(assets::PlacementExecutor* placement) {
		placementExecutor = placement;
		removalCursor = placement != nullptr ? placement->followRemovals() : assets::RemovalCursor{};
	}

	void MarkSystem::drawMarks() {
		// Unwired, the changes wait, so what was marked before the placement index arrived is drawn once it has.
		if (placementExecutor == nullptr || entries == nullptr) {
			return;
		}
		const std::vector<MarkRegistry::Change> changes = marks.takeChanges();
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const MarkRegistry::Change& change : changes) {
			const std::string_view kind = change.kind.valid() ? std::string_view(entries->marks[change.kind.index].id) : std::string_view{};
			placementExecutor->setMark(change.position, registry.getDefName(change.defNameId), kind);
		}
	}

	void MarkSystem::harvested(const PlaceKey& target, bool removed) {
		// A plant left standing to regrow is still on a region's ground: only the player's ask is done.
		const Mark* mark = marks.find(target);
		if (!removed && mark != nullptr && !mark->regions.empty()) {
			marks.unmark(target);
			return;
		}
		marks.settle(target);
	}

	assets::EntryHandle<assets::MarkEntry> MarkSystem::regionKindOf(uint32_t defNameId) {
		// A harvestable's order always names a kind (the load rejects one that doesn't), so only missing entries leave a
		// thing unmarked, and the site it stands on waits on it for good.
		if (entries == nullptr) {
			if (!warnedNoEntries) {
				LOG_WARNING(Engine, "[Mark] No entries wired: a region marks nothing, and its sites wait on what stands on them");
				warnedNoEntries = true;
			}
			return {};
		}
		const assets::AssetDefinition* definition = assets::AssetRegistry::Get().getDefinitionById(defNameId);
		if (definition == nullptr || !definition->capabilities.harvestable.has_value()) {
			return {};
		}
		return entries->findMark(definition->capabilities.harvestable->orderKind);
	}

	void MarkSystem::killed(const MoverKey& creature) {
		marks.settle(creature);
	}

	bool MarkSystem::targetGone(const Mark& mark) {
		++readCount.goneChecks;
		if (const MoverKey* creature = mark.creature()) {
			return !world->isAlive(creature->entity);
		}
		if (placementExecutor == nullptr) {
			return false;
		}
		const PlaceKey&				 thing = std::get<PlaceKey>(mark.target);
		const world::ChunkCoordinate coord = mark.position.chunk();
		const assets::SpatialIndex*	 index = placementExecutor->getChunkIndex(coord);
		if (index == nullptr) {
			return false;
		}
		if (index->contains(
				assets::metersInChunk(placementExecutor->placedGrid(), coord, mark.position),
				assets::AssetRegistry::Get().getDefName(mark.defNameId)
			)) {
			heldBySpawned.erase(thing);
			return false;
		}
		if (spawned.holds(thing)) {
			heldBySpawned.insert(thing);
			return false;
		}
		heldBySpawned.erase(thing);
		return true;
	}

	uint64_t MarkSystem::indexVersionOf(world::ChunkCoordinate chunk) const {
		const assets::SpatialIndex* index = placementExecutor->getChunkIndex(chunk);
		return index != nullptr ? index->membershipVersion() : 0;
	}

	void MarkSystem::settleGone(const std::vector<MarkTarget>& unread) {
		std::vector<MarkTarget> gone;
		const auto				check = [&](const MarkTarget& target) {
			 const Mark* mark = marks.find(target);
			 if (mark == nullptr) {
				 if (const auto* thing = std::get_if<PlaceKey>(&target)) {
					 heldBySpawned.erase(*thing);
				 }
				 return;
			 }
			 if (mark->owner() == MarkOwner::Player && targetGone(*mark)) {
				 gone.push_back(target);
			 }
		};

		// A placement index wired or swapped says nothing of what was checked against another.
		bool indexSwapped = false;
		if (indexCheckedWith != placementExecutor) {
			indexCheckedWith = placementExecutor;
			chunkVersions.clear();
			indexSwapped = true;
		}
		for (const MarkTarget& target : unread) {
			const Mark* mark = marks.find(target);
			if (mark != nullptr && placementExecutor != nullptr && !mark->creature()) {
				// Checked against the index as it is now, so its chunk is looked at again only once that index changes.
				chunkVersions.try_emplace(mark->position.chunk(), indexVersionOf(mark->position.chunk()));
			}
			check(target);
		}
		// A thing the executor removed is looked up by its own key: the index stored the point every reader was given,
		// the one its mark was placed at. A chunk whose index moved by these removals alone is not looked at again.
		if (placementExecutor != nullptr) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			placementExecutor->readRemovals(removalCursor, [&](const assets::PlacementExecutor::RemovedEntity& removed) {
				const PlaceKey thing = placeKey(removed.point, registry.getDefNameId(removed.defName));
				if (marks.marked(thing)) {
					check(thing);
				}
				if (const auto seen = chunkVersions.find(removed.coord);
					seen != chunkVersions.end() && seen->second == removed.indexBefore) {
					seen->second = removed.indexAfter;
				}
			});
		}
		if (placementExecutor != nullptr && (indexSwapped || placementExecutor->indexRevision() != indexRevisionSeen)) {
			indexRevisionSeen = placementExecutor->indexRevision();
			const auto& byChunk = marks.placedByChunk();
			std::erase_if(chunkVersions, [&](const auto& entry) { return !byChunk.contains(entry.first); });
			for (const auto& [chunk, things] : byChunk) {
				const uint64_t version = indexVersionOf(chunk);
				const auto [seen, added] = chunkVersions.try_emplace(chunk, version);
				if (!added && seen->second == version) {
					continue;
				}
				seen->second = version;
				for (const PlaceKey& thing : things) {
					check(thing);
				}
			}
		}
		if (spawned.version() != spawnedVersionSeen) {
			spawnedVersionSeen = spawned.version();
			const std::vector<PlaceKey> held(heldBySpawned.begin(), heldBySpawned.end());
			for (const PlaceKey& thing : held) {
				check(thing);
			}
		}
		if (const uint64_t locations = world->revisionOf<Location>(); locations != locationsSeen) {
			locationsSeen = locations;
			for (const auto& [creature, mark] : creatureMarks()) {
				check(creature);
			}
		}
		for (const MarkTarget& target : gone) {
			marks.settle(target);
		}
	}

	const SpawnedHarvestables& MarkSystem::spawnedHarvestables() {
		spawned.refresh(*world, assets::AssetRegistry::Get());
		return spawned;
	}

	void MarkSystem::gatherColony() {
		colony.clear();
		for (auto [entity, membership] : world->view<ColonyMember>()) {
			auto* memory = world->getComponent<Memory>(entity);
			auto* inventory = world->getComponent<Inventory>(entity);
			if (memory == nullptr || inventory == nullptr) {
				continue;
			}
			auto* reach = world->getComponent<SourceReachMemo>(entity);
			memory->worldEntityChanges.keep();
			if (reach != nullptr) {
				reach->keepVerdictChanges();
			}
			colony.push_back({.entity = entity, .memory = memory, .inventory = inventory, .reach = reach});
		}
		std::ranges::sort(colony, {}, &Member::entity);
	}

	const std::string& MarkSystem::toolTypeOf(const std::string& item) {
		const auto found = std::ranges::find(itemTools, item, &ItemTool::item);
		if (found != itemTools.end()) {
			return found->toolType;
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		itemTools.push_back({.item = item, .toolType = registry.getToolType(registry.getDefNameId(item))});
		return itemTools.back().toolType;
	}

	void MarkSystem::gatherHeldTools() {
		heldToolTypes.clear();
		for (const Member& member : colony) {
			forEachHeldItem(*member.inventory, [&](const std::string& item) {
				const std::string& toolType = toolTypeOf(item);
				if (!toolType.empty() && std::ranges::find(heldToolTypes, toolType) == heldToolTypes.end()) {
					heldToolTypes.push_back(toolType);
				}
				return true;
			});
		}
	}

	bool MarkSystem::colonyHolds(const std::string& tool) const {
		return std::ranges::find(heldToolTypes, tool) != heldToolTypes.end();
	}

	// Each wait is the decision's own gate, asked of the colony as a whole: the tool gate (holdsToolToCut's toolToCut, its
	// held items as forEachHeldItem reads them), regrowth (worldSourceRegrowingUntil), and the reach verdict
	// (SourceReachMemo::hasVerdict). A creature waits to be seen and for a way to it, its verdict under its own key
	// (creatureVerdictKey); no tool hunts it yet, and it regrows nothing.
	MarkWait MarkSystem::waitOf(const Mark& mark, double now) {
		++readCount.waits;
		if (const MoverKey* creature = mark.creature()) {
			const PlaceKey verdict = creatureVerdictKey(creature->entity);
			bool		   seen = false;
			bool		   wayKnown = false;
			for (const Member& member : colony) {
				if (member.memory->knowsDynamicEntity(creature->entity)) {
					seen = true;
					wayKnown = wayKnown || member.reach == nullptr || !member.reach->hasVerdict(verdict);
				}
			}
			return !seen ? MarkWait::Unseen : wayKnown ? MarkWait::None : MarkWait::Unreachable;
		}
		const PlaceKey& target = std::get<PlaceKey>(mark.target);
		bool			known = false;
		bool			wayKnown = false;
		for (const Member& member : colony) {
			if (member.memory->getWorldEntity(target) == nullptr) {
				continue;
			}
			known = true;
			wayKnown = wayKnown || member.reach == nullptr || !member.reach->hasVerdict(target);
		}
		if (!known) {
			return MarkWait::Unseen;
		}
		const std::string& tool = toolToCut(assets::AssetRegistry::Get().getDefinitionById(mark.defNameId));
		if (!tool.empty()) {
			const bool held = toolsHeld.try_emplace(tool, colonyHolds(tool)).first->second;
			if (!held) {
				return MarkWait::NeedsTool;
			}
		}
		// A region's cut removes the thing whether it is ripe or not. A regrowth starts only through a harvest, which takes
		// the player's mark off (harvested), so a mark's ripening is read when it is placed and again when it runs out.
		if (mark.owner() == MarkOwner::Player && placementExecutor != nullptr && placementExecutor->regrowthEntryCount() > 0) {
			if (const std::optional<double> ripe = worldSourceRegrowingUntil(*placementExecutor, mark.defNameId, mark.position, now)) {
				ripening.emplace(*ripe, mark.target);
				return MarkWait::NotRipe;
			}
		}
		return wayKnown ? MarkWait::None : MarkWait::Unreachable;
	}

	void MarkSystem::queueVerdictRead(const PlaceKey& key, std::vector<MarkTarget>& toRead) const {
		const EntityID	 creature = creatureOfVerdictKey(key);
		const MarkTarget target = creature != kInvalidEntity ? MarkTarget{MoverKey{creature}} : MarkTarget{key};
		if (marks.marked(target)) {
			toRead.push_back(target);
		}
	}

	void MarkSystem::readWaits(const std::vector<MarkTarget>& unread) {
		gatherColony();
		const double			now = simulationSeconds(*world);
		std::vector<MarkTarget> toRead = unread;

		bool readAll = waitsReadWith != placementExecutor || colony.size() != membersSeen.size();
		waitsReadWith = placementExecutor;
		for (std::size_t index = 0; !readAll && index < colony.size(); ++index) {
			readAll = colony[index].entity != membersSeen[index].entity || (colony[index].reach != nullptr) != membersSeen[index].hasReach;
		}
		if (readAll) {
			membersSeen.clear();
			for (const Member& member : colony) {
				membersSeen.push_back({
					.entity = member.entity,
					.hasReach = member.reach != nullptr,
					.memoryVersion = member.memory->worldEntityChanges.version(),
					.sightingsVersion = member.memory->dynamicEntityVersion,
					.verdictsVersion = member.reach != nullptr ? member.reach->verdictChanges().version() : 0,
				});
			}
		} else {
			bool creaturesQueued = false;
			for (std::size_t index = 0; index < colony.size(); ++index) {
				const Member&			 member = colony[index];
				MemberSeen&				 seen = membersSeen[index];
				const PlaceKeyChangeLog& remembered = member.memory->worldEntityChanges;
				if (remembered.version() != seen.memoryVersion) {
					readAll = readAll || !remembered.forEachChangeSince(seen.memoryVersion, [&](const PlaceKey& key) {
						if (marks.marked(key)) {
							toRead.push_back(key);
						}
					});
					seen.memoryVersion = remembered.version();
				}
				if (member.memory->dynamicEntityVersion != seen.sightingsVersion) {
					seen.sightingsVersion = member.memory->dynamicEntityVersion;
					if (!creaturesQueued) {
						for (const auto& [creature, mark] : creatureMarks()) {
							toRead.push_back(creature);
						}
						creaturesQueued = true;
					}
				}
				if (member.reach != nullptr && member.reach->verdictChanges().version() != seen.verdictsVersion) {
					const PlaceKeyChangeLog& verdicts = member.reach->verdictChanges();
					readAll = readAll || !verdicts.forEachChangeSince(seen.verdictsVersion, [&](const PlaceKey& key) {
						queueVerdictRead(key, toRead);
					});
					seen.verdictsVersion = verdicts.version();
				}
			}
		}

		while (!ripening.empty() && ripening.begin()->first <= now) {
			toRead.push_back(ripening.begin()->second);
			ripening.erase(ripening.begin());
		}

		// A tool the colony took up or put down reads every mark whose cut names it. With no tool asked yet and no wait
		// to read, no pack is looked in.
		if (toolsHeld.empty() && !readAll && toRead.empty()) {
			return;
		}
		gatherHeldTools();
		std::vector<std::string> toolsChanged;
		for (auto& [tool, held] : toolsHeld) {
			if (const bool holds = colonyHolds(tool); holds != held) {
				held = holds;
				toolsChanged.push_back(tool);
			}
		}
		if (!toolsChanged.empty() && !readAll) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			for (const auto& [target, mark] : marks.all()) {
				const std::string& tool = toolToCut(registry.getDefinitionById(mark.defNameId));
				if (!tool.empty() && std::ranges::find(toolsChanged, tool) != toolsChanged.end()) {
					toRead.push_back(target);
				}
			}
		}

		std::vector<std::pair<MarkTarget, MarkWait>> waits;
		if (readAll) {
			for (const auto& [target, mark] : marks.all()) {
				waits.emplace_back(target, waitOf(mark, now));
			}
		} else {
			std::ranges::sort(toRead);
			const auto [last, end] = std::ranges::unique(toRead);
			toRead.erase(last, end);
			for (const MarkTarget& target : toRead) {
				if (const Mark* mark = marks.find(target)) {
					waits.emplace_back(target, waitOf(*mark, now));
				}
			}
		}
		for (const auto& [target, wait] : waits) {
			marks.setWait(target, wait);
		}
	}

	void MarkSystem::update(float /*deltaTime*/) {
		drawMarks();
		marks.forgetOrphans();
		if (marks.empty()) {
			// Nothing to keep against: the next mark is read from scratch, and what was removed meanwhile is no mark's.
			(void)marks.takeUnread();
			if (placementExecutor != nullptr) {
				placementExecutor->readRemovals(removalCursor, [](const assets::PlacementExecutor::RemovedEntity& /*removed*/) {});
			}
			chunkVersions.clear();
			heldBySpawned.clear();
			membersSeen.clear();
			ripening.clear();
			return;
		}
		spawned.refresh(*world, assets::AssetRegistry::Get());
		const std::vector<MarkTarget> unread = marks.takeUnread();
		settleGone(unread);
		readWaits(unread);
	}

} // namespace ecs
