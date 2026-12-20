#include "SpatialIndex.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace assets {

	namespace {

		/// The one test for "this is the entity at that point": find(), and through it remove()
		/// and contains(), use it.
		[[nodiscard]] bool isEntityAt(const PlacedEntity& entity, world::WorldPoint point, const std::string& defName) {
			constexpr float kEpsilon = 0.001F;
			const glm::vec2 diff = world::offset(point, entity.point);
			return entity.defName == defName && diff.x * diff.x + diff.y * diff.y < kEpsilon * kEpsilon;
		}

	} // namespace

	SpatialIndex::SpatialIndex(world::CellSize cellSize)
		: m_cellSize(cellSize) {}

	uint64_t SpatialIndex::nextVersion() {
		static std::atomic<uint64_t> counter{0};
		return counter.fetch_add(1, std::memory_order_relaxed) + 1;
	}

	world::WorldCell SpatialIndex::cellOf(world::WorldPoint point) const {
		return world::WorldGrid::active().cell(point, m_cellSize);
	}

	template <typename Visit> void SpatialIndex::eachInBox(world::WorldPoint low, glm::dvec2 size, Visit&& visit) const {
		world::WorldGrid::active().eachCellCovering(low, size, m_cellSize, [&](const world::WorldCell& cell) {
			const auto cellIt = m_cells.find(cell);
			if (cellIt == m_cells.end()) {
				return true;
			}
			for (const PlacedEntity& entity : cellIt->second) {
				if (!visit(entity)) {
					return false;
				}
			}
			return true;
		});
	}

	void SpatialIndex::insert(const PlacedEntity& entity) {
		m_cells[cellOf(entity.point)].push_back(entity);
		++m_entityCount;
		m_version.value = nextVersion();
	}

	const PlacedEntity* SpatialIndex::find(world::WorldPoint point, const std::string& defName) const {
		const auto cellIt = m_cells.find(cellOf(point));
		if (cellIt == m_cells.end()) {
			return nullptr;
		}
		const auto it = std::ranges::find_if(cellIt->second, [&](const PlacedEntity& e) { return isEntityAt(e, point, defName); });
		return it != cellIt->second.end() ? &*it : nullptr;
	}

	bool SpatialIndex::remove(world::WorldPoint point, const std::string& defName) {
		const PlacedEntity* found = find(point, defName);
		if (found == nullptr) {
			return false;
		}
		const auto cellIt	= m_cells.find(cellOf(point));
		auto&	   entities = cellIt->second;
		entities.erase(entities.begin() + (found - entities.data()));
		--m_entityCount;
		m_version.value = nextVersion();

		if (entities.empty()) {
			m_cells.erase(cellIt);
		}
		return true;
	}

	bool SpatialIndex::setTemplateId(world::WorldPoint point, const std::string& defName, uint32_t templateId) {
		const PlacedEntity* found = find(point, defName);
		if (found == nullptr) {
			return false;
		}
		if (found->templateId != templateId) {
			auto& entities = m_cells.find(cellOf(point))->second;
			entities[static_cast<size_t>(found - entities.data())].templateId = templateId;
			m_version.value = nextVersion();
		}
		return true;
	}

	bool SpatialIndex::contains(world::WorldPoint point, const std::string& defName) const {
		return find(point, defName) != nullptr;
	}

	void SpatialIndex::clear() {
		m_cells.clear();
		m_entityCount = 0;
		m_version.value = nextVersion();
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryRadius(world::WorldPoint center, float radius) const {
		std::vector<const PlacedEntity*> result;
		const float						 radiusSq = radius * radius;
		eachInBox(center + glm::vec2{-radius, -radius}, glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			const glm::vec2 diff = world::offset(center, entity.point);
			if (diff.x * diff.x + diff.y * diff.y <= radiusSq) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	bool SpatialIndex::hasNearby(world::WorldPoint center, float radius, const std::string& defName) const {
		const float radiusSq = radius * radius;
		bool		found = false;
		eachInBox(center + glm::vec2{-radius, -radius}, glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			if (entity.defName != defName) {
				return true;
			}
			const glm::vec2 diff = world::offset(center, entity.point);
			found				 = diff.x * diff.x + diff.y * diff.y <= radiusSq;
			return !found;
		});
		return found;
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryBox(world::WorldPoint low, glm::vec2 size) const {
		std::vector<const PlacedEntity*> result;
		eachInBox(low, glm::dvec2{size}, [&](const PlacedEntity& entity) {
			const glm::vec2 at = world::offset(low, entity.point);
			if (at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	bool SpatialIndex::hasNearbyGroup(world::WorldPoint center, float radius, const std::unordered_set<std::string>& defNames) const {
		const float radiusSq = radius * radius;
		bool		found = false;
		eachInBox(center + glm::vec2{-radius, -radius}, glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			if (!defNames.contains(entity.defName)) {
				return true;
			}
			const glm::vec2 diff = world::offset(center, entity.point);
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

} // namespace assets
