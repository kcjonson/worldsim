#include "PictureTime.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

	using worldview::PictureTime;

	/// Play run in whole updates of 0.05 s, as GameTicks runs it.
	struct Play {
		PictureTime picture;
		double		latest = 0.0;
		double		owed = 0.0;

		double frame(double timesNormal, double realSeconds = 1.0 / 60.0) {
			owed += realSeconds * timesNormal;
			while (owed >= 0.05) {
				owed -= 0.05;
				latest += 0.05;
			}
			return picture.advance({.realSeconds = realSeconds, .timesNormal = timesNormal, .played = latest + owed, .latest = latest});
		}
		[[nodiscard]] double behind(double shown) const { return latest + owed - shown; }
	};

	TEST(PictureTimeTest, RunsFiftyMillisecondsOfRealTimeBehindAtEverySpeed) {
		for (const double timesNormal : {1.0, 3.0, 10.0}) {
			Play   play;
			double shown = 0.0;
			for (int frame = 0; frame < 120; ++frame) {
				shown = play.frame(timesNormal);
				EXPECT_LE(shown, play.latest);
			}
			EXPECT_NEAR(play.behind(shown), 0.05 * timesNormal, 1e-9) << timesNormal;
		}
	}

	TEST(PictureTimeTest, NeverGoesBackOrJumpsWhenTheSpeedChanges) {
		Play   play;
		double shown = 0.0;
		for (const double timesNormal : {1.0, 10.0, 3.0, 10.0, 1.0}) {
			for (int frame = 0; frame < 60; ++frame) {
				const double before = std::exchange(shown, play.frame(timesNormal));
				EXPECT_GE(shown, before);
				EXPECT_LE(shown - before, 0.2) << "a frame at 10x is 0.17 s of play";
			}
			EXPECT_NEAR(play.behind(shown), 0.05 * timesNormal, 1e-9);
		}
	}

	TEST(PictureTimeTest, StandsStillInAPauseAndGoesOnFromThere) {
		Play play;
		for (int frame = 0; frame < 60; ++frame) {
			play.frame(10.0);
		}
		const double atPause = play.frame(10.0);
		for (int frame = 0; frame < 60; ++frame) {
			EXPECT_EQ(play.frame(0.0), atPause);
		}
		EXPECT_NEAR(play.frame(10.0), atPause + 10.0 / 60.0, 1e-9);
	}

} // namespace
