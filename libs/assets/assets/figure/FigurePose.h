#pragma once

// A figure's joints at one moment of a clip (docs/technical/rendering/skeleton-figures.md, sections 5.2 and 5.3):
// the clip's channels, the true joints they give, and the joints as drawn under the reach rule.
//
// The figure frame: +x the figure's left, +y its front, +z up, metres. The origin is the ground under the root
// joint; for a lying clip it is the ground under the head's centre, the point a use pose places. A turn is clockwise
// seen from above: turn 0 faces the viewer (+y is down the screen).

#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace assets {

	struct LimbChannels {
		float				 swing = 0.0F;
		float				 bend = 0.0F;
		float				 out = 0.0F;
		std::optional<float> lowerOut; ///< unset: out times the limb's lowerOutShare
		float				 inward = 0.0F;
	};

	inline constexpr size_t kLeftSide = 0;
	inline constexpr size_t kRightSide = 1;

	/// A clip's channel values at one phase: angles in degrees, lengths in metres.
	struct FigureChannels {
		float				 lean = 0.0F;
		float				 sway = 0.0F;
		std::optional<float> rootHeight; ///< unset: the lower foot stands on the ground
		float				 rootForward = 0.0F;
		float				 rootPitch = 0.0F;
		float				 headPitch = 0.0F;
		float				 headRoll = 0.0F;
		float				 headYaw = 0.0F;
		float				 shoulderDrop = 0.0F;
		float				 shoulderForward = 0.0F;
		std::vector<std::array<LimbChannels, 2>> limbs; ///< by limb, then side (kLeftSide, kRightSide)
	};

	/// `clip`'s channels at `phase` (in cycles) for a body of `girth`.
	[[nodiscard]] FigureChannels evaluateClip(const FigureDef& figure, const ClipDef& clip, float phase, float girth);

	/// `channels`, which are `clip`'s, with `posture` laid over them for a body of `girth` (section 4.10): each
	/// channel the posture drives takes the posture's value in place of the clip's. The trunk, head, and shoulder
	/// channels are laid over every clip, and a limb's only over the clip named kStandClip, so a walk keeps its stride and a
	/// worker his hands. A walker's legs hang as they did from a trunk the posture leans, so his feet keep the ground. A
	/// lying clip takes none of it, and neither does the posture's own walk.
	[[nodiscard]] FigureChannels
	layPosture(const FigureDef& figure, const ClipDef& clip, FigureChannels channels, const PostureDef& posture, float girth);

	/// What a pose is fixed to in the world.
	struct FigurePins {
		/// The top of what a lying figure lies on or a seated one sits on, metres above the ground.
		float restTop = 0.0F;
		/// The surface a pinned clip's hands rest on, metres above the ground; unset leaves the arms to the clip.
		std::optional<float> handSurface;
		/// How far in front of the root the hands rest.
		float handForward = 0.46F;
	};

	/// Joints are numbered root, spine top, head, then for each limb and side its mount point and its three bones'
	/// ends.
	inline constexpr size_t kRootJoint = 0;
	inline constexpr size_t kSpineTopJoint = 1;
	inline constexpr size_t kHeadJoint = 2;
	[[nodiscard]] constexpr size_t limbJoint(size_t limb, size_t side, size_t joint) {
		return 3 + (limb * 2 + side) * 4 + joint;
	}

	struct FigurePose {
		std::vector<glm::vec3> honest; ///< the true joints, turned and placed
		std::vector<glm::vec3> joints; ///< as drawn: the reach rule applied (section 5.3)
		glm::vec3			   across{0.0F}; ///< the body's left, front, and up (the spine's), turned
		glm::vec3			   front{0.0F};
		glm::vec3			   up{0.0F};
		std::array<glm::vec3, 3> headAxes{}; ///< the head's left, front, and up, turned
		float				   facing = 0.0F;	///< the head's front toward the viewer: 1 facing, -1 away
		float				   strength = 0.0F; ///< of the face cheats (section 5.6): 1 facing and upright
		float				   away = 0.0F;		///< 1 with the back to the viewer and upright
		float				   rootHeight = 0.0F;
	};

	/// The pose `channels` give `body`, turned by `turnRadians`. `clip` says which pins and reach exceptions apply, and
	/// `steepCheats` how much of the reach rule and the face cheats does (ViewProjection's).
	[[nodiscard]] FigurePose poseFigure(
		const FigureDef&	  figure,
		const FigureBody&	  body,
		const ClipDef&		  clip,
		const FigureChannels& channels,
		const FigurePins&	  pins,
		float				  turnRadians,
		float				  steepCheats = 1.0F
	);

	/// A bone's part between two drawn joints.
	struct FigurePartSpan {
		size_t				  bone = 0;
		glm::vec3			  start{0.0F};
		glm::vec3			  end{0.0F};
		bool				  trunk = false; ///< the torso or the neck
		std::optional<size_t> limb;			 ///< unset for the torso and the neck
		size_t				  side = kLeftSide;
		size_t				  limbBone = 0; ///< which of the limb's three
	};

	inline constexpr size_t kTorsoPart = 0;
	inline constexpr size_t kNeckPart = 1;

	/// The parts of a posed figure in the order they are numbered: the torso, the neck, then each side's limbs, a
	/// limb's three bones in order.
	[[nodiscard]] std::vector<FigurePartSpan> figurePartSpans(const SkeletonDef& skeleton, const FigurePose& pose);

} // namespace assets
