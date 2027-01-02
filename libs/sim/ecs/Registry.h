#pragma once

#include "ComponentPool.h"
#include "EntityID.h"
#include "TypeNumber.h"

#include <cedar/utils/Log.h>

#include <cassert>
#include <memory>
#include <queue>
#include <typeinfo>
#include <vector>

namespace ecs {

/// Manages entity lifecycle and component storage.
/// Provides O(1) entity creation/destruction and component operations.
class Registry {
public:
    Registry() = default;
    ~Registry() = default;

    // Non-copyable, movable
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;
    Registry(Registry&&) = default;
    Registry& operator=(Registry&&) = default;

    /// Create a new entity, reusing IDs when possible
    [[nodiscard]] EntityID createEntity() {
        EntityID entity = kInvalidEntity;

        if (!freeList.empty()) {
            // Reuse a recycled index with incremented generation
            uint32_t index = freeList.front();
            freeList.pop();
            uint32_t generation = generations[index];
            entity = makeEntityID(index, generation);
        } else {
            // Allocate new index
            uint32_t index = static_cast<uint32_t>(generations.size());
            generations.push_back(1);  // Start at generation 1
            entity = makeEntityID(index, 1);
        }

        return entity;
    }

    /// Destroy an entity, marking it for ID recycling
    void destroyEntity(EntityID entity) {
        if (!isAlive(entity)) {
            return;
        }

        uint32_t index = getIndex(entity);

        // Remove all components
        for (const auto& pool : pools) {
            if (pool != nullptr) {
                pool->remove(entity);
            }
        }

        // Increment generation to invalidate existing handles
        generations[index]++;
        freeList.push(index);
    }

    /// Check if an entity is still alive
    [[nodiscard]] bool isAlive(EntityID entity) const {
        if (entity == kInvalidEntity) {
            return false;
        }
        uint32_t index = getIndex(entity);
        uint32_t generation = getGeneration(entity);
        return index < generations.size() && generations[index] == generation;
    }

    /// Add a component to a live entity. A destroyed id is a caller bug: it asserts, and in a
    /// release build the component is attached to nothing (never to the index's new occupant).
    template <typename T, typename... Args>
    T& addComponent(EntityID entity, Args&&... args) {
        ComponentPool<T>& pool = getOrCreatePool<T>();
        if (!isAlive(entity)) {
            assert(false && "addComponent on an entity that is not alive");
            LOG_ERROR(
                Engine,
                "addComponent<%s>: entity %llu is not alive; component not attached",
                typeid(T).name(),
                static_cast<unsigned long long>(entity)
            );
            return pool.refuse(std::forward<Args>(args)...);
        }
        return pool.add(entity, std::forward<Args>(args)...);
    }

    /// Get a component from an entity (returns nullptr if not found)
    template <typename T>
    [[nodiscard]] T* getComponent(EntityID entity) {
        auto* pool = getPool<T>();
        return pool ? pool->get(entity) : nullptr;
    }

    /// Get a component from an entity (const version)
    template <typename T>
    [[nodiscard]] const T* getComponent(EntityID entity) const {
        auto* pool = getPool<T>();
        return pool ? pool->get(entity) : nullptr;
    }

    /// Check if entity has a component
    template <typename T>
    [[nodiscard]] bool hasComponent(EntityID entity) const {
        auto* pool = getPool<T>();
        return pool && pool->has(entity);
    }

    /// Remove a component from an entity
    template <typename T>
    void removeComponent(EntityID entity) {
        if (auto* pool = getPool<T>()) {
            pool->remove(entity);
        }
    }

    /// Get the component pool for a type (returns nullptr if none exists)
    template <typename T>
    [[nodiscard]] ComponentPool<T>* getPool() {
        const std::size_t number = TypeNumber<IComponentPool>::of<T>();
        return number < pools.size() ? static_cast<ComponentPool<T>*>(pools[number].get()) : nullptr;
    }

    /// Get the component pool for a type (const version)
    template <typename T>
    [[nodiscard]] const ComponentPool<T>* getPool() const {
        const std::size_t number = TypeNumber<IComponentPool>::of<T>();
        return number < pools.size() ? static_cast<const ComponentPool<T>*>(pools[number].get()) : nullptr;
    }

private:
    template <typename T>
    ComponentPool<T>& getOrCreatePool() {
        const std::size_t number = TypeNumber<IComponentPool>::of<T>();
        if (number >= pools.size()) {
            pools.resize(number + 1);
        }
        if (pools[number] == nullptr) {
            pools[number] = std::make_unique<ComponentPool<T>>();
        }
        return *static_cast<ComponentPool<T>*>(pools[number].get());
    }

    std::vector<uint32_t> generations;  // Generation counter per entity index
    std::queue<uint32_t> freeList;      // Recycled entity indices

    std::vector<std::unique_ptr<IComponentPool>> pools;  // By TypeNumber; null for a type nobody has had
};

}  // namespace ecs
