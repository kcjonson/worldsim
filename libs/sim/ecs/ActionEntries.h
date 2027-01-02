#pragma once

// Every action entry resolved once at load from the behavior library to the handles and plain values the engine
// applies, so nothing reads the library or resolves an id when an action runs. See
// /docs/technical/queries-and-chains.md (Actions) and /docs/development-log/plans/2026-12-14-behavior-data-migration.md (Seams).
//
// A row's need is any need the library loaded (the loader refuses a name no behavior or creature brings), and a creature
// without it is not restored. resolveAction holds the engine's rules, the ones every action is checked against: scaleBy only
// sleep_quality, no `<damage>`, a `<consume>` of edible units, one unit when a restore credits its nutrition, the rows
// that can take nothing (consume, take, put, craft, install, kill, wear, undress) written before every restore and spawn, none of them in a
// fixed-duration action paying along, one bound for an open-ended action, an open-ended restore that moves its need,
// a ground `<spawn>` only of a definition with no capability that needs components, and a craft timed by the job
// (`workFrom="job"`) with one `<craft>` and no other effect, no `asleep`, and no `on`.
//
// resolveActionEntries resolves every entry with it, each read as written.

#include "components/Needs.h"

#include <assets/Entries.h>
#include <fields/StripKey.h>

#include <cassert>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace ecs {

	/// A `<restore>` row.
	struct RestoreRow {
		/// The need, by its id interned in the library the entries were resolved from (ActionEntries::needIds).
		assets::NeedId need;
		/// The step's target creature's need (`who="target"`), not the creature's own.
		bool onTarget = false;
		/// The amount, signed; for a row restoring from what the action consumes, the scale of its nutrition.
		float amount = 0.0F;
		bool  fromNutrition = false;
		/// Scaled by the target's sleep quality (`scaleBy="sleep_quality"`).
		bool bySleepQuality = false;
		/// Open-ended: `amount` per this many seconds until the need reaches `upTo`; 0 for a row that pays its amount once.
		float seconds = 0.0F;
		float upTo = 0.0F;
	};

	/// A `<consume>` row: `count` held units with the capability, chosen each time it applies; open-ended, a round of
	/// every row every `seconds` until `need` reaches `upTo`.
	struct ConsumeRow {
		assets::CapabilityType capability = assets::CapabilityType::Edible;
		uint32_t			   count = 1;
		float				   seconds = 0.0F;
		float				   upTo = 0.0F;
		assets::NeedId		   need;
	};

	/// A `<take>` row.
	struct TakeRow {};

	struct PutRow {};

	/// A `<work>` row: the work saved on the target advanced up, or down, at the rate the skill gives.
	struct WorkRow {
		std::string skill;
		bool		down = false;
	};

	struct CraftRow {};

	/// A `<spawn>` row: a thing of the definition where the creature stands, or in its hands.
	struct SpawnRow {
		std::string def;
		bool		intoHands = false;
		/// Nothing is spawned when the thing the chain last walked to has this capability.
		std::optional<assets::CapabilityType> unlessAt;
	};

	struct InstallRow {};

	/// A `<kill>` row: the target creature dies, and its huntable's yield is left where it fell.
	struct KillRow {};

	/// A `<wear>` row: the step's garment, held, goes on.
	struct WearRow {};

	/// An `<undress>` row: the step's garment, worn, comes off, or with `gear` the packs and armour he has on.
	struct UndressRow {
		bool gear = false;
	};

	/// A `<till>`, a `<sow>`, or a `<reap>` row: the strip of a field the step acts on, worked along its rows.
	struct StripRow {
		fields::StripWork work = fields::StripWork::Till;
		float			  squareMetersPerHour = 0.0F;
		float			  stubbleSquareMetersPerHour = 0.0F; // tilling alone: of Worked ground
		std::string		  skill;
	};

	/// One effect row as the engine applies it. `<damage>` has no row: the sim has no condition for it to lower.
	using EffectRow =
		std::variant<RestoreRow, ConsumeRow, TakeRow, PutRow, WorkRow, CraftRow, SpawnRow, InstallRow, KillRow, WearRow, UndressRow, StripRow>;

	/// What an open-ended action runs until: its `<work>` reaching its bound, its `<till>`, `<sow>`, or `<reap>` the end of
	/// the strip, or the `<restore>` or `<consume>` with an upTo bringing its need there.
	enum class ActionBound : uint8_t { None, Work, Restore, Consume, Strip };

	inline constexpr uint8_t kNoRow = std::numeric_limits<uint8_t>::max();

	/// One action entry's values.
	struct ActionValues {
		assets::EntryHandle<assets::ActionEntry> entry;
		/// The entry's id, for warnings, the logs, and the dev tools.
		std::string id;
		/// What the player sees the running action called; every action a chain runs has one (resolveChainEntries).
		std::string			   label;
		assets::ActionDuration duration = assets::ActionDuration::Seconds;
		/// The fixed duration; 0 for a duration from the target's durability or the job, or an open-ended action.
		float		 seconds = 0.0F;
		bool		 interruptable = false;
		bool		 freeHands = false;
		assets::Pays pays = assets::Pays::End;
		float		 curve = 1.0F;
		/// The creature is asleep while the action runs: as it starts it puts down what fills both hands
		/// (ActionSystem::setDownForSleep), and a chain bound for it holds no suspended record (Task::boundForSleep).
		bool asleep = false;
		/// The creature the action is done to stands still while it runs (Action::heldTarget).
		bool holdsTarget = false;
		/// The motion clip the creature plays while the action runs; empty for none (ecs::creaturePose).
		std::string motion;
		/// The skill whose work rate sets the duration from durability or advances the work; empty otherwise.
		std::string skill;
		/// The effect rows, in the order written.
		std::vector<EffectRow> effects;
		ActionBound			   bound = ActionBound::None;
		/// The index in `effects` of the row an open-ended action runs until.
		uint8_t boundRow = kNoRow;
		/// The index in `effects` of the first `<restore>` that raises a need, the need the action serves; what it pays
		/// is what the completion log reports.
		uint8_t primaryRow = kNoRow;
	};

	struct ActionValuesLoad {
		ActionValues			 values;
		std::vector<std::string> errors;
	};

	/// Every action entry of the library, resolved.
	struct ActionEntries {
		/// Each action entry's values, by its handle's index; an action group's slot holds nothing.
		std::vector<ActionValues> entries;
		/// The bare ground's sleep quality (the sleep_quality fact's `ground` tuning), which scales a sleep's restore.
		float groundSleepQuality = 0.0F;
		/// The library's need ids by NeedId index, which the rows' needs are matched to a creature's need list by.
		std::vector<std::string> needIds;

		[[nodiscard]] const ActionValues& of(assets::EntryHandle<assets::ActionEntry> action) const {
			assert(action.valid() && action.index < entries.size() && "an action entry of a table that resolved without errors");
			return entries[action.index];
		}
	};

	struct ActionEntriesLoad {
		ActionEntries			 actions;
		std::vector<std::string> errors;
	};

	/// The action `action` of `library` as the engine runs it, with one error for each thing in it the engine's rules
	/// (above) refuse.
	[[nodiscard]] ActionValuesLoad resolveAction(const assets::EntryLibrary& library, assets::EntryHandle<assets::ActionEntry> action);

	/// Every action entry of `library` by resolveAction: one error for each fault.
	[[nodiscard]] ActionEntriesLoad resolveActionEntries(const assets::EntryLibrary& library);

} // namespace ecs
