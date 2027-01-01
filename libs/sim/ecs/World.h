#pragma once

#include "ChunkHolding.h"
#include "ChunkHolds.h"
#include "EntityDraws.h"
#include "ISystem.h"
#include "LiveAnimals.h"
#include "Registry.h"
#include "SystemCosts.h"
#include "View.h"
#include "components/WildAnimal.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <functional>
#include <type_traits>
#include <memory>
#include <vector>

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
    World() = default;
    /// `sessionSeed` is what every random draw of the simulation starts from (drawsFor).
    explicit World(uint64_t sessionSeed) : seed(sessionSeed) {}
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
        forgetLiveAnimal(entity);
        registry.destroyEntity(entity);
    }

    /// The wild animals simulated now, by their keys.
    [[nodiscard]] const LiveAnimals& liveAnimals() const { return animalsByKey; }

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

    /// Add a component to an entity. A WildAnimal is filed by its key, checked when the type is compiled as removeComponent's is.
    template <typename T, typename... Args>
    T& addComponent(EntityID entity, Args&&... args) {
        if constexpr (std::is_same_v<T, WildAnimal>) {
            forgetLiveAnimal(entity);
            WildAnimal& animal = registry.addComponent<WildAnimal>(entity, std::forward<Args>(args)...);
            if (registry.isAlive(entity)) {
                animalsByKey.add(animal.key, entity);
            }
            return animal;
        } else {
            return registry.addComponent<T>(entity, std::forward<Args>(args)...);
        }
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

    /// Remove a component from an entity. Removing a ChunkHolder gives its chunks back and a WildAnimal takes the animal out of
    /// liveAnimals, as destroying the entity does; the check is made when the type is compiled, so removing any other
    /// component costs nothing more.
    template <typename T>
    void removeComponent(EntityID entity) {
        if constexpr (std::is_same_v<T, ChunkHolder>) {
            holdRegistry.release(entity);
        }
        if constexpr (std::is_same_v<T, WildAnimal>) {
            forgetLiveAnimal(entity);
        }
        registry.removeComponent<T>(entity);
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

    /// The pool of T, null before any entity has held one: a walk asking many entities for a T looks the pool up once.
    template <typename T>
    [[nodiscard]] const ComponentPool<T>* poolOf() const {
        return registry.getPool<T>();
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

        const std::size_t number = TypeNumber<ISystem>::of<T>();
        if (number >= systemsByType.size()) {
            systemsByType.resize(number + 1, nullptr);
        }
        systemsByType[number] = system.get();
        systems.push_back(std::move(system));
        sorted = false;

        return ref;
    }

    /// Get a registered system by type
    template <typename T>
    [[nodiscard]] T& getSystem() {
        T* system = tryGetSystem<T>();
        assert(system != nullptr && "System not registered");
        return *system;
    }

    /// Get a registered system by type (const)
    template <typename T>
    [[nodiscard]] const T& getSystem() const {
        const T* system = tryGetSystem<T>();
        assert(system != nullptr && "System not registered");
        return *system;
    }

    /// Get a registered system by type, or nullptr if it isn't registered.
    /// For optional collaborators: a system can consult another (e.g. the game-speed
    /// scale from TimeSystem) while still running in unit tests or tools that don't
    /// register that collaborator.
    template <typename T>
    [[nodiscard]] T* tryGetSystem() {
        const std::size_t number = TypeNumber<ISystem>::of<T>();
        return number < systemsByType.size() ? static_cast<T*>(systemsByType[number]) : nullptr;
    }

    template <typename T>
    [[nodiscard]] const T* tryGetSystem() const {
        const std::size_t number = TypeNumber<ISystem>::of<T>();
        return number < systemsByType.size() ? static_cast<const T*>(systemsByType[number]) : nullptr;
    }

    /// Update all systems in priority order
    void update(float deltaTime) {
        ++updates;
        sortSystemsIfNeeded();

#if ECS_ENABLE_SYSTEM_TIMING
        systemTimings.resize(systems.size());

        for (size_t index = 0; index < systems.size(); ++index) {
            SystemCost& cost = costs[index];
            runningCost = &cost;
            const auto start = std::chrono::steady_clock::now();
            systems[index]->update(deltaTime);
            const double milliseconds = millisecondsSince(start);
            runningCost = nullptr;

            ++cost.updates;
            cost.updateMilliseconds += milliseconds;
            cost.longestUpdateMilliseconds = std::max(cost.longestUpdateMilliseconds, milliseconds);
            systemTimings[index].name = cost.name;
            systemTimings[index].durationMs += static_cast<float>(milliseconds);
        }
        for (size_t index = 0; index < systems.size(); ++index) {
            const auto start = std::chrono::steady_clock::now();
            systems[index]->endTick();
            costs[index].endTickMilliseconds += millisecondsSince(start);
        }
#else
        for (auto& system : systems) {
            system->update(deltaTime);
        }
        for (auto& system : systems) {
            system->endTick();
        }
#endif
        // Debug only: a holder whose chunks don't match its position was moved by a write that skipped setPosition.
        assert(holdRegistry.strayHolders(*this).empty() && "a chunk holder moved without setPosition, or its ChunkHolder was written without setChunkHolder");
    }

    /// Counts an update and runs only `system` in it: how a benchmark steps the one system it times, whose draws are then
    /// new ones each time, as in the game.
    void updateOnly(ISystem& system, float deltaTime) {
        ++updates;
        system.update(deltaTime);
    }

    [[nodiscard]] uint64_t sessionSeed() const { return seed; }

    /// The number of the update running, or of the last one between two; 0 before the first.
    [[nodiscard]] uint64_t updateNumber() const { return updates; }

    /// The generator for `entity`'s draws for `purpose` in this update. Asked again with all the same it gives the same draws,
    /// so whoever can ask twice in one update gives each its own `index`.
    [[nodiscard]] foundation::Pcg32 drawsFor(EntityID entity, DrawPurpose purpose, uint64_t index = 0) const {
        return entityDraws(seed, entity, updates, purpose, index);
    }

    /// What each system has taken since clearSystemTimings, in the order they run.
    [[nodiscard]] const std::vector<SystemTiming>& getSystemTimings() const {
        return systemTimings;
    }
    void clearSystemTimings() { systemTimings.clear(); }

    /// What each system has cost since resetSystemCosts, in the order they run.
    [[nodiscard]] const std::vector<SystemCost>& systemCosts() const { return costs; }

    void resetSystemCosts() {
        for (SystemCost& cost : costs) {
            cost = SystemCost{.name = cost.name};
        }
    }

    /// Whether the systems that loop over movers time each one: two clock readings a mover in each such system, so
    /// it is off until somebody measures.
    void timeMovers(bool on) { moversTimed = on; }
    [[nodiscard]] bool timesMovers() const { return moversTimed; }

    /// Times `mover`'s turn in the running system's loop, until the end of the scope that holds it.
    [[nodiscard]] MoverTimer moverTimer(EntityID mover) {
        if (!moversTimed || runningCost == nullptr) {
            return MoverTimer(nullptr);
        }
        return MoverTimer(&runningCost->of(hasComponent<WildAnimal>(mover) ? MoverKind::Animal : MoverKind::Colonist));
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
    void forgetLiveAnimal(EntityID entity) {
        if (const auto* animal = registry.getComponent<WildAnimal>(entity)) {
            animalsByKey.remove(animal->key, entity);
        }
    }

    void sortSystemsIfNeeded() {
        if (sorted) {
            return;
        }

        // Those of one priority run in the order they were registered.
        std::stable_sort(systems.begin(), systems.end(),
                         [](const std::unique_ptr<ISystem>& a, const std::unique_ptr<ISystem>& b) {
                             return a->priority() < b->priority();
                         });

        costs.clear();
        for (const auto& system : systems) {
            costs.push_back({.name = system->name()});
        }
        sorted = true;
    }

    uint64_t seed = 0;
    uint64_t updates = 0;
    Registry registry;
    ChunkHolds holdRegistry;
    LiveAnimals animalsByKey;
    std::vector<std::function<void(EntityID)>> destroyObservers;
    std::vector<std::unique_ptr<ISystem>> systems;
    std::vector<ISystem*> systemsByType; // By TypeNumber; null for one not registered
    std::vector<SystemTiming> systemTimings;
    std::vector<SystemCost> costs;
    SystemCost* runningCost = nullptr;
    bool moversTimed = false;
    bool sorted = false;
};

}  // namespace ecs
