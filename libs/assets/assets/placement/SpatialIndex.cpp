#include "SpatialIndex.h"

#include <world/coordinates/Nanometers.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <utility>

namespace assets {

	namespace {

		constexpr int64_t kNanometersPerMicrometer = 1'000;

		/// The entity's place less `from`, in metres, as a float.
		[[nodiscard]] glm::vec2 offsetFrom(glm::dvec2 from, const PlacedEntity& entity) {
			return glm::vec2(entity.offset.meters() - from);
		}

		/// The one test for "this is the entity at that place": find(), and through it remove()
		/// and contains(), use it.
		[[nodiscard]] bool isEntityAt(const PlacedEntity& entity, glm::dvec2 metersInChunk, const std::string& defName) {
			constexpr float kEpsilon = 0.001F;
			const glm::vec2 diff = offsetFrom(metersInChunk, entity);
			return entity.defName == defName && diff.x * diff.x + diff.y * diff.y < kEpsilon * kEpsilon;
		}

		[[nodiscard]] std::optional<uint32_t> micrometersOf(double meters) {
			const int64_t micrometers = world::nanometers::floorDivide(world::nanometers::fromMeters(meters), kNanometersPerMicrometer);
			if (micrometers < 0 || micrometers >= world::kChunkMicrometers) {
				return std::nullopt;
			}
			return static_cast<uint32_t>(micrometers);
		}

	} // namespace

	std::optional<ChunkOffset> ChunkOffset::fromMeters(glm::dvec2 metersInChunk) {
		if (!std::isfinite(metersInChunk.x) || !std::isfinite(metersInChunk.y)) {
			return std::nullopt;
		}
		const std::optional<uint32_t> east = micrometersOf(metersInChunk.x);
		const std::optional<uint32_t> north = micrometersOf(metersInChunk.y);
		if (!east || !north) {
			return std::nullopt;
		}
		ChunkOffset offset;
		offset.x = *east;
		offset.y = *north;
		return offset;
	}

	ChunkOffset ChunkOffset::of(world::WorldPoint point) {
		const std::optional<ChunkOffset> offset = fromMeters(point.metersInChunk());
		assert(offset.has_value() && "a point's metres in its chunk are in the chunk");
		return *offset;
	}

	glm::dvec2 ChunkOffset::meters() const {
		constexpr double kPerMeter = 1'000'000.0;
		return {static_cast<double>(x) / kPerMeter, static_cast<double>(y) / kPerMeter};
	}

	glm::dvec2 metersInChunk(const world::WorldGrid& grid, world::ChunkCoordinate chunk, world::WorldPoint point) {
		assert(point.sheet() == chunk.sheet() && "a chunk's frame holds only its own sheet's points");
		namespace nanometers = world::nanometers;
		const world::ChunkCoordinate pointChunk = point.chunk();
		const glm::dvec2			 inPointChunk = point.metersInChunk();
		std::int64_t				 east = static_cast<std::int64_t>(pointChunk.column() - chunk.column()) * nanometers::kPerChunk +
							nanometers::fromMeters(inPointChunk.x);
		const std::int64_t north = static_cast<std::int64_t>(pointChunk.row() - chunk.row()) * nanometers::kPerChunk +
								   nanometers::fromMeters(inPointChunk.y);
		// The short way round, the rule world::offsetExact keeps
		const std::int64_t width = grid.widthNanometers();
		east = nanometers::floorModulo(east, width);
		if (east > width / 2) {
			east -= width;
		}
		return {nanometers::toMeters(east), nanometers::toMeters(north)};
	}

	world::WorldPoint PlacedEntity::point(const world::WorldGrid& grid, world::ChunkCoordinate chunk) const {
		return world::WorldPoint(grid, chunk, offset.meters());
	}

	SpatialIndex::SpatialIndex(world::CellSize cellSize)
		: m_cellMicrometers(static_cast<uint32_t>(cellSize.nanometers() / kNanometersPerMicrometer)),
		  m_cellsPerSide(static_cast<int32_t>(world::kChunkMicrometers / m_cellMicrometers)) {}

	uint64_t SpatialIndex::nextVersion() {
		static std::atomic<uint64_t> counter{0};
		return counter.fetch_add(1, std::memory_order_relaxed) + 1;
	}

	std::optional<uint32_t> SpatialIndex::cellOf(glm::dvec2 metersInChunk) const {
		const std::optional<ChunkOffset> offset = ChunkOffset::fromMeters(metersInChunk);
		if (!offset) {
			return std::nullopt;
		}
		return (offset->yMicrometers() / m_cellMicrometers) * static_cast<uint32_t>(m_cellsPerSide) + offset->xMicrometers() / m_cellMicrometers;
	}

	template <typename Visit> void SpatialIndex::eachInBox(glm::dvec2 low, glm::dvec2 size, Visit&& visit) const {
		if (size.x < 0.0 || size.y < 0.0) {
			return;
		}
		// The cells the box touches, edges included, kept to the chunk's own: the rest hold nothing
		const double cellMeters = static_cast<double>(m_cellMicrometers) / 1'000'000.0;
		const auto	 cellAt = [&](double meters) {
			  return static_cast<int64_t>(std::floor(meters / cellMeters));
		};
		const int64_t lastCell = m_cellsPerSide - 1;
		const int64_t firstColumn = std::max<int64_t>(cellAt(low.x), 0);
		const int64_t lastColumn = std::min<int64_t>(cellAt(low.x + size.x), lastCell);
		const int64_t firstRow = std::max<int64_t>(cellAt(low.y), 0);
		const int64_t lastRow = std::min<int64_t>(cellAt(low.y + size.y), lastCell);
		for (int64_t column = firstColumn; column <= lastColumn; ++column) {
			for (int64_t row = firstRow; row <= lastRow; ++row) {
				const auto cellIt = m_cells.find(static_cast<uint32_t>(row * m_cellsPerSide + column));
				if (cellIt == m_cells.end()) {
					continue;
				}
				for (const PlacedEntity& entity : cellIt->second) {
					if (!visit(entity)) {
						return;
					}
				}
			}
		}
	}

	void SpatialIndex::insert(const PlacedEntity& entity) {
		const ChunkOffset offset = entity.offset;
		m_cells[(offset.yMicrometers() / m_cellMicrometers) * static_cast<uint32_t>(m_cellsPerSide) + offset.xMicrometers() / m_cellMicrometers]
			.push_back(entity);
		++m_entityCount;
		m_version.value = nextVersion();
	}

	const PlacedEntity* SpatialIndex::find(glm::dvec2 metersInChunk, const std::string& defName) const {
		const std::optional<uint32_t> cell = cellOf(metersInChunk);
		if (!cell) {
			return nullptr;
		}
		const auto cellIt = m_cells.find(*cell);
		if (cellIt == m_cells.end()) {
			return nullptr;
		}
		const auto it = std::ranges::find_if(cellIt->second, [&](const PlacedEntity& e) { return isEntityAt(e, metersInChunk, defName); });
		return it != cellIt->second.end() ? &*it : nullptr;
	}

	bool SpatialIndex::remove(glm::dvec2 metersInChunk, const std::string& defName) {
		const PlacedEntity* found = find(metersInChunk, defName);
		if (found == nullptr) {
			return false;
		}
		const auto cellIt	= m_cells.find(*cellOf(metersInChunk));
		auto&	   entities = cellIt->second;
		entities.erase(entities.begin() + (found - entities.data()));
		--m_entityCount;
		m_version.value = nextVersion();

		if (entities.empty()) {
			m_cells.erase(cellIt);
		}
		return true;
	}

	const PlacedEntity* SpatialIndex::at(ChunkOffset offset, const std::string& defName) const {
		const auto cellIt = m_cells.find(*cellOf(offset.meters()));
		if (cellIt == m_cells.end()) {
			return nullptr;
		}
		const auto it = std::ranges::find_if(cellIt->second, [&](const PlacedEntity& entity) {
			return entity.offset == offset && entity.defName == defName;
		});
		return it != cellIt->second.end() ? &*it : nullptr;
	}

	bool SpatialIndex::setTemplateId(ChunkOffset offset, const std::string& defName, uint32_t templateId) {
		const PlacedEntity* found = at(offset, defName);
		if (found == nullptr) {
			return false;
		}
		if (found->templateId != templateId) {
			auto& entities = m_cells.find(*cellOf(offset.meters()))->second;
			entities[static_cast<size_t>(found - entities.data())].templateId = templateId;
			m_version.value = nextVersion();
		}
		return true;
	}

	bool SpatialIndex::contains(glm::dvec2 metersInChunk, const std::string& defName) const {
		return find(metersInChunk, defName) != nullptr;
	}

	void SpatialIndex::clear() {
		m_cells.clear();
		m_entityCount = 0;
		m_version.value = nextVersion();
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryRadius(glm::dvec2 center, float radius) const {
		std::vector<const PlacedEntity*> result;
		const float						 radiusSq = radius * radius;
		eachInBox(center - glm::dvec2(radius), glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			const glm::vec2 diff = offsetFrom(center, entity);
			if (diff.x * diff.x + diff.y * diff.y <= radiusSq) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	bool SpatialIndex::hasNearby(glm::dvec2 center, float radius, const std::string& defName) const {
		const float radiusSq = radius * radius;
		bool		found = false;
		eachInBox(center - glm::dvec2(radius), glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			if (entity.defName != defName) {
				return true;
			}
			const glm::vec2 diff = offsetFrom(center, entity);
			found				 = diff.x * diff.x + diff.y * diff.y <= radiusSq;
			return !found;
		});
		return found;
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryBox(glm::dvec2 low, glm::vec2 size) const {
		std::vector<const PlacedEntity*> result;
		eachInBox(low, glm::dvec2{size}, [&](const PlacedEntity& entity) {
			const glm::vec2 at = offsetFrom(low, entity);
			if (at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	bool SpatialIndex::hasNearbyGroup(glm::dvec2 center, float radius, const std::unordered_set<std::string>& defNames) const {
		const float radiusSq = radius * radius;
		bool		found = false;
		eachInBox(center - glm::dvec2(radius), glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			if (!defNames.contains(entity.defName)) {
				return true;
			}
			const glm::vec2 diff = offsetFrom(center, entity);
			found				 = diff.x * diff.x + diff.y * diff.y <= radiusSq;
			return !found;
		});
		return found;
	}

	std::vector<const PlacedEntity*> SpatialIndex::all() const {
		std::vector<const PlacedEntity*> result;
		result.reserve(m_entityCount);
		for (const auto& [cell, entities] : m_cells) {
			for (const auto& entity : entities) {
				result.push_back(&entity);
			}
		}
		return result;
	}

	std::vector<PlacedEntity> SpatialIndex::allEntities() const {
		std::vector<PlacedEntity> result;
		result.reserve(m_entityCount);
		for (const auto& [cell, entities] : m_cells) {
			for (const auto& entity : entities) {
				result.push_back(entity);
			}
		}
		return result;
	}

	SpatialIndex::Memory SpatialIndex::memoryBytes() const {
		Memory memory;
		memory.cells = sizeof(SpatialIndex) + world::hashTableBytes(m_cells);
		for (const auto& [cell, entities] : m_cells) {
			memory.entities += world::vectorBytes(entities);
			for (const PlacedEntity& entity : entities) {
				memory.defNames += world::stringHeapBytes(entity.defName);
			}
		}
		return memory;
	}

} // namespace assets
