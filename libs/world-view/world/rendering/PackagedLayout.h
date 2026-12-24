#pragma once

#include <assets/placement/EntitySprite.h>
#include <assets/placement/WorldDepthSort.h>
#include <world/coordinates/WorldPoint.h>
#include <world/rendering/ViewFrame.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <string>
#include <vector>

// Packaged furniture on the ground and in a colonist's arms: the item, drawn from its own def at the size that fits,
// standing on the Packaging Crate, a parts item (a pallet with a post at each corner). Both are drawn at one turn as
// the strips of their layouts, as any placed item is (rotatable-placed-items.md). Shared by the dynamic render path,
// the selection hit-test and outline, and the carrier's drawing (skeleton-figures.md 4.11) so they place the same
// thing.
//
// A packaged entity's point is the middle of the south edge of the ground it is given, a box kPackagedGroundWidth
// by kPackagedGroundDepth that drops and other packaged things keep clear of; its crate stands on that box's middle.

namespace worldview {

	inline constexpr const char* kCrateDefName = "PackagingCrate";
	inline constexpr float		 kPackagedGroundWidth = 1.0F;
	inline constexpr float		 kPackagedGroundDepth = 0.75F;
	/// A packaged thing on the ground stands square to the ground's axes: the sim keeps no turn for it.
	inline constexpr uint32_t kGroundCrateTurnQuanta = 0;
	/// The tallest an item stands on its crate, so that a colonist carries it under his chin or close over it.
	inline constexpr float kCrateRoomHeightMeters = 0.9F;
	/// How far inside the crate's posts an item's footprint keeps.
	inline constexpr float kCrateRoomGapMeters = 0.008F;

	/// The middle of a packaged entity's ground, where its crate stands (its parts pivot), along the ground's axes.
	[[nodiscard]] inline glm::vec2 packagedFootprintCenter(glm::vec2 posValue) {
		return {posValue.x, posValue.y - kPackagedGroundDepth * 0.5F};
	}

	/// Where the crate of what is packaged at `standing` stands in the view `seen`, the frame for it.
	[[nodiscard]] inline glm::vec2 crateStands(const ViewFrame& seen, world::WorldPoint standing) {
		return seen.meters(standing) + seen.axes().toView(packagedFootprintCenter({0.0F, 0.0F}));
	}

	/// The thousandths of its size an item `size` (width, depth, height) is drawn at in `room`: its own size when it
	/// fits, else the largest uniform scale at which it does, rounded down. Never more than 1000.
	[[nodiscard]] uint32_t crateFitPermille(glm::vec3 size, glm::vec3 room);

	/// A packaged item on its crate.
	struct CratedItem {
		uint32_t crateTemplate = 0;
		/// The item's parts at the size that fits (AssetRegistry::scaledPartsTemplate); 0 for an item that is not
		/// parts, which is a crate with nothing drawn on it.
		uint32_t itemTemplate = 0;
		uint32_t scalePermille = 1000;
		/// The middle of the item's footprints in its own frame at that size: what stands on the crate's middle.
		glm::vec2 itemMiddle{0.0F};
		/// The crate's ground: half its width and half its depth.
		glm::vec2 halfExtent{0.0F};
		/// The taller of the crate and the item as it stands on it.
		float heightMeters = 0.0F;
	};

	/// Checks the crate and makes every placed item's template at the size it stands on the crate, so none is made,
	/// its drawings read from disk, in the middle of a game. For the game's loading step, once the definitions are in,
	/// on the main thread. Answers what is wrong with the crate def (missing, not a parts def, no footprint), each
	/// logged as an error: with any of them nothing packaged can be drawn. Empty when all is well.
	[[nodiscard]] std::vector<std::string> readyCratedItems();

	/// How `itemDefName` stands on the crate, looked up once a registry generation. An item whose def is missing or
	/// is not a parts def is a bare crate, logged once. Main thread only.
	[[nodiscard]] const CratedItem& cratedItem(const std::string& itemDefName);

	/// Where the item's pivot is when the crate stands at `stands` turned `turnRadians`.
	[[nodiscard]] glm::vec2 cratedItemPosition(const CratedItem& crated, glm::vec2 stands, float turnRadians);

	/// Whether `point` is on the item or its crate as they are drawn with the crate standing at `stands` turned
	/// `turnQuanta`: within either's silhouette there.
	[[nodiscard]] bool cratedUnder(const CratedItem& crated, glm::vec2 stands, uint32_t turnQuanta, glm::vec2 point, float restRadians = 0.0F);

	/// How many records cratedRecords writes at a turn. Asks for the layouts, as cratedRecords does.
	[[nodiscard]] size_t cratedRecordCount(const CratedItem& crated, uint32_t turnQuanta);

	/// Appends the records of a packaged thing whose crate stands at `stands` turned `turnQuanta`: the strips of the
	/// crate's layout and of the item's, each keyed where it stands, in ascending key, which is their draw order: the
	/// deck, then what is further north before what is further south, so the far posts, the item, the near posts.
	/// The layouts are asked of the registry here and are good for this frame only. `spans`, when given, takes each
	/// strip with height as a low solid a figure can stand beside. `restRadians` is what the crate stands turned past
	/// `turnQuanta`, which each record draws turned by (ViewFrame::itemRest).
	void cratedRecords(
		const CratedItem& crated, glm::vec2 stands, uint32_t turnQuanta, std::vector<assets::EntitySprite>& into, std::vector<assets::GroundSpan>* spans,
		float restRadians = 0.0F
	);

} // namespace worldview
