#pragma once

// The slots a garment is drawn on (docs/technical/rendering/garment-slots.md, sections 1 and 2): their names, files,
// templates, and grids, and the map from a place on a template to a point on a posed body.

#include "assets/figure/FigureLoft.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace assets {

	inline constexpr size_t kGarmentSlotCount = 11;

	/// A slot's name as files and <slot name> write it.
	[[nodiscard]] std::string_view slotName(GarmentSlot slot);
	[[nodiscard]] std::optional<GarmentSlot> slotNamed(std::string_view name);
	/// The file one side is drawn in: body-front.svg, left-foot-sole.svg.
	[[nodiscard]] std::string slotFile(GarmentSlot slot, SlotSide side);
	/// The other arm, hand, leg, or foot; none for a slot there is one of.
	[[nodiscard]] std::optional<GarmentSlot> otherSideOf(GarmentSlot slot);
	/// Width and height of the slot's template.
	[[nodiscard]] glm::vec2 slotSize(GarmentSlot slot);
	/// Whether cloth at the slot's top, and at its bottom, closes over a round end (a shoulder, a toe) and has no edge there.
	[[nodiscard]] std::pair<bool, bool> closedEnds(GarmentSlot slot);
	/// The cells one side of a slot is cut into, at one entry of <tessellation>'s clothColumns and clothSteps.
	[[nodiscard]] ClothGrid slotGrid(GarmentSlot slot, int columns, int step);
	/// The cell between a grid's `lines`, its rows or its columns, that a place is in. A place on a line is in the one before it.
	[[nodiscard]] uint16_t cellAt(std::span<const float> lines, float at);

	// Where some of the body is on the templates of `body` and `legs`, whose grids have a row start or end at each from step 1.
	inline constexpr float kBodyHips = 235.0F;
	inline constexpr float kBodyCrotch = 260.0F;
	inline constexpr float kLegsMidThigh = 75.0F;
	inline constexpr float kLegsKnee = 150.0F;
	inline constexpr float kLegsMidShin = 225.0F;
	inline constexpr float kLegsAnkle = 300.0F;

	/// The torso keys `body`'s marks are laid on.
	inline constexpr size_t kBodySlotKeys = 6;
	/// How many keys the figure's torso has.
	[[nodiscard]] size_t spineKeyCount(const FigureDef& figure);

	/// Where a slot's cloth is: on the spine, or on two bones of an arm or a leg, or on a hand's or foot's one.
	struct SlotBones {
		bool				  spine = false;
		size_t				  limb = 0;
		size_t				  side = 0; ///< kLeftSide or kRightSide
		size_t				  firstBone = 0;
		size_t				  boneCount = 1;
		std::array<float, 3>  marks{}; ///< the template's y at each bone's ends
		std::array<float, kBodySlotKeys> spineKeys{}; ///< `body`'s: the fraction each of its marks is at, neck first

		/// The part (SkeletonDef's part numbers) of one of the slot's bones.
		[[nodiscard]] size_t part(const SkeletonDef& skeleton, size_t bone) const {
			return spine ? SkeletonDef::kSpineBone : skeleton.limbPart(limb, side, firstBone + bone);
		}
		/// The fraction along a bone a template's y is at, held to the bone.
		[[nodiscard]] float fraction(size_t bone, float y) const;
		/// The bone a template's y is on; a joint is the end of its first.
		[[nodiscard]] size_t boneAt(float y) const { return boneCount == 2 && y > marks[1] ? 1 : 0; }
	};

	/// None for `legs` and `head`, which lie on no one bone, and for a figure without the limb or the torso's keys.
	[[nodiscard]] std::optional<SlotBones> slotBones(GarmentSlot slot, const SkeletonDef& skeleton, const FigureBody& body);

	/// Round the body: 0 the middle of the front, 1 the wearer's left, 2 the back, 3 the right. Past a side drawing's
	/// edge it runs on into the other's.
	[[nodiscard]] float aroundBody(GarmentSlot slot, SlotSide side, float x, bool mirrored);

	/// How far cloth stands off, linear from its template's top to its bottom.
	struct Looseness {
		float start = 0.0F;
		float end = 0.0F;
	};

	/// One section of a surface cloth lies on: a superellipse whose points are counted by arc length inside each
	/// quarter, so a stripe keeps its width round a square torso.
	class ClothRing {
	  public:
		ClothRing() = default;
		ClothRing(glm::vec3 newCentre, glm::vec3 newAcross, glm::vec3 newFront, glm::vec2 newHalf, float exponent);

		/// The point at `around` (aroundBody).
		[[nodiscard]] glm::vec3 point(float around) const;

	  private:
		static constexpr size_t kQuarterSteps = 24;
		/// A unit superellipse from its front to its side.
		using Quarter = std::array<glm::vec2, kQuarterSteps + 1>;
		[[nodiscard]] static const Quarter& quarterOf(float exponent);

		glm::vec3							centre{0.0F};
		glm::vec3							across{0.0F};
		glm::vec3							front{0.0F};
		glm::vec2							half{0.0F}; ///< across, and front to back
		const Quarter*						quarter = nullptr;
		std::array<float, kQuarterSteps + 1> run{}; ///< arc length from the front to the side, share by share
	};

	template <typename Row>
	struct KeptRow {
		float y = 0.0F;
		Row	  row;
	};

	/// The last few rows a surface was asked for. A grid asks row by row, and each row again at every column.
	template <typename Row>
	class KeptRows {
	  public:
		template <typename Make>
		const Row& at(float y, const Make& make) {
			for (size_t kept = 0; kept < count; ++kept) {
				if (rows[kept].y == y) {
					return rows[kept].row;
				}
			}
			KeptRow<Row>& kept = rows[next];
			next = (next + 1) % rows.size();
			count = std::min(count + 1, rows.size());
			kept = {.y = y, .row = make(y)};
			return kept.row;
		}

	  private:
		std::array<KeptRow<Row>, 6> rows;
		size_t						next = 0;
		size_t						count = 0;
	};

	/// The rings a row's points are a mix of: one, or four near a joint, where the cloth bends as one tube.
	struct RingMix {
		size_t					 count = 0;
		std::array<ClothRing, 4> rings;
		std::array<float, 4>	 weights{};
	};

	/// The surface a slot's cloth lies on, over posed bones.
	class SlotSurface {
	  public:
		/// `specs` are the slot's bones' lofts, with every key a bone has, so cloth has one shape at every level.
		SlotSurface(GarmentSlot newSlot, const SlotBones& newBones, std::span<const LoftSpec> newSpecs, Looseness newLoose);

		/// The point at `around` (aroundBody) and the template's `y`.
		[[nodiscard]] glm::vec3 point(float around, float y);

	  private:
		/// A bone's section at `y`, grown by the cloth's looseness.
		[[nodiscard]] ClothRing ringOn(size_t bone, float y) const;
		[[nodiscard]] RingMix	rowAt(float y) const;

		GarmentSlot			  slot;
		SlotBones			  bones;
		std::vector<LoftSpec> specs;
		Looseness			  loose;
		KeptRows<RingMix>	  rows;
	};

	/// The surface `legs` lies on: a hang's loft, whose three rings are its top, its middle, and its hem. With a
	/// `waist` it leaves the torso there and comes to the loft lower down. The loft's top ring holds the thighs, so it
	/// stands out from the body, and seen from above there would be a gap under the hem of `body`.
	class HangSurface {
	  public:
		/// `newMarks` are the template's y at the three rings of `newSpec`, whose keys have to outlive this.
		HangSurface(const LoftSpec& newSpec, const std::array<float, 3>& newMarks, const std::optional<ClothRing>& newWaist);

		/// The point at `around` (aroundBody) and the template's `y`. Below the hem the cloth goes on straight.
		[[nodiscard]] glm::vec3 point(float around, float y);

	  private:
		LoftSpec				 spec;
		std::array<float, 3>	 marks;
		std::optional<ClothRing> waist;
		float					 topAt; ///< the fraction of `spec` the template's top is at: the waist's, whose loft starts above it
		KeptRows<ClothRing>		 rows;
	};

	/// A garment's skirt as its `body` cloth meets it, and how far down the template of `legs` the bottom of `body` is.
	struct BodySkirt {
		HangSurface surface;
		float		overlap = 0.0F;
	};

	/// Where a place on one side of a slot's template is: on `surface`, but below the hips on the `skirt` of a garment with
	/// one. The trunk draws in there and the skirt goes out, and one drawn edge down both would have a step in it.
	[[nodiscard]] glm::vec3 clothPoint(GarmentSlot slot, SlotSurface& surface, BodySkirt* skirt, SlotSide side, glm::vec2 at, bool mirrored);

} // namespace assets
