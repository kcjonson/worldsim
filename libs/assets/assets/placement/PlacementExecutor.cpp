#include "PlacementExecutor.h"

#include "globe/PlantPlacement.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkMemory.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <optional>
#include <utility>

namespace assets {

	namespace {

		// Which of a thing's numbers a draw is. Appending a draw keeps every other; renumbering them changes the world.
		enum class Draw : uint64_t {
			ResourcePool = 12,
		};

		uint64_t drawn(uint64_t key, Draw draw) {
			return draws::combine(key, static_cast<uint64_t>(draw));
		}

		std::pair<uint32_t, uint32_t> placeInChunk(const RolledPool& pool) {
			return {pool.key.cellInChunk, pool.key.defNameId};
		}

		// The pools with a key, of a chunk's own in the order of their keys. Two of one def in one cell are one entity, and the
		// first is its pool.
		auto poolsWithKey(auto& pools, const EntityStateKey& key) {
			return std::ranges::equal_range(pools, std::pair(key.cellInChunk, key.defNameId), {}, placeInChunk);
		}

	} // namespace

	namespace draws {

		uint64_t mix(uint64_t value) {
			value += 0x9E3779B97F4A7C15ULL;
			value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
			value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
			return value ^ (value >> 31U);
		}

		uint64_t combine(uint64_t hash, uint64_t value) {
			return mix(hash ^ mix(value));
		}

		uint64_t nameKey(std::string_view name) {
			uint64_t hash = 0xCBF29CE484222325ULL;
			for (const char character : name) {
				hash = (hash ^ static_cast<uint8_t>(character)) * 0x100000001B3ULL;
			}
			return mix(hash);
		}

		float unit(uint64_t bits) {
			return static_cast<float>(bits >> 40U) * 0x1p-24F;
		}

		float between(uint64_t bits, float low, float high) {
			return low + (high - low) * unit(bits);
		}

		uint32_t wholeBetween(uint64_t bits, uint32_t low, uint32_t high) {
			if (high <= low) {
				return low;
			}
			const uint64_t span = static_cast<uint64_t>(high - low) + 1U;
			return low + static_cast<uint32_t>(((bits >> 32U) * span) >> 32U);
		}

	} // namespace draws

	PlacementExecutor::PlacementExecutor(const AssetRegistry& registry)
		: m_registry(registry) {}

	void PlacementExecutor::initialize() {
		buildDependencyGraph();
		m_initialized = true;
		LOG_DEBUG(Engine, "PlacementExecutor initialized with %zu entity types in spawn order", m_spawnOrder.size());
	}

	void PlacementExecutor::buildDependencyGraph() {
		m_dependencyGraph.clear();
		m_spawnOrder.clear();

		// The graph walks its defs by name, so the spawn order, and with it what the relationships and crown spacing
		// read, is the same whatever order assets load in and with every standard library.
		for (const auto& defName : m_registry.getDefinitionNames()) {
			const auto* def = m_registry.getDefinition(defName);
			if (def == nullptr) {
				continue;
			}

			// Only add to graph if it has biome placement rules
			if (def->placement.biomes.empty()) {
				continue;
			}

			m_dependencyGraph.addNode(defName);

			// Add dependencies from "requires" relationships
			for (const auto& rel : def->placement.relationships) {
				if (rel.kind != RelationshipKind::Requires) {
					continue;
				}

				// Add edges based on target type
				switch (rel.target.type) {
					case EntityRef::Type::DefName:
						m_dependencyGraph.addDependency(defName, rel.target.value);
						break;

					case EntityRef::Type::Group: {
						// Add dependency on all members of the group
						for (const auto& member : m_registry.getGroupMembers(rel.target.value)) {
							m_dependencyGraph.addDependency(defName, member);
						}
						break;
					}

					case EntityRef::Type::Same:
						// Self-reference doesn't create a dependency
						// (we can spawn more of the same type after initial spawn)
						break;
				}
			}
		}

		// Get topological spawn order
		try {
			m_spawnOrder = m_dependencyGraph.getSpawnOrder();
		} catch (const CyclicDependencyError& e) {
			LOG_ERROR(Engine, "Cyclic dependency in entity placement: %s", e.what());
			m_spawnOrder.clear();
		}
	}

	const SpatialIndex* PlacementExecutor::getChunkIndex(world::ChunkCoordinate coord) const {
		auto it = m_chunkIndices.find(coord);
		if (it != m_chunkIndices.end()) {
			return &it->second;
		}
		return nullptr;
	}

	PlacementExecutor::PlacedChunkMemory PlacementExecutor::placedChunkMemory(world::ChunkCoordinate chunk) const {
		PlacedChunkMemory memory;
		if (const SpatialIndex* index = getChunkIndex(chunk)) {
			memory.index = index->memoryBytes();
			memory.index.cells += world::hashNodeBytes<decltype(m_chunkIndices)>();
		}
		if (m_staticEdits.contains(chunk)) {
			memory.records += world::hashNodeBytes<decltype(m_staticEdits)>();
		}
		{
			const std::lock_guard lock(removedEntitiesMutex);
			if (const auto removed = removedEntities.find(chunk); removed != removedEntities.end()) {
				memory.records += world::hashNodeBytes<decltype(removedEntities)>() + world::hashTableBytes(removed->second);
			}
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			if (const auto marks = drawnMarks.find(chunk); marks != drawnMarks.end()) {
				memory.records += world::hashNodeBytes<decltype(drawnMarks)>() + world::hashTableBytes(marks->second);
				for (const auto& [key, kind] : marks->second) {
					memory.records += world::stringHeapBytes(kind);
				}
			}
		}
		for (const auto& [key, readyAt] : m_regrowthReadyAt) {
			if (key.chunk == chunk) {
				memory.records += world::hashNodeBytes<decltype(m_regrowthReadyAt)>();
			}
		}
		if (const auto rolled = rolledPools.find(chunk); rolled != rolledPools.end()) {
			memory.records += world::hashNodeBytes<decltype(rolledPools)>() + rolled->second.capacity() * sizeof(RolledPool);
		}
		for (const auto& [key, count] : changedPools) {
			if (key.chunk == chunk) {
				memory.records += world::hashNodeBytes<decltype(changedPools)>();
			}
		}
		return memory;
	}

	std::vector<world::ChunkCoordinate> PlacementExecutor::recordedChunks() const {
		std::unordered_set<world::ChunkCoordinate> chunks;
		for (const auto& [chunk, edits] : m_staticEdits) {
			chunks.insert(chunk);
		}
		{
			const std::lock_guard lock(removedEntitiesMutex);
			for (const auto& [chunk, keys] : removedEntities) {
				chunks.insert(chunk);
			}
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			for (const auto& [chunk, marks] : drawnMarks) {
				chunks.insert(chunk);
			}
		}
		for (const auto& [key, readyAt] : m_regrowthReadyAt) {
			chunks.insert(key.chunk);
		}
		for (const auto& [chunk, pools] : rolledPools) {
			chunks.insert(chunk);
		}
		for (const auto& [key, count] : changedPools) {
			chunks.insert(key.chunk);
		}
		return {chunks.begin(), chunks.end()};
	}

	std::vector<PlacementExecutor::PlacedHit>
	PlacementExecutor::placedNear(world::WorldPoint center, float radius, const std::function<bool(const PlacedEntity&)>& isWanted) const {
		std::vector<PlacedHit> hits;
		std::vector<world::ChunkCoordinate> chunks;
		world::WorldGrid::active().chunksNear(center, radius, chunks);
		for (const world::ChunkCoordinate& chunk : chunks) {
			if (const SpatialIndex* index = getChunkIndex(chunk)) {
				const glm::dvec2 centerInChunk = world::WorldGrid::active().metersFromMiddle(chunk, center);
				for (const PlacedEntity* entity : index->queryRadius(centerInChunk, radius, isWanted)) {
					hits.push_back({chunk, entity, entity->point(chunk)});
				}
			}
		}
		return hits;
	}

	std::vector<PlacementExecutor::PlacedHit> PlacementExecutor::placedIn(world::WorldPoint low, glm::vec2 size) const {
		std::vector<PlacedHit> hits;
		for (const world::ChunkCoordinate& chunk : world::WorldGrid::active().chunksCovering(low, glm::dvec2(size))) {
			addPlacedIn(chunk, low, size, hits);
		}
		return hits;
	}

	std::vector<PlacementExecutor::PlacedHit>
	PlacementExecutor::placedIn(world::ChunkCoordinate chunk, world::WorldPoint low, glm::vec2 size) const {
		std::vector<PlacedHit> hits;
		addPlacedIn(chunk, low, size, hits);
		return hits;
	}

	void PlacementExecutor::addPlacedIn(world::ChunkCoordinate chunk, world::WorldPoint low, glm::vec2 size, std::vector<PlacedHit>& hits) const {
		const SpatialIndex* index = getChunkIndex(chunk);
		if (index == nullptr) {
			return;
		}
		const world::BoxInChunk box = world::WorldGrid::active().boxInChunk(chunk, low, size);
		for (const PlacedEntity* entity : index->queryBox(box.low, glm::vec2(box.high - box.low))) {
			if (!box.holds(entity->offset.meters())) {
				continue;
			}
			hits.push_back({chunk, entity, entity->point(chunk)});
		}
	}

	SpatialIndex PlacementExecutor::unloadChunk(world::ChunkCoordinate coord) {
		SpatialIndex dropped;
		if (const auto found = m_chunkIndices.find(coord); found != m_chunkIndices.end()) {
			dropped = std::move(found->second);
			m_chunkIndices.erase(found);
		}
		m_staticEdits.erase(coord);
		rolledPools.erase(coord);
		++m_indexRevision;
		return dropped;
	}

	const PlacementExecutor::StaticEdits* PlacementExecutor::staticEdits(world::ChunkCoordinate coord) const {
		const auto it = m_staticEdits.find(coord);
		return it != m_staticEdits.end() ? &it->second : nullptr;
	}

	AsyncChunkPlacementResult
	PlacementExecutor::computeChunkEntities(const ChunkPlacementContext& context) const {
		AsyncChunkPlacementResult result;
		result.coord = context.coord;

		if (!m_initialized) {
			LOG_WARNING(Engine, "PlacementExecutor::computeChunkEntities called before initialize()");
			return result;
		}

		const std::vector<globe::PlacedPlant> plants = context.plants->place(
			{.planet = context.planet->biomes(),
			 .waterIn = [&water = context.planet->water()](const worldgen::globe::GroundArea& area) { return water.around(area); },
			 .ground = *context.ground,
			 .answers = context.ground->answers,
			 .field = context.field}
		);
		result.entities.reserve(plants.size());
		const std::vector<std::string>& kinds = context.plants->kinds();
		struct Pool {
			uint32_t least = 0;
			uint32_t most = 0;
			uint32_t defNameId = 0;
		};
		std::vector<Pool> poolOfKind(kinds.size());
		for (size_t kind = 0; kind < kinds.size(); ++kind) {
			if (const auto* def = m_registry.getDefinition(kinds[kind]); def != nullptr && def->capabilities.harvestable.has_value()) {
				const auto& harvestable = *def->capabilities.harvestable;
				poolOfKind[kind] = {harvestable.totalResourceMin, harvestable.totalResourceMax, m_registry.getDefNameId(kinds[kind])};
			}
		}
		for (const globe::PlacedPlant& plant : plants) {
			const std::optional<ChunkOffset> offset = ChunkOffset::fromMeters(glm::dvec2(plant.micrometers) * 1e-6);
			assert(offset.has_value() && "a plant stands in its chunk");
			result.add({
				.defName = kinds[plant.kind],
				.offset = *offset,
				.rotation = plant.rotation,
				.scale = plant.scale,
				.colorTint = plant.colorTint,
				.anchorRise = plant.anchorRise,
				.isTallOccluder = plant.isTallOccluder,
				.templateId = plant.templateId,
				.traits = plant.traits,
				.key = plant.key,
			});
			// A pool's first roll is a hash of its entity's own key, so it is the same however the chunk's list was built and
			// whatever else in it was removed
			if (const Pool& pool = poolOfKind[plant.kind]; pool.least > 0 && pool.most > 0) {
				result.pools.push_back({
					.entity = plant.key,
					.key = makeEntityStateKey(result.entities.back().point(result.coord), pool.defNameId),
					.count = draws::wholeBetween(drawn(plant.key, Draw::ResourcePool), pool.least, pool.most),
				});
			}
		}

		// After every roll, so what stands in the rest of the chunk does not depend on what was removed
		dropRemovedEntities(result);
		drawMarkedEntities(result);
		std::ranges::stable_sort(result.pools, {}, placeInChunk);

		return result;
	}

	void PlacementExecutor::dropRemovedEntities(AsyncChunkPlacementResult& result) const {
		// Copied out so the main thread never waits on a worker going through a chunk's entities
		RemovedEntityKeys removed;
		{
			const std::lock_guard lock(removedEntitiesMutex);
			const auto			  found = removedEntities.find(result.coord);
			if (found == removedEntities.end()) {
				return;
			}
			removed = found->second;
		}
		const size_t placed = result.entities.size();
		std::erase_if(result.entities, [&removed](const PlacedEntity& entity) { return removed.contains(entity.key); });
		if (result.entities.size() == placed) {
			return;
		}
		std::erase_if(result.pools, [&removed](const RolledPool& pool) { return removed.contains(pool.entity); });
		// Filed again from the list, so the index drops exactly the removed ones, whatever stands within a
		// millimetre of them
		SpatialIndex kept;
		for (const PlacedEntity& entity : result.entities) {
			kept.insert(entity);
		}
		result.spatialIndex = std::move(kept);
	}

	void PlacementExecutor::drawMarkedEntities(AsyncChunkPlacementResult& result) const {
		DrawnMarks marks;
		{
			const std::lock_guard lock(drawnMarksMutex);
			result.drawnMarksVersion = drawnMarksVersion;
			const auto found = drawnMarks.find(result.coord);
			if (found == drawnMarks.end()) {
				return;
			}
			marks = found->second;
		}
		AssetRegistry& registry = AssetRegistry::Get();
		for (PlacedEntity& entity : result.entities) {
			const auto marked = marks.find({entity.offset, m_registry.getDefNameId(entity.defName)});
			if (marked == marks.end()) {
				continue;
			}
			entity.templateId = registry.templateId(entity.defName, entity.traits, marked->second);
			result.spatialIndex.setTemplateId(entity.offset, entity.defName, entity.templateId);
			result.markedEntities.emplace_back(entity.offset, entity.defName);
		}
	}

	void PlacementExecutor::drawWithMark(world::ChunkCoordinate chunk, ChunkOffset offset, const std::string& defName, std::string_view kind) {
		const auto indexIt = m_chunkIndices.find(chunk);
		if (indexIt == m_chunkIndices.end()) {
			return;
		}
		const PlacedEntity* entity = indexIt->second.at(offset, defName);
		if (entity == nullptr) {
			return;
		}
		const uint32_t templateId = AssetRegistry::Get().templateId(defName, entity->traits, kind);
		if (templateId == entity->templateId) {
			return;
		}
		if (!entity->isTallOccluder) {
			++m_staticEdits[chunk].baked[static_cast<size_t>(subChunkIndexOf(entity->offset.meters()))];
		}
		indexIt->second.setTemplateId(offset, defName, templateId);
		++m_indexRevision;
	}

	PlacementExecutor::MarkedEntityKey PlacementExecutor::markedEntityKey(world::WorldPoint point, const std::string& defName) const {
		const world::ChunkCoordinate chunk = point.chunk();
		ChunkOffset					 offset = ChunkOffset::of(point);
		if (const SpatialIndex* index = getChunkIndex(chunk)) {
			if (const PlacedEntity* entity = index->find(world::WorldGrid::active().metersFromMiddle(chunk, point), defName)) {
				offset = entity->offset;
			}
		}
		return {offset, m_registry.getDefNameId(defName)};
	}

	void PlacementExecutor::setMark(world::WorldPoint point, const std::string& defName, std::string_view kind) {
		const AssetDefinition* def = m_registry.getDefinition(defName);
		const std::string_view drawn = def != nullptr && def->drawsMark(kind) ? kind : std::string_view{};
		const world::ChunkCoordinate chunk = point.chunk();
		// Keyed by where the roll stood it, as the index holds it when the chunk is placed.
		const MarkedEntityKey key = markedEntityKey(point, defName);
		{
			const std::lock_guard lock(drawnMarksMutex);
			auto&				  chunkMarks = drawnMarks[chunk];
			const auto			  found = chunkMarks.find(key);
			const std::string_view before = found != chunkMarks.end() ? std::string_view(found->second) : std::string_view{};
			if (before == drawn) {
				if (chunkMarks.empty()) {
					drawnMarks.erase(chunk);
				}
				return;
			}
			if (drawn.empty()) {
				chunkMarks.erase(found);
				if (chunkMarks.empty()) {
					drawnMarks.erase(chunk);
				}
			} else {
				chunkMarks[key] = std::string(drawn);
			}
			++drawnMarksVersion;
		}
		drawWithMark(chunk, key.offset, defName, drawn);
	}

	std::string PlacementExecutor::drawnMark(world::WorldPoint point, const std::string& defName) const {
		const MarkedEntityKey key = markedEntityKey(point, defName);
		const std::lock_guard lock(drawnMarksMutex);
		const auto			  chunkMarks = drawnMarks.find(point.chunk());
		if (chunkMarks == drawnMarks.end()) {
			return {};
		}
		const auto found = chunkMarks->second.find(key);
		return found != chunkMarks->second.end() ? found->second : std::string();
	}

	void PlacementExecutor::storeChunkResult(AsyncChunkPlacementResult&& result) {
		if (result.pools.empty()) {
			rolledPools.erase(result.coord);
		} else {
			rolledPools[result.coord] = std::move(result.pools);
		}

		// A new index is baked afresh when its chunk is in view, so its edit counts start level with it.
		m_chunkIndices[result.coord] = std::move(result.spatialIndex);
		m_staticEdits.erase(result.coord);
		++m_indexRevision;

		// A mark set or taken off while the chunk was rolled on a worker: draw what it drew marked, and what is marked now,
		// with the marks as they are now.
		std::optional<DrawnMarks> marks;
		{
			const std::lock_guard lock(drawnMarksMutex);
			if (result.drawnMarksVersion != drawnMarksVersion) {
				const auto found = drawnMarks.find(result.coord);
				marks = found != drawnMarks.end() ? found->second : DrawnMarks{};
			}
		}
		if (marks.has_value()) {
			for (const auto& [offset, defName] : result.markedEntities) {
				if (!marks->contains(MarkedEntityKey{offset, m_registry.getDefNameId(defName)})) {
					drawWithMark(result.coord, offset, defName, {});
				}
			}
			for (const auto& [key, kind] : *marks) {
				drawWithMark(result.coord, key.offset, m_registry.getDefName(key.defNameId), kind);
			}
		}
	}

	void PlacementExecutor::clear() {
		m_dependencyGraph.clear();
		m_spawnOrder.clear();
		m_chunkIndices.clear();
		m_staticEdits.clear();
		++m_indexRevision;
		m_regrowthReadyAt.clear();
		m_regrowthSweepSize = kMinRegrowthSweepSize;
		rolledPools.clear();
		changedPools.clear();
		{
			const std::lock_guard lock(removedEntitiesMutex);
			removedEntities.clear();
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			drawnMarks.clear();
			++drawnMarksVersion;
		}
		m_initialized = false;
	}

	EntityStateKey PlacementExecutor::makeEntityStateKey(world::WorldPoint point, const std::string& defName) const {
		return makeEntityStateKey(point, m_registry.getDefNameId(defName));
	}

	EntityStateKey PlacementExecutor::makeEntityStateKey(world::WorldPoint point, uint32_t defNameId) {
		constexpr world::CellSize kStateCellSize = *world::CellSize::fromMillimeters(100);
		return EntityStateKey{
			.chunk = point.chunk(),
			.cellInChunk = world::WorldGrid::active().cellInChunk(point, kStateCellSize),
			.defNameId = defNameId,
		};
	}

	RemovalCursor PlacementExecutor::followRemovals() {
		m_removals.keep();
		RemovalCursor cursor(m_removals.version());
		m_removalReaders.push_back(cursor.read);
		return cursor;
	}

	void PlacementExecutor::forgetReadRemovals() {
		std::erase_if(m_removalReaders, [](const std::weak_ptr<uint64_t>& reader) { return reader.expired(); });
		uint64_t readByAll = m_removals.version();
		for (const std::weak_ptr<uint64_t>& reader : m_removalReaders) {
			readByAll = std::min(readByAll, *reader.lock());
		}
		m_removals.forgetBefore(readByAll);
	}

	bool PlacementExecutor::removeEntity(world::ChunkCoordinate coord, world::WorldPoint point, const std::string& defName) {
		assert(!readingRemovals && "a removal reader's visit removed an entity");
		auto it = m_chunkIndices.find(coord);
		if (it == m_chunkIndices.end()) {
			LOG_WARNING(Engine, "PlacementExecutor::removeEntity: Chunk %s not found", world::chunkText(coord).c_str());
			return false;
		}

		const PlacedEntity* found = it->second.find(world::WorldGrid::active().metersFromMiddle(coord, point), defName);
		const AssetDefinition* const def = m_registry.getDefinition(defName);
		if (found == nullptr || (def != nullptr && def->placement.pole)) { // a pole's thing is there for good
			return false;
		}
		// The log records the stored point: the match allows 1 mm of slack, and the entry is
		// how the nav mesh finds the entity's ring.
		const glm::dvec2		storedInChunk = found->offset.meters();
		const world::WorldPoint stored = found->point(coord);
		const uint64_t			key = found->key;
		const ChunkOffset		storedOffset = found->offset;
		const bool				groundcover = def != nullptr && def->role == AssetRole::Groundcover;
		if (!found->isTallOccluder && !groundcover) {
			++m_staticEdits[coord].baked[static_cast<size_t>(subChunkIndexOf(storedInChunk))];
		}
		const uint64_t indexBefore = it->second.membershipVersion();
		it->second.remove(storedOffset, defName);
		++m_indexRevision;
		forgetEntityState(stored, defName);
		{
			const std::lock_guard lock(removedEntitiesMutex);
			removedEntities[coord].insert(key);
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			if (const auto chunkMarks = drawnMarks.find(coord);
				chunkMarks != drawnMarks.end() && chunkMarks->second.erase(MarkedEntityKey{storedOffset, m_registry.getDefNameId(defName)}) > 0) {
				if (chunkMarks->second.empty()) {
					drawnMarks.erase(chunkMarks);
				}
				++drawnMarksVersion;
			}
		}
		m_removals.record(
			{.coord = coord,
			 .point = stored,
			 .storedOffset = storedOffset,
			 .defName = defName,
			 .indexBefore = indexBefore,
			 .indexAfter = it->second.membershipVersion()}
		);
		forgetReadRemovals();
		LOG_DEBUG(
			Engine,
			"PlacementExecutor: Removed entity %s at (%.3f, %.3f) m in chunk %s",
			defName.c_str(),
			storedInChunk.x,
			storedInChunk.y,
			world::chunkText(coord).c_str()
		);
		return true;
	}

	void PlacementExecutor::forgetEntityState(world::WorldPoint point, const std::string& defName) {
		const EntityStateKey key = makeEntityStateKey(point, defName);
		m_regrowthReadyAt.erase(key);
		changedPools.erase(key);
		if (const auto rolled = rolledPools.find(key.chunk); rolled != rolledPools.end()) {
			const auto gone = poolsWithKey(rolled->second, key);
			rolled->second.erase(gone.begin(), gone.end());
		}
	}

	void PlacementExecutor::startRegrowth(world::WorldPoint point, uint32_t defNameId, double now, double seconds) {
		if (m_regrowthReadyAt.size() >= m_regrowthSweepSize) {
			std::erase_if(m_regrowthReadyAt, [now](const auto& entry) { return entry.second <= now; });
			m_regrowthSweepSize = std::max(kMinRegrowthSweepSize, 2 * m_regrowthReadyAt.size());
		}
		m_regrowthReadyAt.insert_or_assign(makeEntityStateKey(point, defNameId), now + seconds);
		LOG_DEBUG(
			Engine,
			"PlacementExecutor: %s at (%.3f, %.3f) m in chunk %s regrows for %.1fs",
			m_registry.getDefName(defNameId).c_str(),
			point.metersFromMiddle().x, point.metersFromMiddle().y, world::chunkText(point.chunk()).c_str(),
			seconds
		);
	}

	std::optional<double> PlacementExecutor::regrowthReadyAt(world::WorldPoint point, uint32_t defNameId, double now) {
		const auto it = m_regrowthReadyAt.find(makeEntityStateKey(point, defNameId));
		if (it == m_regrowthReadyAt.end()) {
			return std::nullopt;
		}
		if (it->second <= now) {
			m_regrowthReadyAt.erase(it);
			return std::nullopt;
		}
		return it->second;
	}

	void PlacementExecutor::initResourceCount(world::WorldPoint point, const std::string& defName, uint32_t count) {
		changedPools[makeEntityStateKey(point, defName)] = count;
		LOG_DEBUG(
			Engine,
			"PlacementExecutor: Initialized resource count for %s at (%.3f, %.3f) m in chunk %s = %u",
			defName.c_str(),
			point.metersFromMiddle().x, point.metersFromMiddle().y, world::chunkText(point.chunk()).c_str(),
			count
		);
	}

	std::optional<uint32_t> PlacementExecutor::getResourceCount(world::WorldPoint point, const std::string& defName) const {
		const std::optional<uint32_t> units = unitsIn(makeEntityStateKey(point, defName));
		return units == 0U ? std::nullopt : units;
	}

	std::optional<uint32_t> PlacementExecutor::unitsIn(const EntityStateKey& key) const {
		if (const auto changed = changedPools.find(key); changed != changedPools.end()) {
			return changed->second;
		}
		const auto rolled = rolledPools.find(key.chunk);
		if (rolled == rolledPools.end()) {
			return std::nullopt;
		}
		const auto pools = poolsWithKey(rolled->second, key);
		return pools.empty() ? std::nullopt : std::optional(pools.front().count);
	}

	uint32_t PlacementExecutor::decrementResourceCount(world::WorldPoint point, const std::string& defName, uint32_t requested) {
		const EntityStateKey		  key = makeEntityStateKey(point, defName);
		const std::optional<uint32_t> before = unitsIn(key);
		if (!before.has_value()) {
			// No resource tracking for this entity - nothing to withdraw
			return 0;
		}

		const uint32_t removed = std::min(requested, *before);
		const uint32_t left = *before - removed;
		if (removed > 0) {
			changedPools.insert_or_assign(key, left);
		}

		if (left == 0) {
			LOG_DEBUG(
				Engine, "PlacementExecutor: Resource depleted for %s at (%.3f, %.3f) m in chunk %s", defName.c_str(),
				point.metersFromMiddle().x, point.metersFromMiddle().y, world::chunkText(point.chunk()).c_str()
			);
		} else {
			LOG_DEBUG(
				Engine,
				"PlacementExecutor: Withdrew %u from %s at (%.3f, %.3f) m in chunk %s, remaining = %u",
				removed,
				defName.c_str(),
				point.metersFromMiddle().x, point.metersFromMiddle().y, world::chunkText(point.chunk()).c_str(),
				left
			);
		}
		return removed;
	}

} // namespace assets
