#pragma once

// Where a creature last slept, ate, and worked, and the place it idles about.
// See /docs/technical/queries-and-chains.md (The place he idles about).

#include <assets/Entries.h>

#include <world/coordinates/WorldPoint.h>

#include <cassert>
#include <optional>

namespace ecs {

	/// The place an idle row's `about` query drew, or, that query having drawn nothing, where he stood when he fell idle.
	struct IdlePlace {
		assets::EntryHandle<assets::QueryEntry> query;
		world::WorldPoint						position;
		/// What the row that drew it names; none when nothing was drawn, and he is asked again at every stroll.
		std::optional<assets::CandidateSource> drawnFrom;
		/// The simulation second it is drawn afresh at.
		double keptUntil = 0.0;
	};

	/// Each written as the action that says so starts, so standing about costs nothing.
	struct LastPlaces {
		std::optional<world::WorldPoint> slept;
		std::optional<world::WorldPoint> ate;
		std::optional<world::WorldPoint> worked;
		std::optional<IdlePlace>		 idle;

		/// The point `source` names (assets::isLastPlace).
		[[nodiscard]] const std::optional<world::WorldPoint>& of(assets::CandidateSource source) const {
			assert(assets::isLastPlace(source));
			return source == assets::CandidateSource::PlaceSlept ? slept : source == assets::CandidateSource::PlaceAte ? ate : worked;
		}

		/// He did what `source` names at `at`. A place he idles about because of it moves there with him.
		void note(assets::CandidateSource source, world::WorldPoint at) {
			assert(assets::isLastPlace(source));
			(source == assets::CandidateSource::PlaceSlept ? slept : source == assets::CandidateSource::PlaceAte ? ate : worked) = at;
			if (idle.has_value() && idle->drawnFrom == source) {
				idle->position = at;
			}
		}

		/// Something else takes him: idling with nothing drawn begins anew where he is next idle.
		void stopIdling() {
			if (idle.has_value() && !idle->drawnFrom.has_value()) {
				idle.reset();
			}
		}
	};

} // namespace ecs
