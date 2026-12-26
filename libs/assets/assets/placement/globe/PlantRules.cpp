#include "PlantRules.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/PlacementExecutor.h"

#include <cedar/utils/Log.h>

#include <algorithm>

namespace assets::globe {

	namespace {

		std::vector<std::string> targetsOf(const AssetRegistry& registry, const AssetDefinition& def, const EntityRef& target) {
			switch (target.type) {
				case EntityRef::Type::Group:
					return registry.getGroupMembers(target.value);
				case EntityRef::Type::Same:
					return {def.defName};
				case EntityRef::Type::DefName:
				default:
					return {target.value};
			}
		}

		float factorOf(const PlacementRelationship& relationship) {
			switch (relationship.kind) {
				case RelationshipKind::Affinity:
					return relationship.strength;
				case RelationshipKind::Avoids:
					return relationship.penalty;
				case RelationshipKind::Requires:
				default:
					return 1.0F;
			}
		}

		void addGrowths(PlantRule& rule) {
			for (std::size_t biome = 0; biome < rule.growths.size(); ++biome) {
				PlantRule::Growth& growth = rule.growths[biome];
				growth.placement = rule.def->placement.findBiome(world::biomeToString(static_cast<world::Biome>(biome)));
				if (growth.placement == nullptr) {
					continue;
				}
				const BiomePlacement& placement = *growth.placement;
				if (!placement.nearTileType.empty()) {
					const std::optional<world::Surface> surface = world::surfaceFromString(placement.nearTileType);
					if (!surface) {
						LOG_WARNING(
							Engine, "%s grows near '%s', which is no surface", rule.def->defName.c_str(), placement.nearTileType.c_str()
						);
						growth.placement = nullptr;
						continue;
					}
					growth.near = PlantRule::Near{
						.surface = *surface, .meters = kRoundOfSquare * std::max(static_cast<double>(placement.nearDistance), 1.0)
					};
				}
				rule.mostChance = std::max(rule.mostChance, static_cast<double>(placement.spawnChance));
				if (placement.distribution == Distribution::Clumped) {
					rule.clumpReach = std::max(rule.clumpReach, kRoundOfSquare * static_cast<double>(placement.clumping.clumpRadiusMax));
				}
				if (placement.distribution == Distribution::Spaced) {
					rule.ownReach = std::max(rule.ownReach, static_cast<double>(placement.spacing.minDistance));
				}
			}
		}

	} // namespace

	std::vector<PlantRule> plantRules(const AssetRegistry& registry, std::span<const std::string> spawnOrder) {
		std::vector<PlantRule> rules;
		for (const std::string& defName : spawnOrder) {
			PlantRule& rule = rules.emplace_back();
			rule.def = registry.getDefinition(defName);
			if (rule.def == nullptr) { // keeps its number, and grows nowhere
				continue;
			}
			rule.nameKey = draws::nameKey(defName);
			addGrowths(rule);

			const auto own = static_cast<std::uint32_t>(rules.size() - 1);
			for (const PlacementRelationship& relationship : rule.def->placement.relationships) {
				PlantRule::Relation relation{
					.kind = relationship.kind,
					.meters = static_cast<double>(relationship.distance),
					.factor = factorOf(relationship),
					.kinds = {}
				};
				for (const std::string& target : targetsOf(registry, *rule.def, relationship.target)) {
					const auto kind = static_cast<std::uint32_t>(std::ranges::find(spawnOrder, target) - spawnOrder.begin());
					if (kind <= own) {
						relation.kinds.push_back(kind);
					}
					if (kind == own) {
						rule.ownReach = std::max(rule.ownReach, relation.meters);
					}
				}
				std::ranges::sort(relation.kinds);
				if (relation.kind != RelationshipKind::Requires && relation.kinds.empty()) {
					continue;
				}
				if (relation.kind == RelationshipKind::Affinity && relation.factor > 1.0F) {
					rule.mostBoost *= relation.factor;
				}
				rule.choosesMembers = rule.choosesMembers || relation.kind == RelationshipKind::Requires || relation.factor <= 0.0F;
				rule.relations.push_back(std::move(relation));
			}
			rule.mostChance *= static_cast<double>(rule.mostBoost);
		}
		return rules;
	}

} // namespace assets::globe
