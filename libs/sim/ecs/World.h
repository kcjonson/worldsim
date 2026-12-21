#pragma once

#include "ChunkHolds.h"
#include "ISystem.h"
#include "Registry.h"
#include "View.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <functional>
#include <memory>
#include <typeindex>
#include <unordered_map>
#include <vector>

// Enable ECS system timing (set to 0 for release builds if profiling not needed)
#ifndef ECS_ENABLE_SYSTEM_TIMING
#define ECS_ENABLE_SYSTEM_TIMING 1
#endif

namespace ecs {

/// Timing information for a single system
struct SystemTiming {
    const char* name;
    float durationMs;
};

} // namespace ecs

namespace ecs {

/// Top-level ECS container owning the Registry and all Systems.
/// Provides entity management and system scheduling.
class World {
public:
    /// A ChunkHolder removed gives its chunks back, as destroying its entity does.
    World() {
        addRemovalObserver<ChunkHolder>([](World& world, EntityID entity) { world.chunkHolds().release(entity); });
    }
    ~World() = default;

    // Non-copyable, movable
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) = default;
    World& operator=(World&&) = default;

    // ─────────────────────────────────────────────────────────────────────────
    // Entity Management (delegated to Registry)
    // ─────────────────────────────────────────────────────────────────────────

    /// Create a new entity
    [[nodiscard]] EntityID createEntity() {
        return registry.createEntity();
    }

    /// Destroy an entity; each destroy observer hears of it first, and the chunks it held are given back.
    void destroyEntity(EntityID entity) {
        for (const auto& observer : destroyObservers) {
            observer(entity);
        }
        holdRegistry.release(entity);
        registry.destroyEntity(entity);
    }

    /// The things that hold chunks (setPosition moves their holds).
    [[nodiscard]] ChunkHolds& chunkHolds() { return holdRegistry; }
    [[nodiscard]] const ChunkHolds& chunkHolds() const { return holdRegistry; }

    /// Hear of every entity destroyed, just before it goes.
    void addDestroyObserver(std::function<void(EntityID)> observer) {
        destroyObservers.push_back(std::move(observer));
    }

    /// Check if entity is alive
    [[nodiscard]] bool isAlive(EntityID entity) const {
        return registry.isAlive(entity);
    }

    // ─────────────────────────────────────────────────────────────────────────
    // Component Management (delegated to Registry)
    // ─────────────────────────────────────────────────────────────────────────

    /// Add a component to an entity
    template <typename T, typename... Args>
    T& addComponent(EntityID entity, Args&&... args) {
        return registry.addComponent<T>(entity, std::forward<Args>(args)...);
    }

    /// Get a component from an entity
    template <typename T>
    [[nodiscard]] T* getComponent(EntityID entity) {
        return registry.getComponent<T>(entity);
    }

    /// Get a component from an entity (const)
    template <typename T>
    [[nodiscard]] const T* getComponent(EntityID entity) const {
        return registry.getComponent<T>(entity);
    }

    /// Check if entity has a component
    template <typename T>
    [[nodiscard]] bool hasComponent(EntityID entity) const {
        return registry.hasComponent<T>(entity);
    }

    /// Remove a component from an entity; each removal observer of T hears of it first, when the entity has one.
    template <typename T>
    void removeComponent(EntityID entity) {
        if (registry.hasComponent<T>(entity)) {
            if (const auto observers = removalObservers.find(std::type_index(typeid(T))); observers != removalObservers.end()) {
                for (const auto& observer : observers->second) {
                    observer(*this, entity);
                }
            }
        }
        registry.removeComponent<T>(entity);
    }

    /// Hear of every T removed from an entity, just before it goes; not of an entity destroyed with it.
    template <typename T>
    void addRemovalObserver(std::function<void(World&, EntityID)> observer) {
        removalObservers[std::type_index(typeid(T))].push_back(std::move(observer));
    }

    /// Moves whenever a T is added to, replaced on, or removed from any entity, a destroyed entity's included; a write
    /// through getComponent does not move it.
    template <typename T>
    [[nodiscard]] uint64_t revisionOf() const {
        const auto* pool = registry.getPool<T>();
        return pool != nullptr ? pool->revision() : 0;
    }

    // ─────────────────────────────────────────────────────────────────────────
    // View (Query) System
    // ─────────────────────────────────────────────────────────────────────────

    /// Create a view to iterate entities with specific components
    template <typename... Components>
    [[nodiscard]] View<Components...> view() {
        return View<Components...>(registry);
    }

    /// How many entities hold a T.
    template <typename T>
    [[nodiscard]] std::size_t count() const {
        const auto* pool = registry.getPool<T>();
        return pool != nullptr ? pool->size() : 0U;
    }

    /// Visit each entity holding a T with it, read only and in pool order, until `visit` returns false. What a reader
    /// holding the world const (a condition's term) iterates with.
    template <typename T, typename Visit>
    void visitEach(Visit&& visit) const {
        const auto* pool = registry.getPool<T>();
        for (size_t index = 0; pool != nullptr && index < pool->size(); ++index) {
            if (!visit(pool->getEntity(index), pool->getComponent(index))) {
                return;
            }
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // System Management
    // ─────────────────────────────────────────────────────────────────────────

    /// Register a system with the world
    template <typename T, typename... Args>
    T& registerSystem(Args&&... args) {
        static_assert(std::is_base_of_v<ISystem, T>, "T must derive from ISystem");

        auto system = std::make_unique<T>(std::forward<Args>(args)...);
        system->setWorld(this);
        T& ref = *system;

        auto typeIndex = std::type_index(typeid(T));
        systemMap[typeIndex] = system.get();
        systems.push_back(std::move(system));
        sorted = false;

        return ref;
    }

    /// Get a registered system by type
    template <typename T>
    [[nodiscard]] T& getSystem() {
        auto it = systemMap.find(std::type_index(typeid(T)));
        assert(it != systemMap.end() && "System not registered");
        return *static_cast<T*>(it->second);
    }

    /// Get a registered system by type (const)
    template <typename T>
    [[nodiscard]] const T& getSystem() const {
        auto it = systemMap.find(std::type_index(typeid(T)));
        assert(it != systemMap.end() && "System not registered");
        return *static_cast<const T*>(it->second);
    }

    /// Get a registered system by type, or nullptr if it isn't registered.
    /// For optional collaborators: a system can consult another (e.g. the game-speed
    /// scale from TimeSystem) while still running in unit tests or tools that don't
    /// register that collaborator.
    template <typename T>
    [[nodiscard]] T* tryGetSystem() {
        auto it = systemMap.find(std::type_index(typeid(T)));
        return it == systemMap.end() ? nullptr : static_cast<T*>(it->second);
    }

    template <typename T>
    [[nodiscard]] const T* tryGetSystem() const {
        auto it = systemMap.find(std::type_index(typeid(T)));
        return it == systemMap.end() ? nullptr : static_cast<const T*>(it->second);
    }

    /// Update all systems in priority order
    void update(float deltaTime) {
        sortSystemsIfNeeded();

#if ECS_ENABLE_SYSTEM_TIMING
        systemTimings.clear();
        // Note: capacity is retained from previous frames, no allocation after first frame

        for (auto& system : systems) {
            auto start = std::chrono::high_resolution_clock::now();
            system->update(deltaTime);
            auto end = std::chrono::high_resolution_clock::now();

            auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
            systemTimings.push_back({
                system->name(),
                duration.count() / 1000.0F
            });
        }
#else
        for (auto& system : systems) {
            system->update(deltaTime);
        }
#endif
        for (auto& system : systems) {
            system->endTick();
        }
        // Debug only: a holder whose chunks don't match its position was moved by a write that skipped setPosition.
        assert(holdRegistry.strayHolders(*this).empty() && "a chunk holder moved without setPosition");
    }

    /// Get timing information from last update (for profiling)
    [[nodiscard]] const std::vector<SystemTiming>& getSystemTimings() const {
        return systemTimings;
    }

    // ─────────────────────────────────────────────────────────────────────────
    // Registry Access
    // ─────────────────────────────────────────────────────────────────────────

    /// Get direct access to the registry
    [[nodiscard]] Registry& getRegistry() {
        return registry;
    }

    /// Get direct access to the registry (const)
    [[nodiscard]] const Registry& getRegistry() const {
        return registry;
    }

private:
    void sortSystemsIfNeeded() {
        if (sorted) {
            return;
        }

        std::sort(systems.begin(), systems.end(),
                  [](const std::unique_ptr<ISystem>& a, const std::unique_ptr<ISystem>& b) {
                      return a->priority() < b->priority();
                  });

        sorted = true;
    }

    Registry registry;
    ChunkHolds holdRegistry;
    std::vector<std::function<void(EntityID)>> destroyObservers;
    std::unordered_map<std::type_index, std::vector<std::function<void(World&, EntityID)>>> removalObservers;
    std::vector<std::unique_ptr<ISystem>> systems;
    std::unordered_map<std::type_index, ISystem*> systemMap;
    std::vector<SystemTiming> systemTimings;
    bool sorted = false;
};

}  // namespace ecs
