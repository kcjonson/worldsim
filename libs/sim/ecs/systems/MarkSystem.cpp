#include "MarkSystem.h"

#include "NavigationSystem.h"
#include "TimeSystem.h"
#include "UseRoom.h"

#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../GoalWorkRow.h"
#include "../InventoryMass.h"
#include "../WorkPriorities.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/SourceReachMemo.h"
#include "../components/WildAnimal.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <limits>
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
		if (definition == nullptr) {
			return {};
		}
		if (definition->capabilities.harvestable.has_value()) {
			return entries->findMark(definition->capabilities.harvestable->orderKind);
		}
		const auto carried = std::ranges::find_if(entries->marks, [&](const assets::MarkEntry& kind) {
			return kind.regionOnly && definition->capabilities.has(kind.on);
		});
		return carried != entries->marks.end() ? assets::EntryHandle<assets::MarkEntry>{static_cast<uint32_t>(carried - entries->marks.begin())}
											   : assets::EntryHandle<assets::MarkEntry>{};
	}

	assets::EntryHandle<assets::MarkEntry> MarkSystem::crateKind() const {
		for (std::size_t index = 0; entries != nullptr && index < entries->marks.size(); ++index) {
			if (entries->marks[index].regionOnly && entries->marks[index].on == assets::CapabilityType::Carryable) {
				return {static_cast<uint32_t>(index)};
			}
		}
		return {};
	}

	void MarkSystem::killed(const AnimalKey& creature) {
		marks.settle(creature);
	}

	bool MarkSystem::targetGone(const Mark& mark) {
		if (mark.creature() != nullptr) {
			return false;
		}
		++readCount.goneChecks;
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
				world::WorldGrid::active().metersFromMiddle(coord, mark.position),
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
				forgetCutWork(*world, thing);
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
			if (memory == nullptr || !world->hasComponent<Inventory>(entity)) {
				continue;
			}
			auto* reach = world->getComponent<SourceReachMemo>(entity);
			memory->worldEntityChanges.keep();
			if (reach != nullptr) {
				reach->keepVerdictChanges();
			}
			colony.push_back({.entity = entity, .memory = memory, .reach = reach});
		}
		std::ranges::sort(colony, {}, &Member::entity);
	}

	std::vector<ToolWays> MarkSystem::toolWays(ObtainableTools& tools, const std::string& toolType) const {
		std::vector<ToolWays> ways;
		ways.reserve(colony.size());
		for (const Member& member : colony) {
			ways.push_back(tools.waysTo(toolType, member.entity, *member.memory));
		}
		return ways;
	}

	std::vector<bool> MarkSystem::whoMayWork(assets::EntryHandle<assets::WorkRow> row) const {
		std::vector<bool> may;
		may.reserve(colony.size());
		for (const Member& member : colony) {
			may.push_back(!workPriorityOf(*world, member.entity, row).setting.forbidden);
		}
		return may;
	}

	const MarkSystem::MarkRow* MarkSystem::rowOf(const Mark& mark) {
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const GoalTask*			goal = goals.getGoal(mark.goalId);
		if (entries == nullptr || goal == nullptr) {
			return nullptr;
		}
		const MarkedFor purpose = markedFor(*goal);
		const auto		known = std::ranges::find_if(markRows, [&](const MarkRow& each) {
			return each.kind == mark.kind && each.defNameId == mark.defNameId && each.purpose == purpose;
		});
		if (known != markRows.end()) {
			return &*known;
		}
		const auto work = std::ranges::find_if(entries->work, [&](const assets::WorkEntry& each) {
			return each.goal == assets::WorkGoal::Marked && each.mark.has_value() && each.mark->handle == mark.kind;
		});
		if (work == entries->work.end()) {
			return nullptr;
		}
		const auto row = goalWorkRow(
			{.world = *world, .library = *entries, .definitions = assets::AssetRegistry::Get(), .recipes = assets::RecipeRegistry::Get()},
			{.work = {static_cast<uint32_t>(work - entries->work.begin())}, .goal = *goal, .root = *goals.getGoal(goals.rootOf(goal->id))}
		);
		return &markRows.emplace_back(MarkRow{.kind = mark.kind, .defNameId = mark.defNameId, .purpose = purpose, .row = row, .may = whoMayWork(row)});
	}

	// Each wait is the decision's own gate, asked of every colonist who knows the thing: the tool gate (toolToCut, held or to
	// be got on a way there that is near enough, ToolWays::lacksFor, by one the player lets do the mark's work), regrowth (worldSourceRegrowingUntil),
	// and a known way (knowsNoWayTo). A creature waits to be seen and for a way to it, its verdict under its entity
	// (creatureVerdictKey), so a mark that read unreachable goes back to no reason when its animal leaves the simulation; no tool
	// hunts it yet, and it regrows nothing. A crate waits as a creature does, its verdict under the point it lies at.
	MarkWait MarkSystem::waitOf(const Mark& mark, double now, ObtainableTools& tools) {
		++readCount.waits;
		const auto knowsAWay = [navigation = world->tryGetSystem<NavigationSystem>()](const Member& member, const PlaceKey& target) {
			return member.reach == nullptr || !knowsNoWayTo(*member.reach, navigation, target);
		};
		const auto waitOfSighted = [&](const auto& hasWay, const auto& knows) {
			bool seen = false;
			bool wayKnown = false;
			for (const Member& member : colony) {
				if (knows(*member.memory)) {
					seen = true;
					wayKnown = wayKnown || hasWay(member);
				}
			}
			return !seen ? MarkWait::Unseen : wayKnown ? MarkWait::None : MarkWait::Unreachable;
		};
		if (const AnimalKey* creature = mark.creature()) {
			const PlaceKey verdict = creatureVerdictKey(world->liveAnimals().find(*creature));
			return waitOfSighted([&](const Member& member) { return knowsAWay(member, verdict); }, [creature](const Memory& memory) {
				return memory.knowsDynamicEntity(*creature);
			});
		}
		const PlaceKey& target = std::get<PlaceKey>(mark.target);
		if (mark.crate != kInvalidEntity) {
			const auto hasWay = [&, navigation = world->tryGetSystem<NavigationSystem>()](const Member& member) {
				return member.reach == nullptr || !knowsNoWayTo(*world, *member.reach, navigation, EntityKey{mark.crate}, mark.position);
			};
			const MarkWait wait = waitOfSighted(hasWay, [&](const Memory& memory) { return memory.knowsCrate(mark.crate, target); });
			return wait != MarkWait::Unseen && !mark.setDownAt.has_value() ? MarkWait::NoSpot : wait;
		}
		const std::string& tool = toolToCut(assets::AssetRegistry::Get().getDefinitionById(mark.defNameId));
		std::vector<ToolWays>*	 ways = nullptr;
		const std::vector<bool>* may = nullptr;
		if (!tool.empty()) {
			// With everybody who knows it forbidden, the tool isn't what is wrong.
			const MarkRow* row = rowOf(mark);
			for (std::size_t index = 0; may == nullptr && row != nullptr && index < colony.size(); ++index) {
				may = row->may[index] && colony[index].memory->getWorldEntity(target) != nullptr ? &row->may : nullptr;
			}
			const auto [asked, first] = waysToTool.try_emplace(tool);
			if (first) {
				asked->second = toolWays(tools, tool);
			}
			ways = &asked->second;
		}
		bool known = false;
		bool couldCut = false;
		bool wayKnown = false;
		for (std::size_t index = 0; index < colony.size(); ++index) {
			const Member& member = colony[index];
			if (member.memory->getWorldEntity(target) == nullptr) {
				continue;
			}
			known = true;
			if ((ways != nullptr && (*ways)[index].lacksFor(mark.position)) || (may != nullptr && !(*may)[index])) {
				continue;
			}
			couldCut = true;
			wayKnown = wayKnown || knowsAWay(member, target);
		}
		if (!known) {
			return MarkWait::Unseen;
		}
		if (!couldCut) {
			return MarkWait::NeedsTool;
		}
		if (!mark.setDownAt.has_value() && entries != nullptr && entries->marks[mark.kind.index].regionOnly) {
			return MarkWait::NoSpot;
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
		if (const EntityID creature = creatureOfVerdictKey(key); creature != kInvalidEntity) {
			if (const auto* animal = world->getComponent<WildAnimal>(creature); animal != nullptr && marks.marked(animal->key)) {
				toRead.push_back(animal->key);
			}
			return;
		}
		const MarkTarget target{key};
		if (marks.marked(target)) {
			toRead.push_back(target);
		}
		// A key with no definition is a point's: the way to a crate lying there.
		if (key.defNameId == 0) {
			for (auto near = marks.all().lower_bound(target); near != marks.all().end(); ++near) {
				const auto* place = std::get_if<PlaceKey>(&near->first);
				if (place == nullptr || static_cast<const world::WorldCell&>(*place) != static_cast<const world::WorldCell&>(key)) {
					break;
				}
				if (near->second.crate != kInvalidEntity) {
					toRead.push_back(near->first);
				}
			}
		}
	}

	void MarkSystem::readWaits(const std::vector<MarkTarget>& unread) {
		gatherColony();
		const double			now = simulationSeconds(*world);
		std::vector<MarkTarget> toRead = unread;

		bool readAll = waitsReadWith != placementExecutor || colony.size() != membersSeen.size();
		waitsReadWith = placementExecutor;
		// An animal's verdicts go with its entity, and it comes back under another.
		bool creaturesChanged = animalsSeen != world->liveAnimals().version();
		animalsSeen = world->liveAnimals().version();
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
					creaturesChanged = true;
				}
				if (member.reach != nullptr && member.reach->verdictChanges().version() != seen.verdictsVersion) {
					const PlaceKeyChangeLog& verdicts = member.reach->verdictChanges();
					readAll = readAll || !verdicts.forEachChangeSince(seen.verdictsVersion, [&](const PlaceKey& key) {
						queueVerdictRead(key, toRead);
					});
					seen.verdictsVersion = verdicts.version();
				}
			}
			if (creaturesChanged) {
				for (const auto& [creature, mark] : marks.creatures()) {
					toRead.push_back(creature);
				}
			}
		}

		while (!ripening.empty() && ripening.begin()->first <= now) {
			toRead.push_back(ripening.begin()->second);
			ripening.erase(ripening.begin());
		}

		// A tool a colonist could have now and could not before is read on the marks whose cut names it and which wait for one,
		// or for somebody with a way there; one he could have no longer, on those which don't wait for one. Once he has walked far
		// enough to change an answer of his (ToolWays::margin), all are read. That is asked every kToolUpdates, and what is read
		// between goes by the last answers, which the next are set against. With nothing to read, nothing is looked in.
		const uint64_t priorities = workPrioritiesRevision(*world);
		const bool	   asksForTools = ++updatesSinceTools >= kToolUpdates;
		if (!readAll && toRead.empty() && priorities == prioritiesSeen && (waysToTool.empty() || !asksForTools)) {
			return;
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		ObtainableTools				 tools(*world, registry, &reachMemory);
		if (readAll) {
			waysToTool.clear();
			markRows.clear();
		}
		bool permissionsChanged = false;
		if (priorities != prioritiesSeen) {
			prioritiesSeen = priorities;
			for (MarkRow& row : markRows) {
				std::vector<bool> may = whoMayWork(row.row);
				row.changed = may != row.may;
				row.may = std::move(may);
				permissionsChanged = permissionsChanged || row.changed;
			}
		}
		struct ToolChange {
			const std::string* tool;
			bool			   gained = false;
			bool			   lost = false;
		};
		std::vector<ToolChange> toolChanges;
		if (asksForTools) {
			updatesSinceTools = 0;
			for (auto& [tool, before] : waysToTool) {
				std::vector<ToolWays> now = toolWays(tools, tool);
				ToolChange			  change{&tool};
				for (std::size_t index = 0; index < now.size(); ++index) {
					ToolWays&		after = now[index];
					const ToolWays& was = before[index];
					after.margin = was.margin - (after.from.has_value() && was.from.has_value() ? metersApart(*after.from, *was.from) : 0.0F);
					if (after.margin <= 0.0F || (after.any() && was.any() && !after.sameTools(was))) {
						after.margin = std::numeric_limits<float>::max();
						change.gained = change.lost = true;
					}
					change.gained = change.gained || (after.any() && !was.any());
					change.lost = change.lost || (!after.any() && was.any());
				}
				if (change.gained || change.lost) {
					toolChanges.push_back(change);
				}
				before = std::move(now);
			}
		}
		if (!toolChanges.empty() || permissionsChanged) {
			for (const auto& [target, mark] : marks.all()) {
				const std::string& tool = toolToCut(registry.getDefinitionById(mark.defNameId));
				if (mark.wait == MarkWait::Unseen || tool.empty()) {
					continue;
				}
				if (const MarkRow* row = permissionsChanged ? rowOf(mark) : nullptr; row != nullptr && row->changed) {
					toRead.push_back(target);
					continue;
				}
				const auto		   change = std::ranges::find_if(toolChanges, [&](const ToolChange& each) { return *each.tool == tool; });
				if (change == toolChanges.end()) {
					continue;
				}
				const bool waitsForOne = mark.wait == MarkWait::NeedsTool;
				if ((change->gained && (waitsForOne || mark.wait == MarkWait::Unreachable)) || (change->lost && !waitsForOne)) {
					toRead.push_back(target);
				}
			}
		}

		for (MarkRow& row : markRows) {
			row.changed = false;
		}

		std::vector<std::pair<MarkTarget, MarkWait>> waits;
		if (readAll) {
			for (const auto& [target, mark] : marks.all()) {
				waits.emplace_back(target, waitOf(mark, now, tools));
			}
		} else {
			std::ranges::sort(toRead);
			const auto [last, end] = std::ranges::unique(toRead);
			toRead.erase(last, end);
			for (const MarkTarget& target : toRead) {
				if (const Mark* mark = marks.find(target)) {
					waits.emplace_back(target, waitOf(*mark, now, tools));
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
			// Nothing to keep against: the next mark is read from scratch, and what was removed meanwhile is no mark's, though
			// it may have been part-cut.
			(void)marks.takeUnread();
			if (placementExecutor != nullptr) {
				placementExecutor->readRemovals(removalCursor, [&](const assets::PlacementExecutor::RemovedEntity& removed) {
					forgetCutWork(*world, placeKey(removed.point, assets::AssetRegistry::Get().getDefNameId(removed.defName)));
				});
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
