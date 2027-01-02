#pragma once

// The time the picture shows, in the seconds of play DrawnMovers counts. It runs 50 ms of real time behind the play, so that
// there is an update on either side of it to blend between (docs/technical/simulation-threading.md).

namespace worldview {

	class PictureTime {
	  public:
		struct Frame {
			double realSeconds = 0.0;
			double timesNormal = 0.0; ///< the game's speed; 0 in a pause, where the time stands still
			double played = 0.0;	  ///< the play there has been, the part of an update that is due with it
			double latest = 0.0;	  ///< the last update's time, which the picture never passes
		};
		/// The time to show in this frame. It never goes back.
		double advance(const Frame& frame);

	  private:
		double shown = 0.0;
		// How far behind, in play: from one speed's to the next's over a moment, or everybody would jump.
		double behind = 0.0;
		double behindBefore = 0.0;
		double behindAfter = 0.0;
		double secondsSinceChange = 0.0;
	};

} // namespace worldview
