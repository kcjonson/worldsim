#pragma once

// ConditionsModel - the Conditions screen's rules, with nothing drawn: the rows the colony's list or one colonist's shows,
// what each action on them writes, the outfits a row can trigger, and the conditions there are to add. The conditions come
// from their definitions and the work table's rows, so none is named here.
//
// See docs/design/game-systems/colonists/clothing/screens.md (Conditions).

#include <assets/Entries.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <outfits/ColonyOutfits.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace world_sim {

	class ConditionsModel {
	  public:
		static constexpr int kNewFromHour = 22;
		static constexpr int kNewToHour = 6;

		[[nodiscard]] static std::string clockOf(int hour); // "06:00"

		explicit ConditionsModel(std::span<const assets::WorkRow> newWorkRows)
			: workRows(newWorkRows) {}

		struct Colonist {
			ecs::EntityID id = 0;
			std::string	  name;
			bool		  operator==(const Colonist&) const = default;
		};

		enum class Difference : std::uint8_t { None, Changed, Theirs };

		struct Row {
			outfits::ConditionId	 id{};
			std::string				 definition;
			std::string				 statement;
			std::vector<std::string> outfitNames;
			Difference				 difference = Difference::None; // from the colony's, in a colonist's list
			// The list shown is where it was made, so here it can be moved, removed, and its detail set.
			bool				   isOwn = true;
			outfits::ConditionAsks asks = outfits::ConditionAsks::Nothing;
			std::string			   work;
			int					   fromHour = 0;
			int					   toHour = 0;
			bool				   operator==(const Row&) const = default;
		};

		struct OutfitChoice {
			outfits::OutfitId id{};
			std::string		  name;
			bool			  ticked = false;
			bool			  operator==(const OutfitChoice&) const = default;
		};

		// A line of the full list of conditions: a group's name, or a condition to pick, or both for a group that is one.
		struct Offer {
			std::string key; // its own in the list
			std::string text;
			int			depth = 0;
			bool		canFold = false;
			bool		folded = false;
			bool		canPick = false;
			bool		isListed = false; // in the list already, so there is nothing to add
			std::string definition;
			std::string work;
			bool		operator==(const Offer&) const = default;
		};

		// Takes in the colony as it is now. Whether what is shown may differ from the last time.
		bool refresh(ecs::World& world);

		// The colony's list, with none, or one colonist's. One who leaves the colony gives way to the colony's.
		void										 show(std::optional<ecs::EntityID> colonist);
		[[nodiscard]] std::optional<ecs::EntityID>	 shown() const { return colonist; }
		[[nodiscard]] const std::vector<Colonist>&	 colonists() const { return people; }
		[[nodiscard]] const std::vector<Row>&		 rows() const { return list; }
		[[nodiscard]] const Row*					 row(outfits::ConditionId id) const;
		[[nodiscard]] bool							 differs() const; // the colonist's list from the colony's
		[[nodiscard]] int							 hoursInDay() const { return hours; }

		void move(outfits::ConditionId id, std::size_t to);
		// A condition of the list shown, or a colonist's difference from the colony's.
		void remove(outfits::ConditionId id);
		void setWork(outfits::ConditionId id, const std::string& work);
		// Never the same hour twice, which would be all day.
		void setHours(outfits::ConditionId id, int from, int to);
		std::optional<outfits::ConditionId> add(const Offer& offer);

		[[nodiscard]] std::vector<OutfitChoice> outfitsFor(outfits::ConditionId id) const; // by name
		void									tick(outfits::ConditionId id, outfits::OutfitId outfit, bool ticked);
		// A name some outfit has already, or none at all, makes no outfit.
		[[nodiscard]] bool canName(std::string_view name) const;
		void			   addNewOutfit(outfits::ConditionId id, const std::string& name);

		void copyTo(const std::vector<ecs::EntityID>& others);
		void sameAsEveryone();

		// Every condition there is, by group. A search finds the ones that say it, unfolded, under their groups and the rows
		// they are in, and all of a group whose name says it.
		[[nodiscard]] std::vector<Offer> offers(std::string_view typed) const;
		// Only the kinds of work, for the condition `id` to have another.
		[[nodiscard]] std::vector<Offer> workOffers(outfits::ConditionId id, std::string_view typed) const;
		void							 toggleFold(const std::string& key);

	  private:
		struct Hours {
			int from = 0;
			int to = 0;
		};
		// `wanted`, or an hour apart when they are the same: the end that isn't new since `before` gives way, the way the
		// other went.
		[[nodiscard]] Hours keptApart(Hours wanted, Hours before) const;
		[[nodiscard]] bool isListed(const outfits::ClothingCondition& definition, const std::string& work) const;
		// Those that say `search`; `unfolded` for a list that is searched.
		void addWorkOffers(
			std::vector<Offer>& all, const outfits::ClothingCondition& definition, int depth, std::string_view search, bool unfolded
		) const;
		[[nodiscard]] bool		  isFolded(const std::string& key, bool byDefault) const { return toggled.contains(key) != byDefault; }
		[[nodiscard]] std::string statementOf(const outfits::TriggeringCondition& condition) const;
		void					  readRows();

		std::span<const assets::WorkRow> workRows;
		outfits::ColonyOutfits*			 colony = nullptr; // the world's, from refresh
		std::optional<ecs::EntityID>	 colonist;
		std::optional<ecs::EntityID>	 readFor;
		std::vector<Colonist>			 people;
		std::vector<Row>				 list;
		std::uint64_t					 revision = 0;
		int								 hours = 24;
		std::set<std::string>			 toggled; // folds that aren't as they start
	};

} // namespace world_sim
