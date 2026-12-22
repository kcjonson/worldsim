#pragma once

#include "ComponentPool.h"
#include "EntityID.h"
#include "Registry.h"

#include <tuple>
#include <type_traits>

namespace ecs {

/// View for iterating entities with specific components.
/// Iterates over the first component's pool and filters by the others.
template <typename... Components>
class View {
public:
    explicit View(Registry& registry) : registry(registry) {}

    /// Iterator for View. Each component's pool is looked up once, not at every entity: a pool, once made, lives as long
    /// as its registry. One that did not exist yet is asked for again until it does, so a component of a type first
    /// added during the walk is seen as it would be by a fresh lookup.
    class Iterator {
    public:
        Iterator(Registry& registry, size_t index, size_t size)
            : registry(registry), pools(registry.template getPool<Components>()...), currentIndex(index), poolSize(size) {
            // Skip to first valid entity
            skipInvalid();
        }

        auto operator*() {
            EntityID entity = pool<FirstComponent>()->getEntity(currentIndex);
            return std::tuple<EntityID, Components&...>{entity, *pool<Components>()->get(entity)...};
        }

        Iterator& operator++() {
            ++currentIndex;
            skipInvalid();
            return *this;
        }

        bool operator!=(const Iterator& other) const {
            return currentIndex != other.currentIndex;
        }

    private:
        using FirstComponent = std::tuple_element_t<0, std::tuple<Components...>>;

        template <typename T>
        ComponentPool<T>* pool() {
            ComponentPool<T>*& held = std::get<ComponentPool<T>*>(pools);
            if (held == nullptr) {
                held = registry.template getPool<T>();
            }
            return held;
        }

        void skipInvalid() {
            auto* smallestPool = pool<FirstComponent>();
            if (!smallestPool) {
                currentIndex = poolSize;
                return;
            }

            while (currentIndex < poolSize) {
                EntityID entity = smallestPool->getEntity(currentIndex);
                if (hasAllComponents(entity)) {
                    break;
                }
                ++currentIndex;
            }
        }

        bool hasAllComponents(EntityID entity) {
            return ((pool<Components>() != nullptr && pool<Components>()->has(entity)) && ...);
        }

        Registry& registry;
        std::tuple<ComponentPool<Components>*...> pools;
        size_t currentIndex;
        size_t poolSize;
    };

    [[nodiscard]] Iterator begin() {
        size_t size = getSmallestPoolSize();
        return Iterator(registry, 0, size);
    }

    [[nodiscard]] Iterator end() {
        size_t size = getSmallestPoolSize();
        return Iterator(registry, size, size);
    }

private:
    using FirstComponent = std::tuple_element_t<0, std::tuple<Components...>>;

    [[nodiscard]] size_t getSmallestPoolSize() const {
        // For simplicity, use first component's pool size
        // A more optimal implementation would find the actual smallest pool
        auto* pool = registry.template getPool<FirstComponent>();
        return pool ? pool->size() : 0;
    }

    Registry& registry;
};

}  // namespace ecs
