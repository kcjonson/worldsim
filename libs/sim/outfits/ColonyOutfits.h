#pragma once

// What the player set up about clothes: the colony's outfits, the conditions that trigger them, and each colonist's own
// slots, assigned outfit, and changes to the conditions. Nothing here chooses; see ChooseClothes.h.
//
// A write that names something deleted, or a colonist who is gone, does nothing, so a screen may act on either.

#include "ClothingConditions.h"
#include "TypeTicks.h"

#include <ecs/EntityID.h>

#include <assets/figure/FigureDef.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace outfits {

	/// Something for each assets::ClothingSlot.
	template <typename Value>
	using BySlot = std::array<Value, assets::kClothingSlotNames.size()>;

	enum class OutfitId : uint32_t {};
	enum class ConditionId : uint32_t {};

	/// A named set of clothing. A slot with no box ticked is one it says nothing about.
	struct Outfit {
		OutfitId		  id{};
		std::string		  name;
		BySlot<TypeTicks> slots;
		uint64_t		  written = 0; ///< ColonyOutfits::revision() when its slots were last set
	};

	/// A condition the player set up. The same definition can be set up more than once: two kinds of work.
	struct TriggeringCondition {
		ConditionId			  id{};
		std::string			  definition;	   ///< ClothingCondition::id
		std::string			  work;			   ///< WorkRow::id, for one that asks for work
		double				  fromHour = 0.0;  ///< for one that asks for hours: up to `toHour`, past midnight when that is
		double				  toHour = 0.0;	   ///< the smaller, and all day when they are the same
		std::vector<OutfitId> outfits;		   ///< in no order; none is a condition that triggers nothing
		/// For one only a colonist has: the colony's condition it stands before; none is after them all.
		std::optional<ConditionId> standsBefore;
	};

	/// Whether `condition` holds in `moment`. One whose definition is gone never does.
	[[nodiscard]] bool holdsIn(const TriggeringCondition& condition, const ClothingConditions& definitions, const Moment& moment);

	/// One actual garment somebody was told to wear.
	struct ToldToWear {
		ecs::EntityID					  item = ecs::kInvalidEntity;
		std::vector<assets::ClothingSlot> slots; ///< all it is worn in
	};

	struct ColonistClothing {
		BySlot<std::optional<TypeTicks>>			 slots; ///< none is Auto, or a garment in `told`
		std::vector<ToldToWear>						 told;	///< no two in one slot
		std::optional<OutfitId>						 assigned;
		std::vector<TriggeringCondition>			 conditions; ///< only they have, in the order they have them
		std::map<ConditionId, std::vector<OutfitId>> changes;	 ///< what one of the colony's conditions triggers for them instead

		/// Drops the garment they were told to wear in `slot`, from all its slots.
		void endTold(assets::ClothingSlot slot);
	};

	enum class ConditionFrom : uint8_t { Colony, ColonyChanged, Colonist };

	/// A condition as it is for one colonist.
	struct ColonistCondition {
		const TriggeringCondition* condition = nullptr;
		std::span<const OutfitId>  outfits; ///< theirs where they have a change
		ConditionFrom			   from = ConditionFrom::Colony; ///< ColonyChanged only while their outfits aren't the colony's
	};

	class ColonyOutfits {
	  public:
		/// `definitions` must outlive it.
		explicit ColonyOutfits(const ClothingConditions& newDefinitions)
			: conditionDefinitions(&newDefinitions) {}

		[[nodiscard]] const ClothingConditions& definitions() const { return *conditionDefinitions; }

		/// Moves on every write, so a screen is drawn again only then.
		[[nodiscard]] uint64_t revision() const { return lastWrite; }
		/// Moves when what `colonist` is asked to wear may have: their setup, a condition of the colony's, or the slots of an
		/// outfit any of those has. Not when an outfit is renamed or somebody else's setup changes.
		[[nodiscard]] uint64_t revisionOf(ecs::EntityID colonist) const;

		// --- Outfits, in the order they were made ---

		[[nodiscard]] std::span<const Outfit> outfits() const { return outfitList; }
		[[nodiscard]] const Outfit*			  outfit(OutfitId id) const;
		OutfitId							  createOutfit(std::string name);
		/// A new one with the same types ticked; none when there is no `id`.
		std::optional<OutfitId> copyOutfit(OutfitId id, std::string name);
		void					renameOutfit(OutfitId id, std::string name);
		void					setSlot(OutfitId id, assets::ClothingSlot slot, TypeTicks ticks);
		/// Conditions stop triggering it and stay, and whoever is assigned it is back on Auto. A colonist whose change to a
		/// condition named it, and is now empty or what the colony has, does as the colony does there.
		void deleteOutfit(OutfitId id);

		// --- The colony's conditions, the one that counts most first ---

		[[nodiscard]] std::span<const TriggeringCondition> conditions() const { return conditionList; }
		/// Adds one at the end, but before the ones there that always hold, and gives it an id. The first one the colony has goes
		/// below what colonists have of their own, but for what always holds.
		ConditionId addCondition(TriggeringCondition condition);
		void		setOutfits(ConditionId id, std::vector<OutfitId> outfits);
		void		setWork(ConditionId id, std::string work);
		void		setHours(ConditionId id, double from, double to);
		void		moveCondition(ConditionId id, size_t to);
		/// Everyone's changes to it go too. What a colonist has just before it stays where it is.
		void removeCondition(ConditionId id);

		// --- One colonist ---

		[[nodiscard]] const ColonistClothing& clothingOf(ecs::EntityID colonist) const;
		/// The colony's in the colony's order, with theirs alone where they stand among them.
		[[nodiscard]] std::vector<ColonistCondition> conditionsOf(ecs::EntityID colonist) const;

		/// Limits the slot to `ticks`, or puts it on Auto with none, or with no box ticked. A garment they were told to wear
		/// there is one no longer.
		void setSlot(ecs::EntityID colonist, assets::ClothingSlot slot, std::optional<TypeTicks> ticks);
		/// Assigns an outfit, or none. The slots it names go back to Auto for it to fill; one set by hand later comes first.
		void assign(ecs::EntityID colonist, std::optional<OutfitId> outfit);

		/// Tells them to wear one garment, in every slot it is worn in, whoever's it is and in place of whoever was told to
		/// before. It holds until one of those slots is set to something else, or until garmentIsGone or ownerChanged.
		void tellToWear(ecs::EntityID colonist, ToldToWear garment);
		/// Who was told to wear `item`; kInvalidEntity when nobody was.
		[[nodiscard]] ecs::EntityID toldToWear(ecs::EntityID item) const;
		void						garmentIsGone(ecs::EntityID item);
		/// For a garment that is now `owner`'s, or nobody's.
		void ownerChanged(ecs::EntityID item, ecs::EntityID owner);

		/// Adds one above the colony's and below theirs that are there, or at the end when it always holds. None when they are gone.
		std::optional<ConditionId> addCondition(ecs::EntityID colonist, TriggeringCondition condition);
		/// What a condition triggers for them: one of theirs, or one of the colony's. The same as the colony's is no change, but
		/// none is always one: they opt out, whatever the colony has now or later.
		void setOutfits(ecs::EntityID colonist, ConditionId id, std::vector<OutfitId> outfits);
		void setWork(ecs::EntityID colonist, ConditionId id, std::string work);
		void setHours(ecs::EntityID colonist, ConditionId id, double from, double to);
		/// Moves one only they have to place `to` in conditionsOf. It moves with the colony's condition it then stands before.
		void moveCondition(ecs::EntityID colonist, ConditionId id, size_t to);
		/// Drops their change to one of the colony's conditions, or one only they have.
		void sameAsColony(ecs::EntityID colonist, ConditionId id);
		/// All of their conditions. Their slots and assigned outfit stay.
		void sameAsColony(ecs::EntityID colonist);
		/// Makes `to`'s slots, assigned outfit, and conditions those of `from`. A garment `from` was told to wear is left out,
		/// since two can't wear it.
		void copyClothing(ecs::EntityID from, ecs::EntityID to);
		/// For one who is gone: drops their setup, and nothing gives them one again or copies from them.
		void forget(ecs::EntityID colonist);

	  private:
		[[nodiscard]] bool holdsAlways(const TriggeringCondition& condition) const;
		/// The ones there are, each once. None when it named some and all are gone.
		[[nodiscard]] std::optional<std::vector<OutfitId>> stillThere(std::vector<OutfitId> outfits) const;
		ConditionId insertCondition(std::vector<TriggeringCondition>& list, TriggeringCondition condition);
		/// For a write; null for one who is gone.
		[[nodiscard]] ColonistClothing* clothingToChange(ecs::EntityID colonist);
		/// For a write, null when there is no such condition of the colony's.
		[[nodiscard]] TriggeringCondition* conditionToChange(ConditionId id);

		const ClothingConditions*							conditionDefinitions;
		std::vector<Outfit>									outfitList;
		std::vector<TriggeringCondition>					conditionList;
		std::unordered_map<ecs::EntityID, ColonistClothing> colonists;
		std::unordered_set<ecs::EntityID>					forgotten;
		std::unordered_map<ecs::EntityID, uint64_t>			colonistsWritten; ///< when each one's setup last changed
		uint64_t											conditionsWritten = 0; ///< and the colony's conditions
		uint64_t											lastWrite = 0;
		uint32_t											lastId = 0; ///< of outfits and conditions together
	};

} // namespace outfits
