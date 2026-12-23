#pragma once

// What the player wants somebody to wear, as data (docs/technical/outfits.md): an outfit is an ordered list of sets, a
// set a condition and what to wear in the spots it names.

#include <ecs/EntityID.h>

#include <assets/figure/FigureDef.h>

#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace outfits {

	/// One place on one layer; the back and the belt have no layer (assets::hasLayers).
	struct Spot {
		assets::GarmentPlace				place = assets::GarmentPlace::Body;
		std::optional<assets::GarmentLayer> layer;

		auto operator<=>(const Spot&) const = default;
	};

	/// Every spot there is, in order.
	[[nodiscard]] std::span<const Spot> allSpots();

	/// Whether `spot` is one of them: a layer where the place has layers, and none where it hasn't.
	[[nodiscard]] bool exists(const Spot& spot);

	/// Whether `garment` fills `spot`.
	[[nodiscard]] bool covers(const assets::GarmentDef& garment, const Spot& spot);

	// ─── Entries ─────────────────────────────────────────────────────────────────────────────────────────

	/// This spot stays bare.
	struct WearNothing {
		bool operator==(const WearNothing&) const = default;
	};

	/// One thing that would do, from loose to exact. Every part left empty is not asked, so one with none is anything
	/// that covers the spot.
	struct Choice {
		std::string kind;	  ///< GarmentDef::kind: coat
		std::string garment;  ///< a garment's defName: LongCoat
		std::string material; ///< the defName of the item it was cut from
		std::string color;	  ///< the name of its colour

		bool operator==(const Choice&) const = default;
	};

	/// Any garment that one of the choices fits.
	struct WearAnyOf {
		std::vector<Choice> choices;

		/// The order they are written in means nothing.
		bool operator==(const WearAnyOf& other) const;
	};

	/// This one garment. Only in one colonist's own version of an outfit, since only one can wear it.
	struct WearThisOne {
		ecs::EntityID garment = ecs::kInvalidEntity;

		bool operator==(const WearThisOne&) const = default;
	};

	using Wear = std::variant<WearNothing, WearAnyOf, WearThisOne>;

	enum class WornWhen : uint8_t {
		Always,
		AsNeeded, ///< on for the cold and off for the warm; until there is air temperature, left as it is
		IfToHand, ///< worn, but nobody makes a trip for it
	};

	struct Entry {
		Spot	 spot;
		Wear	 wear;
		WornWhen worn = WornWhen::Always;

		bool operator==(const Entry&) const = default;
	};

	// ─── Conditions ──────────────────────────────────────────────────────────────────────────────────────

	/// What a colonist is doing, as far as any condition asks. A new kind of condition adds what it reads here, an
	/// alternative to Condition, and its case in `holds` and in the loader.
	struct Circumstances {
		/// The work table's rows the activity falls under, by id: its own row and every row above it. Until the table's
		/// rows are in the game, its one work category.
		std::vector<std::string> activityRows;
		bool					 sleeping = false;
	};

	struct WhenAlways {
		bool operator==(const WhenAlways&) const = default;
	};
	/// While doing work of a row, or of any row under it.
	struct WhenDoing {
		std::string row;

		bool operator==(const WhenDoing&) const = default;
	};
	struct WhenSleeping {
		bool operator==(const WhenSleeping&) const = default;
	};

	using Condition = std::variant<WhenAlways, WhenDoing, WhenSleeping>;

	[[nodiscard]] bool holds(const Condition& condition, const Circumstances& circumstances);

	// ─── Sets and outfits ────────────────────────────────────────────────────────────────────────────────

	/// Good for the colony's life: never given out twice, in whatever outfit. 0 is none.
	using SetId = uint32_t;
	using OutfitId = uint32_t;
	inline constexpr SetId kNoSet = 0;

	struct OutfitSet {
		SetId			   id = kNoSet;
		Condition		   condition;
		bool			   only = false; ///< the sets under it don't count, and what none of the rest names is bare
		std::vector<Entry> entries;		 ///< one a spot, in the order of the spots

		[[nodiscard]] const Entry* entryFor(const Spot& spot) const;
		/// Puts `entry` in its spot, in place of what is there.
		void put(Entry entry);
		void clear(const Spot& spot);
	};

	struct Outfit {
		OutfitId			   id = 0;
		std::string			   name;
		std::vector<OutfitSet> sets; ///< the first takes its spots first
	};

	/// How far anyone goes for clothes, and what is worth going further for, in metres (<choosing>).
	struct Choosing {
		float farthest = 0.0F;	  ///< nobody goes further than this for a garment
		float toHand = 0.0F;	  ///< a garment within this is no trip
		float ownWorth = 0.0F;	  ///< how much further they go for one of their own than for a shared one
		float changeWorth = 0.0F; ///< how much further they go for the one they had on last than for another
	};

} // namespace outfits
