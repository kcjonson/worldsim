#pragma once

// Mood tuning: how fast mood follows its target, how each need's level turns into a mood penalty, the
// band names, and how episodes roll and develop. Loaded from the file with a <Mood> root in the human's folder
// (assets/world/creatures/Human/mood.xml). Each need's cost is a <moodCost> row of the human's <creature>
// block (Human.xml beside it). See /docs/design/game-systems/colonists/mood.md.

#include "assets/ToastLevel.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace assets {

	/// A need's penalty, 0 to 1: none at or above comfortable, rising linearly to penaltyAtWarning at
	/// warning, then linearly to 1 at an empty need.
	struct NeedPenaltyCurve {
		float comfortable = 0.0F;
		float warning = 0.0F;
		float penaltyAtWarning = 0.0F;
	};

	/// A band covers mood from `from` up to the next band's `from`. A colony member whose mood drops into it from a higher
	/// band raises a toast at `toast` (none raises nothing).
	struct MoodBand {
		std::string name;
		float		from = 0.0F;
		ToastLevel	toast = ToastLevel::None;
	};

	/// The chance per game hour that a colonist rolls an episode: ((below - mood + shift) / span)^exponent x maxChance,
	/// at most maxChance, and 0 at `below` (plus the shift) and above.
	struct EpisodeRoll {
		float below = 0.0F;
		float span = 0.0F;
		float exponent = 0.0F;
		float maxChance = 0.0F;
	};

	/// An attribute sliding the roll's curve: (level - at) x pointsPerLevel mood points, up for a positive result.
	struct EpisodeShiftAttribute {
		std::string attribute;
		float		at = 0.0F;
		float		pointsPerLevel = 0.0F;
	};

	/// A trait sliding the roll's curve by `points` for a colonist who has it.
	struct EpisodeShiftTrait {
		std::string trait;
		float		points = 0.0F;
	};

	/// How personality slides the roll's curve along the mood axis: the rows summed, held within `most` either way.
	struct EpisodeShift {
		float							   most = 0.0F;
		std::vector<EpisodeShiftAttribute> attributes;
		std::vector<EpisodeShiftTrait>	   traits;
	};

	/// A relief size: a timed mood effect of `mood` points for `gameHours`.
	struct ReliefSize {
		float mood = 0.0F;
		float gameHours = 0.0F;
	};

	/// How a colonist's affinity for a low-mood behavior moves: his baseline is `start` with the behavior's own
	/// `<affinity>` shifts (an attribute row its own `add`, a trait row `traitShift`), held at `baselineMost`; the behavior
	/// rises by `rise` when it is picked, to at most `most` in all, and every other drifts back toward its baseline by
	/// `driftPerGameHour`. An affinity at `tendencyAt` or above is a tendency, which the player is shown by its behavior's
	/// `tendency` name.
	struct EpisodeAffinity {
		float start = 0.0F;
		float rise = 0.0F;
		float most = 0.0F;
		float driftPerGameHour = 0.0F;
		float traitShift = 0.0F;
		float baselineMost = 0.0F;
		float tendencyAt = 0.0F;
	};

	/// A creature's mood episodes: the roll, personality's slide of the curve, the relief sizes, and how affinities move;
	/// the cooldown after an episode is each behavior's own. See /docs/design/game-systems/colonists/mood.md (The episode
	/// cycle).
	struct MoodEpisodes {
		EpisodeRoll roll;
		/// A picked episode that has not started this many game hours after the pick (held off by an action that cannot be
		/// interrupted) is over.
		float		 startWithinGameHours = 0.0F;
		EpisodeShift shift;
		/// By relief amount (assets::Relief): none, small, medium, large; none's is zero.
		std::array<ReliefSize, 4> relief{};
		/// The thought type any relief ends every held one of: the stack holding it together builds.
		std::string reliefEnds;
		EpisodeAffinity affinity;
		/// What the player is told when he would take direct control of a colonist in an episode, beside the colonist's name.
		std::string refusalText;
	};

	class MoodConfig {
	  public:
		/// The game's mood config, filled by loadWorkConfig.
		static MoodConfig& Get();

		/// Replaces everything with `configRoot / file`: false, with problems() saying why, when the file can't be
		/// read, <Mood> has an element other than Easing, NeedPenalty, Bands, and Episodes, <Episodes> an element or an
		/// attribute it does not take, or a value in it is missing or malformed. Errors name the file as `file` is written.
		/// The names <Episodes> gives (attributes, traits, the thought relief ends) are checked once those have loaded.
		bool loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file);

		void clear();

		[[nodiscard]] bool loaded() const { return isLoaded; }

		[[nodiscard]] float					  pointsPerGameHour() const { return easingPointsPerGameHour; }
		[[nodiscard]] const NeedPenaltyCurve& needPenaltyCurve() const { return penaltyCurve; }
		/// Highest `from` first.
		[[nodiscard]] const std::vector<MoodBand>& bands() const { return bandList; }
		/// After a band's toast for a colonist, the game hours no other band's toast is raised for him unless he drops to a
		/// worse band than the one announced (`<Bands quietGameHours>`), so one hovering at a band's edge is told once.
		[[nodiscard]] float bandQuietGameHours() const { return bandQuiet; }
		/// How far past the edge of the band a colonist holds his mood must be before he is in another (`<Bands edgeHold>`).
		[[nodiscard]] float bandEdgeHold() const { return edgeHold; }
		[[nodiscard]] const MoodEpisodes&		   episodes() const { return episodeTuning; }

		/// What the file got wrong: each names the file, the element and the attribute.
		[[nodiscard]] const std::vector<std::string>& problems() const { return problemList; }

		/// The band whose range this mood is in, by its place in bands(), 0 the highest. Valid only for a config that passed
		/// ConfigValidator::validateMood.
		[[nodiscard]] std::size_t bandIndexFor(float mood) const;
		/// The band of a colonist at `mood` who was in the band at `held`: `held` while mood is within bandEdgeHold() of its
		/// range, else the band mood is in.
		[[nodiscard]] std::size_t heldBandIndex(float mood, std::size_t held) const;

	  private:
		bool					 isLoaded = false;
		float					 easingPointsPerGameHour = 0.0F;
		NeedPenaltyCurve		 penaltyCurve{};
		std::vector<MoodBand>	 bandList{};
		float					 bandQuiet = 0.0F;
		float					 edgeHold = 0.0F;
		MoodEpisodes			 episodeTuning{};
		std::vector<std::string> problemList{};
	};

} // namespace assets
