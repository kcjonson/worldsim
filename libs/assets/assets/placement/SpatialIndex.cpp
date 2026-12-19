#include "SpatialIndex.h"

#include <glm/common.hpp>

#include <algorithm>
#include <atomic>
#include <utility>

namespace assets {

	namespace {

		/// The one test for "this is the entity at that position": find(), and through it remove()
		/// and contains(), use it.
		[[nodiscard]] bool isEntityAt(const PlacedEntity& entity, glm::vec2 position, const std::string& defName) {
			constexpr float kEpsilon = 0.001F;
			const glm::vec2 diff = entity.position - position;
			return entity.defName == defName && diff.x * diff.x + diff.y * diff.y < kEpsilon * kEpsilon;
		}

	} // namespace

	world::WorldPoint PlacedEntity::point() const {
		return world::WorldPoint{} + position;
	}

	SpatialIndex::SpatialIndex(world::CellSize cellSize)
		: m_cellSize(cellSize) {}

	uint64_t SpatialIndex::nextVersion() {
		static std::atomic<uint64_t> counter{0};
		return counter.fetch_add(1, std::memory_order_relaxed) + 1;
	}

	world::WorldCell SpatialIndex::cellOf(glm::vec2 position) const {
		return world::WorldGrid::active().cell(world::WorldPoint{} + position, m_cellSize);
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

	template <typename Visit> void SpatialIndex::eachInRect(glm::vec2 lowest, glm::vec2 highest, Visit&& visit) const {
		lowest = glm::max(lowest, m_lowest);
		highest = glm::min(highest, m_highest);
		if (!(lowest.x <= highest.x && lowest.y <= highest.y)) {
			return;
		}
		const world::WorldPoint low = world::WorldPoint{} + lowest;
		eachInBox(low, world::offsetExact(low, world::WorldPoint{} + highest), std::forward<Visit>(visit));
	}

	void SpatialIndex::insert(const PlacedEntity& entity) {
		m_cells[cellOf(entity.position)].push_back(entity);
		if (m_lowest.x > m_highest.x) {
			m_lowest = m_highest = entity.position;
		} else {
			m_lowest = glm::min(m_lowest, entity.position);
			m_highest = glm::max(m_highest, entity.position);
		}
		++m_entityCount;
		m_version.value = nextVersion();
	}

	const PlacedEntity* SpatialIndex::find(glm::vec2 position, const std::string& defName) const {
		const auto cellIt = m_cells.find(cellOf(position));
		if (cellIt == m_cells.end()) {
			return nullptr;
		}
		const auto it = std::ranges::find_if(cellIt->second, [&](const PlacedEntity& e) { return isEntityAt(e, position, defName); });
		return it != cellIt->second.end() ? &*it : nullptr;
	}

	bool SpatialIndex::remove(glm::vec2 position, const std::string& defName) {
		const PlacedEntity* found = find(position, defName);
		if (found == nullptr) {
			return false;
		}
		const auto cellIt	= m_cells.find(cellOf(position));
		auto&	   entities = cellIt->second;
		entities.erase(entities.begin() + (found - entities.data()));
		--m_entityCount;
		m_version.value = nextVersion();

		if (entities.empty()) {
			m_cells.erase(cellIt);
		}
		return true;
	}

	bool SpatialIndex::contains(glm::vec2 position, const std::string& defName) const {
		return find(position, defName) != nullptr;
	}

	void SpatialIndex::clear() {
		m_cells.clear();
		m_entityCount = 0;
		m_version.value = nextVersion();
		m_lowest = {1.0F, 1.0F};
		m_highest = {0.0F, 0.0F};
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryRadius(world::WorldPoint center, float radius) const {
		std::vector<const PlacedEntity*> result;
		const float						 radiusSq = radius * radius;
		eachInBox(center + glm::vec2{-radius, -radius}, glm::dvec2{2.0 * radius}, [&](const PlacedEntity& entity) {
			const glm::vec2 diff = world::offset(center, entity.point());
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
			const glm::vec2 diff = world::offset(center, entity.point());
			found				 = diff.x * diff.x + diff.y * diff.y <= radiusSq;
			return !found;
		});
		return found;
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryBox(world::WorldPoint low, glm::vec2 size) const {
		std::vector<const PlacedEntity*> result;
		eachInBox(low, glm::dvec2{size}, [&](const PlacedEntity& entity) {
			const glm::vec2 at = world::offset(low, entity.point());
			if (at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	namespace {
		[[nodiscard]] bool within(const PlacedEntity& entity, glm::vec2 center, float radiusSq) {
			const glm::vec2 diff = entity.position - center;
			return diff.x * diff.x + diff.y * diff.y <= radiusSq;
		}
	} // namespace

	std::vector<const PlacedEntity*> SpatialIndex::queryRadius(glm::vec2 center, float radius) const {
		std::vector<const PlacedEntity*> result;
		const float						 radiusSq = radius * radius;
		eachInRect(center - radius, center + radius, [&](const PlacedEntity& entity) {
			if (within(entity, center, radiusSq)) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryRadius(glm::vec2 center, float radius, const std::string& defName) const {
		std::vector<const PlacedEntity*> result;
		const float						 radiusSq = radius * radius;
		eachInRect(center - radius, center + radius, [&](const PlacedEntity& entity) {
			if (entity.defName == defName && within(entity, center, radiusSq)) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	std::vector<const PlacedEntity*> SpatialIndex::queryRadiusGroup(
		glm::vec2 center, float radius, const std::unordered_set<std::string>& defNames) const {
		std::vector<const PlacedEntity*> result;
		const float						 radiusSq = radius * radius;
		eachInRect(center - radius, center + radius, [&](const PlacedEntity& entity) {
			if (defNames.contains(entity.defName) && within(entity, center, radiusSq)) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

	bool SpatialIndex::hasNearby(glm::vec2 center, float radius, const std::string& defName) const {
		const float radiusSq = radius * radius;
		bool		found = false;
		eachInRect(center - radius, center + radius, [&](const PlacedEntity& entity) {
			found = entity.defName == defName && within(entity, center, radiusSq);
			return !found;
		});
		return found;
	}

	bool SpatialIndex::hasNearbyGroup(glm::vec2 center, float radius, const std::unordered_set<std::string>& defNames) const {
		const float radiusSq = radius * radius;
		bool		found = false;
		eachInRect(center - radius, center + radius, [&](const PlacedEntity& entity) {
			found = defNames.contains(entity.defName) && within(entity, center, radiusSq);
			return !found;
		});
		return found;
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

	std::vector<const PlacedEntity*> SpatialIndex::queryRect(float minX, float minY, float maxX, float maxY) const {
		std::vector<const PlacedEntity*> result;
		eachInRect({minX, minY}, {maxX, maxY}, [&](const PlacedEntity& entity) {
			if (entity.position.x >= minX && entity.position.x <= maxX && entity.position.y >= minY && entity.position.y <= maxY) {
				result.push_back(&entity);
			}
			return true;
		});
		return result;
	}

} // namespace assets
