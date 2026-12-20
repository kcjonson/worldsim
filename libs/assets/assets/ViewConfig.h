#pragma once

// How things with height are drawn: assets/config/rendering/view.xml (docs/technical/rendering/
// rotatable-placed-items.md, sections 2, 6, 7, 10, and 18). Every length is in metres.

#include <cedar/graphics/Color.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {

	/// Where the view config is, under the config root (assets/config).
	inline constexpr const char* kViewConfigFile = "rendering/view.xml";

	/// One point of the face tone (FaceTone.h): the tone of a side whose outward normal has this plan bearing.
	struct ToneAnchor {
		float bearingDegrees = 0.0F;
		float tone = 0.0F;

		bool operator==(const ToneAnchor&) const = default;
	};

	/// How walls are drawn (docs/technical/rendering/walls-with-height.md, section 3.5): `<walls>` and
	/// `<wallHighlight>`.
	struct WallViewConfig {
		/// The short-wall view's screen metres a metre of height rises.
		float shortLift = 0.0F;
		/// Per side, of the wall's thickness: how much narrower the cap is than the base.
		float taperFraction = 0.0F;
		/// Metres of height to a step of a wall under work: a wall rises and falls in these (walls-with-height 5.6).
		float heightStepMeters = 0.0F;
		/// Screen pixels: the narrowest a face draws, and the narrowest cap kept beside held faces. A wall too thin for
		/// that cap and a held face each side is drawn as a line (walls-with-height 7.5).
		float faceMinimumPixels = 0.0F;
		float capMinimumPixels = 0.0F;
		/// Screen pixels: an opening's notch draws where it is at least this deep at the wall's base
		/// (walls-with-height 7.5).
		float notchMinimumPixels = 0.0F;
		/// A line wall's colour: its material's, this fraction of the way to the outline colour.
		float lineOutlineMix = 0.0F;
		/// At a level that holds no lines (ViewConfig::holdsLines) a standing wall's stroke is at most this fraction of
		/// the wall's width.
		float strokeWallFraction = 0.0F;
		/// Screen densities, pixels a metre, ascending: a wall view is built at each the camera reaches, with the pixel
		/// rules above held at that density (walls-with-height 7.5).
		std::vector<float> detailLevels;
		/// Fractions of the cap's width: the highlight's width and how far its centre is in from the lit edge.
		float highlightWidthFraction = 0.0F;
		float highlightInsetFraction = 0.0F;
		/// Fraction toward white of the highlight over the cap.
		float highlightLighten = 0.0F;

		bool operator==(const WallViewConfig&) const = default;
	};

	/// How built floors are drawn (walls-with-height 17.2): `<floors>`. Every other pixel rule is the walls'.
	struct FloorLook {
		/// Screen pixels: a floor's joints draw at a detail level where its rows are at least this far apart.
		float boardMinimumPixels = 0.0F;

		bool operator==(const FloorLook&) const = default;
	};

	/// How the world darkens at night (docs/design/features/game-clock.md): `<night>`. The sun at the centre of the view
	/// sets the shade: none while it is up, the full shade at or below nightElevationDegrees.
	struct NightLook {
		/// The shade's colour. Its alpha is unused: how much of it shows is the sun's, up to darkestOpacity.
		cedar::Color color;
		/// The shade's opacity at its darkest. Under 1, so the ground and colonists stay readable at night.
		float darkestOpacity = 0.0F;
		/// Degrees, below the horizon: the sun's height where the shade reaches its darkest.
		float nightElevationDegrees = 0.0F;
	};

	struct ViewConfig {
		/// Screen metres a metre of height rises: screenY = y - z * heightRatio.
		float heightRatio = 0.0F;

		/// The one light, degrees clockwise from the top of the screen.
		float lightAzimuthDegrees = 0.0F;

		/// The face tone (section 7): anchors written for the light at toneReferenceAzimuthDegrees, bearings
		/// strictly ascending.
		float					toneReferenceAzimuthDegrees = 0.0F;
		std::vector<ToneAnchor> toneAnchors;

		/// Part outlines (section 6.5).
		cedar::Color outlineColor;
		float			  outlineWidthMeters = 0.0F;
		cedar::Color outlineTopColor; ///< its alpha is topOpacity
		float			  outlineTopWidthMeters = 0.0F;
		/// Screen pixels: the narrowest a line draws at a detail level's density, whatever draws it (a part's, a wall's
		/// or a figure's outline, a line wall, a highlight, a floor's joint).
		float outlineMinimumPixels = 0.0F;
		/// Pixels a metre: a detail level of this density or more holds its outlines at outlineMinimumPixels. Under it
		/// a wall's strokes are capped (walls.strokeWallFraction) and a part's and a figure's are as wide as written.
		float outlineHeldFromPixelsPerMeter = 0.0F;

		/// Item drawings (sections 5 and 6).
		float aspectToleranceRelative = 0.0F;
		float curveToleranceMeters = 0.0F;
		float overflowMeters = 0.0F;
		float faceDetailMinWidthMeters = 0.0F;

		/// Depth strips (section 6.7).
		float depthStripWidthMeters = 0.0F;
		float depthStripRiseMeters = 0.0F;
		float depthStripMergeMeters = 0.0F;

		WallViewConfig walls;
		FloorLook	   floors;
		NightLook	   night;

		/// Half the wider of the two outline strokes as written.
		[[nodiscard]] float outlineHalfWidthMeters() const;

		/// The one rule for the least width of a line (section 6.5), at a detail level of `pixelsPerMeter`. The
		/// narrowest a line draws there, in metres:
		[[nodiscard]] float lineMinimumMeters(float pixelsPerMeter) const;
		/// a line `widthMeters` wide held no narrower than that:
		[[nodiscard]] float heldWidthMeters(float widthMeters, float pixelsPerMeter) const;
		/// whether the level holds its outlines:
		[[nodiscard]] bool holdsLines(float pixelsPerMeter) const;
		/// and the width a part's or a figure's line draws: held at a level that holds, as written at one that does not.
		[[nodiscard]] float lineWidthMeters(float widthMeters, float pixelsPerMeter) const;

		/// How far a part's drawing reaches past its footprint at the widest of a def's `detailLevels`: half the wider
		/// outline stroke as its levels draw it.
		[[nodiscard]] float outlineReachMeters(std::span<const float> detailLevels) const;
	};

	/// What reading a view config file gave: the config, or why there is none.
	struct ViewConfigRead {
		std::optional<ViewConfig> config;
		/// Each names the file, the element and the attribute.
		std::vector<std::string> problems;
	};

	/// Reads `configRoot / file`, naming it as `file` is written in every problem. Touches no running config.
	[[nodiscard]] ViewConfigRead readViewConfig(const std::filesystem::path& configRoot, const std::filesystem::path& file);

	/// One key whose value two configs disagree on, as view.xml writes it ("light azimuthDegrees").
	struct ViewConfigDifference {
		std::string key;
		/// For a key read as definitions load or where depth strips are cut, which a running game takes only at an asset
		/// load (rotatable-placed-items 10), what it acts on; empty for every other key, followed by rebuilding the views.
		std::string atLoadReason;

		[[nodiscard]] bool atLoadOnly() const { return !atLoadReason.empty(); }
	};

	/// Every key `from` and `to` disagree on, in view.xml's order.
	[[nodiscard]] std::vector<ViewConfigDifference> differences(const ViewConfig& from, const ViewConfig& to);

	/// The view config the game runs under. Read with the asset system (loadAssetSystem), and changed while a game runs
	/// by reloadViewConfig. Every config it has run is kept for the life of the program, so a reference config() gave a
	/// build on another thread stays valid after a change: the build finishes on the config it started with, and
	/// whoever wanted it tells a stale result by revision(). A change is a person tuning the file, so what is kept stays
	/// a few hundred bytes.
	class GameViewConfig {
	  public:
		static GameViewConfig& Get();

		/// An asset load's read of `configRoot / file`: its config runs from now on. When the file can't be read or a
		/// value in it is missing, malformed, or out of range, the running config stays (none before the first load) and
		/// problems() says why; false then.
		bool loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file);

		/// An asset load with no file to read: the running config stays, and `problem` is problems()' one reason.
		void reportUnread(const std::string& problem);

		/// Runs `config` from now on, moving revision(), unless it is the running config already. On the main thread
		/// only, with no load running: config() is read anywhere, but only this and loadFromFile change it.
		void run(const ViewConfig& config);

		[[nodiscard]] bool loaded() const { return live.load(std::memory_order_acquire) != nullptr; }

		/// The running config, on any thread; only meaningful while loaded().
		[[nodiscard]] const ViewConfig& config() const;

		/// Moves each time another config starts running.
		[[nodiscard]] uint64_t revision() const { return revisionNumber.load(std::memory_order_acquire); }

		/// What the last load's file got wrong: each names the file, the element and the attribute.
		[[nodiscard]] const std::vector<std::string>& problems() const { return problemList; }

	  private:
		static const ViewConfig kNone;

		std::mutex						 keptMutex;
		std::deque<ViewConfig>			 kept; // every config run, the running one last; a deque keeps their addresses
		std::atomic<const ViewConfig*>	 live{nullptr};
		std::atomic<uint64_t>			 revisionNumber{0};
		std::vector<std::string>		 problemList;
	};

} // namespace assets
