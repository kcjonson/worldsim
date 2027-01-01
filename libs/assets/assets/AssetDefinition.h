#pragma once

// Asset Definition Types
// Data structures for asset definitions parsed from XML.
// Designed for C++ generators now with Lua drop-in compatibility later.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "GroundTint.h"
#include "GroundTransition.h"
#include "Quality.h"
#include "placement/PlacementTypes.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace world {
	enum class Surface : uint8_t;
}

namespace assets {

	// ─────────────────────────────────────────────────────────────────────────
	// Entity Capability System
	// Capabilities define what actions can be performed on/with an entity.
	// Used by AI to find entities that fulfill needs.
	// ─────────────────────────────────────────────────────────────────────────

	/// Capability type - what kind of interaction an entity supports
	enum class CapabilityType {
		Edible,		 // Entity can be eaten to restore hunger
		Drinkable,	 // Entity can be drunk from to restore thirst
		Sleepable,	 // Entity can be slept on to restore energy
		Toilet,		 // Entity can be used to relieve bladder
		Waste,		 // Entity is waste (bio pile) - used for clustering toilet locations
		Carryable,	 // Entity can be picked up directly (ground items like stones)
		Harvestable, // Entity can be harvested for items (bushes, plants)
		Craftable,	 // Entity is a crafting station where items can be made
		Storage,	 // Entity is a storage container that holds items
		Washable,	 // Entity can be washed at to restore hygiene
		Sittable,	 // Entity can be sat on (a chair, a stool)
		Huntable	 // A creature that can be hunted for what it leaves (a deer)
	};

	/// Each capability's element name under an asset definition's <capabilities>, by CapabilityType.
	inline constexpr std::array<const char*, 12> kCapabilityNames = {
		"edible",
		"drinkable",
		"sleepable",
		"toilet",
		"waste",
		"carryable",
		"harvestable",
		"craftable",
		"storage",
		"washable",
		"sittable",
		"huntable"
	};
	static_assert(kCapabilityNames.size() == static_cast<std::size_t>(CapabilityType::Huntable) + 1, "a name for every CapabilityType");

	[[nodiscard]] constexpr const char* capabilityName(CapabilityType type) {
		return kCapabilityNames[static_cast<std::size_t>(type)];
	}

	/// The capability an element name names; none for a name that is no capability.
	[[nodiscard]] inline std::optional<CapabilityType> capabilityFromName(std::string_view name) {
		const auto found = std::ranges::find(kCapabilityNames, name, [](const char* capability) { return std::string_view(capability); });
		if (found == kCapabilityNames.end()) {
			return std::nullopt;
		}
		return static_cast<CapabilityType>(found - kCapabilityNames.begin());
	}

	// ─────────────────────────────────────────────────────────────────────────
	// Item Category System
	// Categories define what TYPE of thing an entity is (for storage matching
	// and UI grouping). Different from capabilities which define ACTIONS.
	// ─────────────────────────────────────────────────────────────────────────

	/// Item category - what type of thing this is
	enum class ItemCategory : uint8_t {
		None = 0,
		RawMaterial, // Sticks, stones, plant fiber
		Food,		 // Berries, meals
		Tool,		 // Axes, hammers, weapons
		Furniture,	 // Storage containers, crafting stations
		Clothing,	 // Garments
		Waste,		 // Bio Piles
		Count
	};

	/// Each item category's name in a definition's <category>, by ItemCategory after None, which has no name.
	inline constexpr std::array<const char*, 6> kItemCategoryNames = {"RawMaterial", "Food", "Tool", "Furniture", "Clothing", "Waste"};
	static_assert(kItemCategoryNames.size() == static_cast<std::size_t>(ItemCategory::Count) - 1, "a name for every ItemCategory but None");

	/// The category's name; "None" for the one that has none.
	[[nodiscard]] constexpr const char* itemCategoryName(ItemCategory category) {
		const std::size_t index = static_cast<std::size_t>(category);
		return index >= 1 && index <= kItemCategoryNames.size() ? kItemCategoryNames[index - 1] : "None";
	}

	/// Each item category's label as the player reads it, by ItemCategory after None.
	inline constexpr std::array<const char*, 6> kItemCategoryLabels = {"Raw Materials", "Food", "Tools", "Furniture", "Clothing", "Waste"};
	static_assert(kItemCategoryLabels.size() == kItemCategoryNames.size(), "a label for every ItemCategory but None");

	/// The category's label as the player reads it; "Items" for None.
	[[nodiscard]] constexpr const char* itemCategoryLabel(ItemCategory category) {
		const std::size_t index = static_cast<std::size_t>(category);
		return index >= 1 && index <= kItemCategoryLabels.size() ? kItemCategoryLabels[index - 1] : "Items";
	}

	/// The category a name names, as a definition writes it; none for a name that is no category.
	[[nodiscard]] inline std::optional<ItemCategory> itemCategoryFromName(std::string_view name) {
		const auto found = std::ranges::find(kItemCategoryNames, name, [](const char* category) { return std::string_view(category); });
		if (found == kItemCategoryNames.end()) {
			return std::nullopt;
		}
		return static_cast<ItemCategory>(found - kItemCategoryNames.begin() + 1);
	}

	/// Every category's name in one line, "RawMaterial, Food, ...", for a message about a wrong one.
	[[nodiscard]] inline std::string itemCategoryNameList() {
		std::string list;
		for (const char* name : kItemCategoryNames) {
			list += list.empty() ? "" : ", ";
			list += name;
		}
		return list;
	}

	/// Edible capability - entity can be eaten
	struct EdibleCapability {
		float nutrition = 0.3F;			 // How much hunger is restored (0-1 scale per eat action)
		float quality = kQualityDefault; // 0 to 100 (Quality.h)
		bool  spoilable = false;		 // Does it decay over time?
	};

	/// Drinkable capability - entity can be drunk from
	struct DrinkableCapability {
		float quality = kQualityDefault; // 0 to 100 (Quality.h); affects health (dirty water = illness risk)
	};

	/// Sleepable capability - entity can be slept on
	struct SleepableCapability {
		float quality = kQualityDefault; // 0 to 100 (Quality.h)
		float recoveryMultiplier = 1.0F; // Energy recovery rate (0.5 = slow, 1.0 = normal, 1.2 = good)
	};

	/// Toilet capability - entity can be used to relieve bladder
	struct ToiletCapability {
		bool hygieneBonus = false; // Does using this improve hygiene?
	};

	/// Waste capability - entity is waste (bio pile) for clustering toilet locations
	struct WasteCapability {
		// No properties yet - just a marker capability
	};

	/// Carryable capability - entity can be picked up directly into inventory
	/// The entity itself goes into inventory (unified entity/item model)
	struct CarryableCapability {
		uint32_t quantity = 1; // How many to add when picked up
	};

	/// Harvestable capability - entity yields items when harvested
	/// Used for plants, bushes, trees that produce resources
	struct HarvestableCapability {
		std::string yieldDefName;		 // Item definition name to yield (e.g., "Stick", "Berry")
		uint32_t	amountMin = 1;		 // Minimum items yielded per harvest
		uint32_t	amountMax = 3;		 // Maximum items yielded per harvest
		float		durability = 40.0F;	 // Work units to harvest through; chop time = durability / skill-scaled work rate (~10 units/s untrained, so 40 ~= 4s)
		bool		destructive = true;	 // If true, entity is removed after harvest
		float		regrowthTime = 0.0F; // Seconds until harvestable again (0 = never, only if not destructive)
		uint32_t	totalResourceMin = 0; // Min initial resource pool, in yield units (0 = single harvest)
		uint32_t	totalResourceMax = 0; // Max initial resource pool, in yield units (0 = single harvest)
		std::string requiredToolType;	 // Tool type a colonist must hold to harvest (empty = none, e.g. "Axe")
		std::string orderKind;			 // The kind of mark that takes it (assets/config/orders/marks.xml: chop, harvest, mine, dig); required
		std::string becomes;			 // What stands there once it is harvested (empty = nothing); its own def is that thing's site
	};

	/// Craftable capability - entity is a crafting station
	/// Used for workbenches, crafting areas, and other production stations
	struct CraftableCapability {
		// For now, this is just a marker capability
		// Future: could include speed modifiers, quality bonuses, etc.
	};

	/// Storage capability - entity is a storage container
	/// Used for shelves, bags, stockpiles, and anything else that holds items
	struct StorageCapability {
		std::vector<ItemCategory> acceptedCategories; // As the definition lists them; none listed means every category
		uint32_t				  maxCapacity = 50;	  // Number of stack slots (each holds one stack)

		/// The categories the container holds: the ones its definition lists and Waste, or every category when it lists none.
		/// A container's rules start from these, without Waste.
		[[nodiscard]] std::vector<ItemCategory> categories() const {
			if (!acceptedCategories.empty()) {
				std::vector<ItemCategory> held = acceptedCategories;
				if (std::ranges::find(held, ItemCategory::Waste) == held.end()) {
					held.push_back(ItemCategory::Waste);
				}
				return held;
			}
			std::vector<ItemCategory> every;
			for (std::size_t index = 1; index < static_cast<std::size_t>(ItemCategory::Count); ++index) {
				every.push_back(static_cast<ItemCategory>(index));
			}
			return every;
		}

		/// Whether `category` is one of categories(). A rule on the container names only a category it holds.
		[[nodiscard]] bool holds(ItemCategory category) const {
			if (acceptedCategories.empty()) {
				return category != ItemCategory::None && category != ItemCategory::Count;
			}
			return category == ItemCategory::Waste || std::ranges::find(acceptedCategories, category) != acceptedCategories.end();
		}
	};

	/// Washable capability - a colonist washes at the entity to restore hygiene (a shore, a bath)
	struct WashableCapability {};

	/// Sittable capability - a creature sits on the entity (a chair, a stool)
	struct SittableCapability {
		float comfort = kQualityDefault; // 0 to 100 (Quality.h)
	};

	/// Huntable capability - a creature a hunt kills, leaving what it yields where it fell
	struct HuntableCapability {
		std::string yieldDefName;		// Item definition the hunt leaves (e.g. "Carcass"); required
		float		durability = 40.0F; // Work units to hunt through, at the Hunting skill's rate, as a harvestable's cut is
	};

	// ─────────────────────────────────────────────────────────────────────────
	// Item Properties (for entities that can exist in inventory)
	// Unified model: entities can be "in world" or "in inventory"
	// ─────────────────────────────────────────────────────────────────────────

	/// Item properties for entities that can be carried/stored in inventory
	/// If an entity has ItemProperties, it can exist in inventory.
	struct ItemProperties {
		struct Color {
			std::string	 name; ///< what a player calls it
			cedar::Color value;
		};
		struct EffectFactor {
			std::string name; ///< a garment effect's (GarmentEffectDef)
			float		factor = 1.0F;
		};

		uint32_t stackSize = 1;	   // Max stack size in inventory
		float	 massKg = 1.0F;	   // Mass of one unit, kilograms (drives carry-weight limits)

		/// The colour of what is made from it (a cloth's garments); unset for an item that gives none.
		std::optional<Color> color;

		/// How many times as much of each effect a garment made from it has. One it doesn't name is unchanged.
		std::vector<EffectFactor> effectFactors;

		/// Edible properties (if item can be eaten from inventory)
		std::optional<EdibleCapability> edible;

		/// Check if this item is edible
		[[nodiscard]] bool isEdible() const { return edible.has_value(); }

		/// Get nutrition value (0 if not edible)
		[[nodiscard]] float getNutrition() const {
			return edible.has_value() ? edible->nutrition : 0.0F;
		}
	};

	/// Container for all capabilities an entity may have
	struct EntityCapabilities {
		std::optional<EdibleCapability>		 edible;
		std::optional<DrinkableCapability>	 drinkable;
		std::optional<SleepableCapability>	 sleepable;
		std::optional<ToiletCapability>		 toilet;
		std::optional<WasteCapability>		 waste;
		std::optional<CarryableCapability>	 carryable;
		std::optional<HarvestableCapability> harvestable;
		std::optional<CraftableCapability>	 craftable;
		std::optional<StorageCapability>	 storage;
		std::optional<WashableCapability>	 washable;
		std::optional<SittableCapability>	 sittable;
		std::optional<HuntableCapability>	 huntable;

		/// Whether the entity is a storage container that holds items of `category`: the test every storage rule
		/// passes before it is offered or set.
		[[nodiscard]] bool storageHolds(ItemCategory category) const { return storage.has_value() && storage->holds(category); }

		/// How well a creature sleeps on it, 0 to 1 as facts weigh: the sleepable quality over 100; 0 when it is
		/// not sleepable.
		[[nodiscard]] float sleepQuality() const { return sleepable.has_value() ? sleepable->quality / kQualityHighest : 0.0F; }

		/// How comfortable it is to sit on, 0 to 1 as facts weigh: the sittable comfort over 100; 0 when it is not
		/// sittable.
		[[nodiscard]] float sitComfort() const { return sittable.has_value() ? sittable->comfort / kQualityHighest : 0.0F; }

		/// Check if entity has any capabilities
		[[nodiscard]] bool hasAny() const {
			return edible.has_value() || drinkable.has_value() || sleepable.has_value() || toilet.has_value() || waste.has_value() ||
				   carryable.has_value() || harvestable.has_value() || craftable.has_value() || storage.has_value() ||
				   washable.has_value() || sittable.has_value() || huntable.has_value();
		}

		/// Check if entity has a specific capability type
		[[nodiscard]] bool has(CapabilityType type) const {
			switch (type) {
				case CapabilityType::Edible:
					return edible.has_value();
				case CapabilityType::Drinkable:
					return drinkable.has_value();
				case CapabilityType::Sleepable:
					return sleepable.has_value();
				case CapabilityType::Toilet:
					return toilet.has_value();
				case CapabilityType::Waste:
					return waste.has_value();
				case CapabilityType::Carryable:
					return carryable.has_value();
				case CapabilityType::Harvestable:
					return harvestable.has_value();
				case CapabilityType::Craftable:
					return craftable.has_value();
				case CapabilityType::Storage:
					return storage.has_value();
				case CapabilityType::Washable:
					return washable.has_value();
				case CapabilityType::Sittable:
					return sittable.has_value();
				case CapabilityType::Huntable:
					return huntable.has_value();
			}
			return false;
		}

		/// The quality of `type` when it is a capability this entity has that carries one (edible, drinkable,
		/// sleepable); nothing otherwise.
		[[nodiscard]] std::optional<float> qualityOf(CapabilityType type) const {
			switch (type) {
				case CapabilityType::Edible:
					return edible.has_value() ? std::optional(edible->quality) : std::nullopt;
				case CapabilityType::Drinkable:
					return drinkable.has_value() ? std::optional(drinkable->quality) : std::nullopt;
				case CapabilityType::Sleepable:
					return sleepable.has_value() ? std::optional(sleepable->quality) : std::nullopt;
				default:
					return std::nullopt;
			}
		}

		/// Whether `type` is a capability that carries a quality.
		[[nodiscard]] static constexpr bool hasQuality(CapabilityType type) {
			return type == CapabilityType::Edible || type == CapabilityType::Drinkable || type == CapabilityType::Sleepable;
		}
	};

	/// Asset type - how the shape is defined
	enum class AssetType {
		Simple,		// Pre-made SVG file
		Procedural, // Generated by C++ or Lua code
		Parts,		// A placed item built of upright parts (PartsAsset.h)
		Figure,		// A creature drawn from a skeleton (figure/FigureDef.h)
		Garment		// One wearable thing, drawn on a figure (figure/FigureDef.h)
	};

	/// An <assetType>'s text as the loader reads it: "simple" (or "Simple") is Simple, "parts" (or
	/// "Parts") is Parts, "figure" is Figure, "garment" is Garment; anything else, a missing element
	/// included, is Procedural.
	[[nodiscard]] inline AssetType parseAssetType(const std::string& text) {
		if (text == "simple" || text == "Simple") {
			return AssetType::Simple;
		}
		if (text == "figure") {
			return AssetType::Figure;
		}
		if (text == "garment") {
			return AssetType::Garment;
		}
		return text == "parts" || text == "Parts" ? AssetType::Parts : AssetType::Procedural;
	}

	struct PartsAsset;
	struct FigureDef;
	struct GarmentDef;

	/// Distribution pattern for asset placement
	enum class Distribution {
		Uniform, // Random placement, no clustering
		Clumped, // Groups together in patches
		Spaced	 // Maintains minimum distance between instances
	};

	/// Asset complexity - within a WorldObject, picks the tessellation/anim strategy.
	/// Groundcover always uses the dense instanced path regardless of this.
	enum class AssetComplexity {
		Simple, // Static tessellated geometry, baked
		Complex // Tier 2/3 CPU Bezier deformation (large close-up trees; deferred)
	};

	/// Animation type - how animation is applied
	enum class AnimationType {
		None,		 // No animation
		Parametric,	 // Simple sin-based wind sway (vertex shader)
		BezierDeform // Full Bezier curve deformation (CPU, expensive)
	};

	/// Asset role - the render/placement role that drives the pipeline.
	/// Groundcover: dense, homogeneous, static GPU-instanced, hands off to the grass
	/// ground texture at distance, uniform vertex-shader wind, non-interactive (grass).
	/// WorldObject: everything else scattered in the world (trees, bushes, rocks,
	/// sticks, stones) - sparse, heterogeneous, individually placed and baked.
	/// Ground: the repeating tile art of one land surface, baked once at load into the ground
	/// texture array. Never placed in the world (it has no <biome> rules).
	enum class AssetRole {
		WorldObject, // General placed world asset (default)
		Groundcover, // Dense instanced ground cover (grass)
		Ground		 // Seamless ground tile variants for one land surface
	};

	/// How a ground tile may be rotated when the shader picks it. None for art with baked lighting.
	enum class GroundRotate {
		Free,	 // Any angle
		Quarter, // 0, 90, 180 or 270 degrees
		None,	 // Never rotated
		Mirror	 // Never rotated, flipped left to right or not; for art with an up (grass blades)
	};

	/// Ground-role settings, read from the AssetDef's top-level ground elements.
	struct GroundParams {
		std::optional<world::Surface> surface;	  // The land surface this tile set paints; unset until <surface> parses
		float						  periodMeters = 4.0F;	// Meters one variant covers
		uint32_t					  pixelsPerMeter = 64;	// Bake density; a 4 m variant at 64 is a 256 x 256 layer
		GroundRotate				  rotate = GroundRotate::Free;
		GroundMacro					  macro;
		float						  speedModifier = 1.0F;	// Every mover's walking speed multiplier on this surface (1 = no change)
		// Salts the bake's generator seeds: defs sharing a group get the same seed for each variant index,
		// so a family drawn by one generator lays its variants out alike. The def's name when unset.
		std::string					  seedGroup;
		// How this surface meets each lower one, by the lower surface's id (<transition>). Not part of the
		// bake's cache key: the bake never reads it.
		GroundTransitions			  transitions{};
	};

	/// Key-value parameter store for generator configuration.
	/// Supports string, float, and range values parsed from XML.
	class GeneratorParams {
	  public:
		GeneratorParams() = default;

		/// Get a string parameter
		std::string getString(const char* key, const std::string& defaultVal = "") const;

		/// Get a float parameter
		float getFloat(const char* key, float defaultVal = 0.0F) const;

		/// Get a float range parameter (min,max format in XML)
		void getFloatRange(const char* key, float& outMin, float& outMax, float defaultMin = 0.0F, float defaultMax = 1.0F) const;

		/// Get an integer parameter
		int32_t getInt(const char* key, int32_t defaultVal = 0) const;

		/// Set a string parameter
		void setString(const char* key, const std::string& value);

		/// Set a float parameter (stored as string for consistency)
		void setFloat(const char* key, float value);

		/// Check if a parameter exists
		bool has(const char* key) const;

		/// Every parameter as written, sorted by name: what a generator run reads, in a stable order.
		[[nodiscard]] std::vector<std::pair<std::string, std::string>> sorted() const;

	  private:
		std::unordered_map<std::string, std::string> params;
	};

	/// <cover> in a <usePose>: the cloth of the part a creature lies on, spread over it while it lies there by a Lua
	/// script (skeleton-figures.md, sections 4.12 and 5.16).
	struct UseCover {
		std::string			  scriptPath; ///< as written: relative to the item's folder, or @shared/ for the shared scripts
		std::filesystem::path script;	  ///< where that is on disk
		std::filesystem::path preludeDir; ///< the prelude that runs before it
		/// Every other attribute of <cover>, as written: the script's parameters.
		GeneratorParams params;
		/// The hull of that part's footprint as placed, measured from where the head lies, with the creature's front
		/// along +y: its own frame before its turn.
		std::vector<glm::vec2> outline;
	};

	/// <usePose>: how a creature running an action on a placed item is drawn (skeleton-figures.md, section 4.12).
	/// Lengths are metres in the item's frame, the frame its use areas are written in.
	struct UsePose {
		std::string motion;
		/// Where it is drawn: a lying clip's head, otherwise where it stands. Unset: where it walked to.
		std::optional<glm::vec2> point;
		/// Added to the item's turn for the creature's: 0 faces the item's front. Unset: it turns toward the item.
		std::optional<float> facingRadians;
		/// The top of the part it rests on (`on`); unset for the ground.
		std::optional<float> restTopMeters;
		/// The part its hands rest on (`hands`): its top and its footprint as placed.
		struct HandSurface {
			float				   topMeters = 0.0F;
			std::vector<glm::vec2> outline;
		};
		std::optional<HandSurface> hands;
		/// The cloth drawn over it while it lies there (<cover>); it needs `on`, a point, and a facing.
		std::optional<UseCover> cover;
	};

	// ─────────────────────────────────────────────────────────────────────────
	// Collision Shape
	// Optional per-asset physical footprint for navmesh and static collision.
	// Most flora (grass, bushes) leave this at None and don't block movement.
	// ─────────────────────────────────────────────────────────────────────────

	enum class CollisionShapeType { None, Rect, Polygon };

	struct CollisionShape {
		CollisionShapeType     type = CollisionShapeType::None;
		glm::vec2              offsetMeters{0.0F, 0.0F};     // Rect center (local meters)
		glm::vec2              halfExtentsMeters{0.0F, 0.0F};// Rect half width/height (local meters)
		std::vector<glm::vec2> pointsMeters;                 // Polygon vertices (local space, CCW)

		[[nodiscard]] bool blocks() const { return type != CollisionShapeType::None; }

		bool operator==(const CollisionShape&) const = default;

		// The 4 local corners (CCW), available to consumers that want the corner form.
		[[nodiscard]] std::array<glm::vec2, 4> rectCornersLocal() const {
			const glm::vec2 c  = offsetMeters;
			const float     hx = halfExtentsMeters.x;
			const float     hy = halfExtentsMeters.y;
			return {glm::vec2{c.x - hx, c.y - hy}, glm::vec2{c.x + hx, c.y - hy},
					glm::vec2{c.x + hx, c.y + hy}, glm::vec2{c.x - hx, c.y + hy}};
		}

		// How far the shape reaches from its pivot, in local meters: its farthest corner or point.
		[[nodiscard]] float reachMeters() const {
			float reachSquared = 0.0F;
			if (type == CollisionShapeType::Rect) {
				for (const glm::vec2& corner : rectCornersLocal()) {
					reachSquared = std::max(reachSquared, corner.x * corner.x + corner.y * corner.y);
				}
			} else if (type == CollisionShapeType::Polygon) {
				for (const glm::vec2& point : pointsMeters) {
					reachSquared = std::max(reachSquared, point.x * point.x + point.y * point.y);
				}
			}
			return std::sqrt(reachSquared);
		}
	};

	/// Animation parameters parsed from asset definition
	struct AnimationParams {
		bool		  enabled = false;
		AnimationType type = AnimationType::None;
		float		  windResponse = 0.3F;	   // How much wind affects this asset (0-1)
		float		  swayFrequencyMin = 0.5F; // Animation speed range
		float		  swayFrequencyMax = 1.0F;
	};

	/// Clumping parameters for Distribution::Clumped
	struct ClumpingParams {
		int32_t clumpSizeMin = 3;		// Number of instances per clump (min)
		int32_t clumpSizeMax = 12;		// Number of instances per clump (max)
		float	clumpRadiusMin = 0.5F;	// Radius in metres within which clump instances are distributed (min)
		float	clumpRadiusMax = 2.0F;	// Radius in metres within which clump instances are distributed (max)
		float	clumpSpacingMin = 3.0F; // Minimum distance in metres between centers of different clumps
		float	clumpSpacingMax = 8.0F; // Maximum distance in metres between centers of different clumps
	};

	/// Spacing parameters for Distribution::Spaced
	struct SpacingParams {
		float minDistance = 2.0F; // Minimum metres between instances
	};

	/// Per-biome placement configuration.
	/// Each biome can have different spawn behavior for the same asset.
	/// E.g., grass in grassland: dense/uniform; grass in forest: sparse/clumped.
	struct BiomePlacement {
		std::string	   biomeName;		   // "Grassland", "Forest", etc.
		float		   spawnChance = 0.3F; // Probability at each spawn point (0-1)
		Distribution   distribution = Distribution::Uniform;
		ClumpingParams clumping; // Only used if distribution == Clumped
		SpacingParams  spacing;	 // Only used if distribution == Spaced

		// Surface proximity - for rules like "near Water"
		std::string nearSurface;		 // a land surface or water, e.g. "Water" (empty = no restriction)
		float		nearDistance = 0.0F; // Max metres from nearSurface to spawn
	};

	/// The range a placed instance's scale is drawn from (<placement><scale min max/>).
	struct PlacementScale {
		float min = 0.8F;
		float max = 1.2F;
	};

	/// Placement parameters - where assets spawn in the world.
	/// Contains per-biome configuration for flexible spawn behavior.
	/// One of the planet's two poles.
	enum class Pole : uint8_t { North, South };

	struct PlacementParams {
		std::vector<BiomePlacement> biomes; // Per-biome spawn configuration
		// <pole>: one stands at that exact pole of every planet, whatever the ground there, for good.
		std::optional<Pole>			pole;
		PlacementScale				scale;
		// Meters between the spots placement tries (<samplePitch>, 1, 2 or 4): one jittered try per
		// cell that far across, so a def tops out at 1000 / pitch^2 per 1,000 m2 before spawn chance.
		uint16_t					samplePitch = 4;
		// Spaced placement also keeps crowns apart (<crownSpacing>, 0 = off): two crown-spaced
		// instances of any defs stand at least crownSpacing * (r1 + r2) * (0.5 + 0.5 * rSmall / rLarge)
		// apart, r each one's crown radius, so equals keep to crownSpacing of touching and a small
		// one may stand under a big one's edge.
		float						crownSpacing = 0.0F;

		// Entity placement system fields (self-declared groups and relationships)
		std::vector<std::string>		   groups;		  // Groups this asset belongs to (e.g., "trees", "flowers")
		std::vector<PlacementRelationship> relationships; // Entity-to-entity spawn rules

		/// Find placement config for a specific biome name (returns nullptr if not found)
		[[nodiscard]] const BiomePlacement* findBiome(const std::string& biomeName) const {
			for (const auto& bp : biomes) {
				if (bp.biomeName == biomeName) {
					return &bp;
				}
			}
			return nullptr;
		}
	};

	/// One <ageClass> of a def's <ageClasses>: how often it occurs, how many mesh variants it
	/// has, and how its yield and felling work scale against the def's <harvestable>.
	struct AgeClass {
		std::string name;
		float		weight = 1.0F; // 0: never placed, a stage only a field grows (a def with <cultivation>)
		uint16_t	variants = 1;
		float		yieldScale = 1.0F;
		float		workScale = 1.0F;
	};

	/// A plant's <cultivation>: what it takes to grow it in a field. Its stages are age classes, by index.
	struct Cultivation {
		struct Good {
			std::string itemDefName;
			float		perSquareMeter = 0.0F; // units of the item
		};
		struct Stage {
			uint8_t ageClass = 0;
			float	degreeDays = 0.0F; // since the stage before
		};

		Good			   seed;
		Good			   product;
		float			   baseC = 0.0F;
		float			   ceilingC = 0.0F;
		float			   sowAtLeastC = 0.0F;
		std::vector<Stage> stages; // as they come; the last is Ripe
		uint8_t			   ripe = 0;
		uint8_t			   pastRipe = 0;
		float			   holdsDays = 0.0F;
		float			   lossPerDay = 0.0F;	   // of the full yield
		float			   standWidthMeters = 0.0F; // the widest Ripe variant's, to the centimetre (AssetRegistry::checkCrops)
	};

	/// What the player calls one of a thing, and several, where a count reads them ("Chop 5 trees"): `<noun one other>`.
	/// Defs that share a noun count together (an oak and a maple are 2 trees), so it is the common word, not the label,
	/// but for a plant that gives food, which goes by its own name (12 berry bushes).
	struct Noun {
		std::string one;
		std::string other;

		[[nodiscard]] bool empty() const { return one.empty() || other.empty(); }
		[[nodiscard]] const std::string& of(std::size_t count) const { return count == 1 ? one : other; }
	};

	/// Complete asset definition parsed from XML
	struct AssetDefinition {
		std::string			  defName; // Unique identifier (e.g., "Groundcover_Grass")
		std::string			  label;   // Human-readable name
		Noun				  noun;
		std::string			  note; // What the inspector says of it, under its name; empty for most
		AssetType			  assetType = AssetType::Procedural;
		std::string			  generatorName;	  // Generator to use (e.g., "GrassBlade") - C++ generators
		std::string			  scriptPath;		  // For Lua generators: path to Lua script (relative to baseFolder, or @shared/)
		bool				  scriptRefused = false; // its generator named a script the game may not open, an error of the load, so scriptPath is empty
		std::vector<std::string> svgPaths;			 // For Simple assets: the SVG files, one for most; a ground def's are its variants
		std::string			  motionPath;		  // Optional motion (animation clips) file; @shared/ or relative to baseFolder
		std::filesystem::path baseFolder;		  // Folder containing this asset's definition (for relative path resolution)
		float				  worldHeight = 1.0F; // World height in meters (for SVG normalization)
		// Half-range of random placement rotation, in radians. 0 = upright (default): placed
		// assets are upright billboards (trees, grass, bushes) and look wrong tilted. Opt-in (>0)
		// only for ground scatter with no canonical orientation (loose rocks, debris).
		float				  maxRandomRotation = 0.0F;
		GeneratorParams		  params;			  // Parameters for generator
		AnimationParams		  animation;
		PlacementParams					  placement;	   // Where this asset spawns
		EntityCapabilities				  capabilities;	   // What actions can be performed on/with this entity
		std::optional<ItemProperties>	  itemProperties;  // Properties when in inventory (if carryable)
		AssetRole						  role = AssetRole::WorldObject;
		AssetComplexity					  complexity = AssetComplexity::Simple;
		uint32_t						  variantCount = 1; // Number of variants to pre-generate (8 for ground defs that omit it)
		// Empty: one age class of variantCount variants. A def never has both (AssetValidator).
		std::vector<AgeClass>			  ageClasses;
		std::optional<Cultivation>		  cultivation; // set for a crop
		// <detailLevels>: the screen densities (px/m, ascending) its generator cuts a template's mesh
		// for, one mesh a level (DetailLevels.h). Empty: one mesh, cut for no density.
		std::vector<float>				  detailLevels;
		GroundParams					  ground;			// Only meaningful when role == Ground
		// The kinds of mark (chop, harvest, mine) its own art draws (AssetMarks.h): a simple def's, the mark-<kind>
		// groups in its SVG; a procedural def's, its generator's <marks>. A template is built for each, marked.
		std::vector<std::string>		  marks;

		// Physical footprint for navmesh/collision, one per age class (one entry when the def has no
		// <ageClasses>); empty = doesn't block. Read it through collisionFor, write it through setCollision.
		std::vector<CollisionShape> collisions;

		// A parts def's parts, placements, drawings, and areas; null for every other type.
		std::shared_ptr<const PartsAsset> parts;
		// A parts def's collider: one Polygon a ring of the union of its parts with height (empty for a flat-only
		// item). `collisions` stays empty for a parts def, which the placement executor never places.
		std::vector<CollisionShape> partsColliders;
		// A parts def's <usePose>; unset for a def that writes none.
		std::optional<UsePose> usePose;

		// A def's <figure>: its skeleton, body, clips, face, hair, and outfits. Null for a def that writes none, and
		// for one whose figure has a problem.
		std::shared_ptr<const FigureDef> figure;
		// A garment def's pieces; null for every other type, and for a garment with a problem.
		std::shared_ptr<const GarmentDef> garment;

		// Item category and carrying
		ItemCategory category = ItemCategory::None; // What type of item (for storage matching, UI grouping)
		uint8_t		 handsRequired = 1;				// Hands needed to carry (1 or 2). 2-hand items can't fit in backpack.
		std::string	 toolType;						// If a tool, the work it enables (e.g. "Axe"); empty = not a tool

		/// A placed, player-built item: a station, storage, or furniture (a crafted Furniture output comes out packaged
		/// and is installed where the player places it). Such a def is a parts def (rotatable-placed-items 5, rule 14).
		[[nodiscard]] bool isPlacedItem() const {
			return capabilities.craftable.has_value() || capabilities.storage.has_value() || category == ItemCategory::Furniture;
		}

		/// An item that never shares a stack: each one is its own thing with its own data (ecs::UniqueItem).
		[[nodiscard]] bool isUniqueItem() const { return itemProperties.has_value() && itemProperties->stackSize == 1; }

		/// Whether a garment of the material group `group` can be made of this: an item in the group, with a colour. What
		/// else is in the group (an ore boulder a mod puts in "metal") shares it for its placement alone.
		[[nodiscard]] bool isMaterialOf(std::string_view group) const {
			return itemProperties.has_value() && itemProperties->color.has_value() &&
				   std::ranges::find(placement.groups, group) != placement.groups.end();
		}

		/// Check if this entity is edible when in inventory
		[[nodiscard]] bool isEdible() const {
			return itemProperties.has_value() && itemProperties->isEdible();
		}

		/// Whether working it turns it into another thing, whose site it is.
		[[nodiscard]] bool isSite() const { return capabilities.harvestable.has_value() && !capabilities.harvestable->becomes.empty(); }

		/// The footprint of an instance of the given age class; None when the def has no footprint
		/// or the class is out of range. A def without age classes answers for class 0.
		[[nodiscard]] const CollisionShape& collisionFor(uint8_t ageClass) const {
			static const CollisionShape kNone;
			return ageClass < collisions.size() ? collisions[ageClass] : kNone;
		}

		/// Sets the footprint of one age class (class 0 for a def without age classes).
		void setCollision(uint8_t ageClass, CollisionShape shape) {
			collisions.resize(std::max<size_t>(ageClasses.size(), 1U));
			collisions.at(ageClass) = std::move(shape);
		}

		/// Sets every age class to the same footprint: what a def authors in XML or SVG metadata.
		void setCollisionAllClasses(const CollisionShape& shape) {
			collisions.assign(std::max<size_t>(ageClasses.size(), 1U), shape);
		}

		/// Check if this definition uses a Lua script generator
		[[nodiscard]] bool isLuaGenerator() const { return !scriptPath.empty(); }

		/// Whether its own art draws a mark of `kind`.
		[[nodiscard]] bool drawsMark(std::string_view kind) const { return !kind.empty() && std::ranges::find(marks, kind) != marks.end(); }

		/// Resolve a relative path to absolute using this asset's base folder
		[[nodiscard]] std::filesystem::path resolvePath(const std::string& relativePath) const {
			if (relativePath.empty()) {
				return {};
			}
			std::filesystem::path rel(relativePath);
			if (rel.is_absolute()) {
				return rel;
			}
			return baseFolder / rel;
		}
	};

} // namespace assets
