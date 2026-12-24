#pragma once

// The conditions that can trigger an outfit (docs/design/game-systems/colonists/clothing/conditions.md), as
// assets/config/outfits/conditions defines them, and which of them are so for a colonist right now. What sets one off is
// written in the condition vocabulary (conditions/ConditionVocabulary.h), so a new danger is a definition here and a term
// that senses it.

#include <conditions/ConditionVocabulary.h>
#include <ecs/EntityID.h>

#include <assets/Entries.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {
	class World;
}

namespace outfits {

	/// What the player fills in when they add one.
	enum class ConditionAsks : uint8_t { Nothing, Work, Hours };

	/// The amount a condition carries, which clothes should cover, or with `atMost` should not go over.
	struct ConditionAmount {
		std::string			  effect; ///< a garment effect's name (assets::GarmentEffectDef)
		conditions::Condition amount; ///< a term that gives a number, in the effect's unit
		bool				  atMost = false;
		bool				  staysOn = false; ///< what they put on for it is no reason to change back once it is over
	};

	struct ClothingCondition {
		std::string							 id;
		std::string							 label;
		std::string							 group; ///< where the full list shows it
		std::optional<conditions::Condition> when;	///< none: always
		ConditionAsks						 asks = ConditionAsks::Nothing;
		std::optional<ConditionAmount>		 amount;

		[[nodiscard]] bool always() const { return !when.has_value() && asks == ConditionAsks::Nothing; }
		[[nodiscard]] bool staysOn() const { return amount.has_value() && amount->staysOn; }
	};

	struct ClothingConditions {
		std::vector<ClothingCondition> all;

		[[nodiscard]] const ClothingCondition* find(std::string_view id) const;
	};

	struct ClothingConditionsLoad {
		ClothingConditions		 conditions;
		std::vector<std::string> errors;
		std::vector<std::string> warnings;
	};

	/// Reads every file under `folder`. `vocabulary` must be frozen, and is the one readMoment is given. `garmentEffects` is
	/// every effect some garment has: an amount of anything else gets a warning, since no clothes help with it.
	[[nodiscard]] ClothingConditionsLoad loadClothingConditions(
		const std::filesystem::path&		   folder,
		const conditions::ConditionVocabulary& vocabulary,
		std::span<const std::string>		   garmentEffects
	);

	/// An amount that holds now.
	struct AmountNow {
		size_t definition = 0; ///< an index in ClothingConditions::all; it has an amount
		float  amount = 0.0F;
	};

	/// What is so for one colonist right now.
	struct Moment {
		std::vector<bool>		 holds; ///< by index in ClothingConditions::all: its `when`
		std::vector<std::string> work;	///< the row of the work table they are at, and every row above it
		std::optional<double>	 hour;	///< on the planet's one clock
		std::vector<AmountNow>	 amounts;
	};

	struct ReadMomentArgs {
		const ClothingConditions&			   definitions;
		const conditions::ConditionVocabulary& vocabulary;
		const ecs::World&					   world;
		ecs::EntityID						   colonist = ecs::kInvalidEntity;
		std::span<const assets::WorkRow>	   rows; ///< EntryLibrary::workRows
	};
	[[nodiscard]] Moment readMoment(const ReadMomentArgs& args);

} // namespace outfits
