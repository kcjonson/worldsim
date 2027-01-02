#include "SpatialIndex.h"

#include "assets/AssetRegistry.h"

#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <utility>

namespace assets {

	namespace {

		constexpr double kPerMeter = 1'000'000.0;
		// Past any chunk's farthest corner.
		constexpr double kMostMeters = 2'000.0;

		// Cells are counted from the chunk's middle, both ways.
		int32_t cellAt(int32_t micrometers, int32_t cellMicrometers) {
			const int32_t cell = micrometers / cellMicrometers;
			return micrometers % cellMicrometers < 0 ? cell - 1 : cell;
		}
		uint32_t cellKey(int32_t column, int32_t row) {
			return static_cast<uint32_t>(row) << 16U | (static_cast<uint32_t>(column) & 0xFFFFU);
		}

		/// The entity's place less `from`, in metres, as a float.
		[[nodiscard]] glm::vec2 offsetFrom(glm::dvec2 from, const PlacedEntity& entity) {
			return glm::vec2(entity.offset.meters() - from);
		}

		/// How far off a place may be asked for: a point converts back to metres a fraction of a millimetre away.
		constexpr double kSlackMeters = 0.001;

		/// The one test for "this is the entity at that place": find(), and through it contains(),
		/// uses it.
		[[nodiscard]] bool isEntityAt(const PlacedEntity& entity, glm::dvec2 metersFromMiddle, const std::string& defName) {
			constexpr auto	kSlack = static_cast<float>(kSlackMeters);
			const glm::vec2 diff = offsetFrom(metersFromMiddle, entity);
			return entity.defName == defName && diff.x * diff.x + diff.y * diff.y < kSlack * kSlack;
		}

	} // namespace

	std::optional<ChunkOffset> ChunkOffset::fromMeters(glm::dvec2 metersFromMiddle) {
		if (!(std::abs(metersFromMiddle.x) <= kMostMeters && std::abs(metersFromMiddle.y) <= kMostMeters)) {
			return std::nullopt;
		}
		ChunkOffset offset;
		offset.x = static_cast<int32_t>(std::lround(metersFromMiddle.x * kPerMeter));
		offset.y = static_cast<int32_t>(std::lround(metersFromMiddle.y * kPerMeter));
		return offset;
	}

	ChunkOffset ChunkOffset::of(world::WorldPoint point) {
		const std::optional<ChunkOffset> offset = fromMeters(point.metersFromMiddle());
		assert(offset.has_value() && "a point's metres in its chunk are in the chunk");
		return *offset;
	}

	glm::dvec2 ChunkOffset::meters() const {
		return {static_cast<double>(x) / kPerMeter, static_cast<double>(y) / kPerMeter};
	}

	world::WorldPoint PlacedEntity::point(world::ChunkCoordinate chunk) const {
		return world::WorldPoint::fromMiddle(chunk, offset.meters());
	}

	SpatialIndex::SpatialIndex(world::CellSize cellSize)
		: m_cellMicrometers(static_cast<int32_t>(std::lround(cellSize.meters() * kPerMeter))) {}

	uint64_t SpatialIndex::nextVersion() {
		static std::atomic<uint64_t> counter{0};
		return counter.fetch_add(1, std::memory_order_relaxed) + 1;
	}

	std::optional<uint32_t> SpatialIndex::cellOf(glm::dvec2 metersFromMiddle) const {
		const std::optional<ChunkOffset> offset = ChunkOffset::fromMeters(metersFromMiddle);
		if (!offset) {
			return std::nullopt;
		}
		return cellKey(cellAt(offset->xMicrometers(), m_cellMicrometers), cellAt(offset->yMicrometers(), m_cellMicrometers));
	}

	template <typename Visit> void SpatialIndex::eachInBox(glm::dvec2 low, glm::dvec2 size, Visit&& visit) const {
		if (size.x < 0.0 || size.y < 0.0) {
			return;
		}
		// The cells the box touches, edges included, as far as any chunk goes: the rest hold nothing
		const double cellMeters = static_cast<double>(m_cellMicrometers) / kPerMeter;
		const auto	 cellOfMeters = [cellMeters](double meters) {
			  return static_cast<int32_t>(std::floor(std::clamp(meters, -kMostMeters, kMostMeters) / cellMeters));
		};
		const int32_t firstColumn = cellOfMeters(low.x);
		const int32_t lastColumn = cellOfMeters(low.x + size.x);
		const int32_t firstRow = cellOfMeters(low.y);
		const int32_t lastRow = cellOfMeters(low.y + size.y);
		for (int32_t column = firstColumn; column <= lastColumn; ++column) {
			for (int32_t row = firstRow; row <= lastRow; ++row) {
				const auto cellIt = m_cells.find(cellKey(column, row));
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
		std::vector<PlacedEntity>& cell =
			m_cells[cellKey(cellAt(offset.xMicrometers(), m_cellMicrometers), cellAt(offset.yMicrometers(), m_cellMicrometers))];
		cell.push_back(entity);
		cell.back().defNameId = static_cast<uint16_t>(AssetRegistry::Get().getDefNameId(cell.back().defName)); // the registry reports one too many
		++m_entityCount;
		membershipChanged(entity.isTallOccluder);
	}

	const PlacedEntity* SpatialIndex::find(glm::dvec2 metersFromMiddle, const std::string& defName) const {
		const auto inCell = [&](uint32_t cell) -> const PlacedEntity* {
			const auto cellIt = m_cells.find(cell);
			if (cellIt == m_cells.end()) {
				return nullptr;
			}
			const auto it = std::ranges::find_if(cellIt->second, [&](const PlacedEntity& e) { return isEntityAt(e, metersFromMiddle, defName); });
			return it != cellIt->second.end() ? &*it : nullptr;
		};
		const std::optional<uint32_t> cell = cellOf(metersFromMiddle);
		if (!cell) {
			return nullptr;
		}
		if (const PlacedEntity* found = inCell(*cell)) {
			return found;
		}
		// Within the slack of a border, the entity may be filed over it
		for (const double east : {-kSlackMeters, kSlackMeters}) {
			for (const double south : {-kSlackMeters, kSlackMeters}) {
				const std::optional<uint32_t> neighbour = cellOf(metersFromMiddle + glm::dvec2(east, south));
				if (!neighbour || *neighbour == *cell) {
					continue;
				}
				if (const PlacedEntity* found = inCell(*neighbour)) {
					return found;
				}
			}
		}
		return nullptr;
	}

	bool SpatialIndex::remove(ChunkOffset offset, const std::string& defName) {
		const PlacedEntity* found = at(offset, defName);
		if (found == nullptr) {
			return false;
		}
		const bool tall = found->isTallOccluder;
		const auto cellIt	= m_cells.find(*cellOf(offset.meters()));
		auto&	   entities = cellIt->second;
		entities.erase(entities.begin() + (found - entities.data()));
		--m_entityCount;
		membershipChanged(tall);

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
			if (found->isTallOccluder) {
				m_tallVersion.value = nextVersion();
			}
		}
		return true;
	}

	bool SpatialIndex::contains(glm::dvec2 metersFromMiddle, const std::string& defName) const {
		return find(metersFromMiddle, defName) != nullptr;
	}

	void SpatialIndex::clear() {
		m_cells.clear();
		m_entityCount = 0;
		membershipChanged(true);
	}

	std::vector<const PlacedEntity*>
	SpatialIndex::queryRadius(glm::dvec2 center, float radius, const std::function<bool(const PlacedEntity&)>& isWanted) const {
		std::vector<const PlacedEntity*> result;
		const float						 radiusSq = radius * radius;
		eachInBox(center - glm::dvec2(radius), glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			const glm::vec2 diff = offsetFrom(center, entity);
			if (diff.x * diff.x + diff.y * diff.y <= radiusSq && (!isWanted || isWanted(entity))) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	bool SpatialIndex::hasNearby(glm::dvec2 center, float radius, const std::string& defName) const {
		return hasNearby(center, radius, [&defName](const PlacedEntity& entity) { return entity.defName == defName; });
	}

	bool SpatialIndex::hasNearby(glm::dvec2 center, float radius, const std::function<bool(const PlacedEntity&)>& isIt) const {
		const float radiusSq = radius * radius;
		bool		found = false;
		eachInBox(center - glm::dvec2(radius), glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			const glm::vec2 diff = offsetFrom(center, entity);
			found = diff.x * diff.x + diff.y * diff.y <= radiusSq && isIt(entity);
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
		memory.cells = world::hashTableBytes(m_cells);
		for (const auto& [cell, entities] : m_cells) {
			memory.entities += world::vectorBytes(entities);
			for (const PlacedEntity& entity : entities) {
				memory.defNames += world::stringHeapBytes(entity.defName);
			}
		}
		return memory;
	}

} // namespace assets
