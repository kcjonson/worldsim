#pragma once

// A skeleton figure's data as its files give it (docs/technical/rendering/skeleton-figures.md, section 4): the
// skeleton, the body rules, the clips, the face, the hair, and a garment. Lengths are metres and angles degrees, as
// written; nothing here depends on a body or a pose.

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace assets {

	// ─── Level of detail (section 5.13) ──────────────────────────────────────────────────────────────────

	// A node's `lod` is SVG's data-lod and Lua's path:setLod (docs/technical/ground-textures.md, "LOD"): a screen
	// density in pixels a metre, 0 or more. The node is drawn at a detail level whose density is at least it; a node
	// under a tagged node takes the larger of the two; one with none is 0 and always drawn.

	[[nodiscard]] constexpr bool drawnAt(float lod, float pixelsPerMeter) {
		return lod <= pixelsPerMeter;
	}

	// ─── Body values (section 4.4) ───────────────────────────────────────────────────────────────────────

	/// A length as a section or the skeleton writes it: a number, a name, `name*factor`, `name+constant`,
	/// `name-constant`, `name*factor+constant`, or `mix(first,second,share)`.
	struct BodyTerm {
		std::string name;			 ///< empty: `constant` alone
		float		constant = 0.0F; ///< the number, when no name is written
		float		factor = 1.0F;
		float		offset = 0.0F;
		std::string mixWith; ///< set: `name` mixed toward this one by `mixShare`
		float		mixShare = 0.0F;
	};

	enum class BodyScale : uint8_t { None, Limb, Trunk };

	/// A term plus so much a unit of girth, muscle, and chest, times a named scale.
	struct BodyNumber {
		BodyTerm  term;
		float	  girth = 0.0F;
		float	  muscle = 0.0F;
		float	  chest = 0.0F;
		BodyScale scale = BodyScale::None;
	};

	enum class BodyTrait : uint8_t { Girth, Muscle, Chest };

	/// A named width, radius, or depth other values refer to: a sum, or a mix between two earlier names by a trait.
	struct NamedBodyValue {
		std::string name;
		BodyNumber	sum;
		/// Set for `between="first second"`: lerp(min * low, max * high, the trait).
		std::optional<std::array<std::string, 2>> between;
		float									  low = 1.0F;
		float									  high = 1.0F;
		BodyTrait								  by = BodyTrait::Girth;
	};

	/// One cross-section of a part: where along the bone, its half-width across the figure, its half-depth front to
	/// back, and how far its centre is shifted toward the front.
	struct SectionKeyDef {
		float at = 0.0F;
		/// Set: placed at this share of the spine in place of `at` (a spine part, which starts below the root).
		std::optional<float> spineShare;
		BodyNumber			 width;
		BodyNumber			 depth;
		BodyNumber			 forward;
		/// A part's first and last keys carry none, so every level lofts the whole bone.
		float lod = 0.0F;
	};

	struct BodyPartDef {
		std::string				   bone;
		float					   exponent = 2.0F;
		bool					   roundStart = false;
		bool					   roundEnd = false;
		float					   rimLod = 0.0F; ///< its dark rim
		float					   toneLod = 0.0F; ///< its lit tone over the shaded one
		std::vector<SectionKeyDef> keys;
	};

	/// How every body is restyled at once (section 4.3).
	struct BodyProportions {
		float referenceHeight = 1.7F;
		float thighLength = 1.0F;
		float shinLength = 1.0F;
		float armLength = 1.0F;
		float limbThickness = 1.0F;
		float trunkDepth = 1.0F;
		float shoulderWidth = 1.0F;
		float hipWidth = 1.0F;
		float headSize = 1.0F;
		float reach = 1.0F;
	};

	enum class Beard : uint8_t { None, Stubble, Full };
	/// As a body file, the dev API, and the colonists view write a beard, in the enum's order.
	inline constexpr std::array<std::string_view, 3> kBeardNames = {"none", "stubble", "full"};

	/// The numbers that describe one person (section 4.3).
	struct BodyParameters {
		float		 height = 0.0F;
		float		 legs = 0.0F;
		float		 shoulders = 0.0F;
		float		 hips = 0.0F;
		float		 girth = 0.0F;
		float		 muscle = 0.0F;
		float		 chest = 0.0F;
		float		 head = 1.0F;
		cedar::Color skin;
		std::string	 hairStyle;
		cedar::Color hairColor;
		Beard		 beard = Beard::None;
	};

	/// What one body parameter is drawn from: `from + u^power * (to - from)` for an even draw u, plus so much a unit
	/// of the girth and the muscle drawn before it.
	struct BodyRange {
		float from = 0.0F;
		float to = 0.0F;
		float power = 1.0F;
		float girth = 0.0F;
		float muscle = 0.0F;
	};

	/// The ranges a person is rolled from (section 4.3).
	struct BodyRanges {
		BodyRange height;
		BodyRange legs;
		BodyRange shoulders;
		BodyRange hips;
		BodyRange girth;
		BodyRange muscle;
		BodyRange chest;
		BodyRange head;

		/// The least and the most a draw from `range`, one of these, can give, over the girths and muscles these give.
		[[nodiscard]] float least(const BodyRange& range) const {
			return range.from + std::min(range.girth * girth.from, range.girth * girth.to) + std::min(range.muscle * muscle.from, range.muscle * muscle.to);
		}
		[[nodiscard]] float most(const BodyRange& range) const {
			return range.to + std::max(range.girth * girth.from, range.girth * girth.to) + std::max(range.muscle * muscle.from, range.muscle * muscle.to);
		}
	};

	struct BodyDef {
		BodyProportions				proportions;
		BodyParameters				base; ///< the body a figure has when nothing rolled one
		BodyRanges					ranges;
		std::vector<cedar::Color>	skins; ///< the skin palette a roll picks from
		std::vector<cedar::Color>	hairColors;
		std::vector<NamedBodyValue> named; ///< in the order written; a value reads only names before it
		std::vector<BodyPartDef>	parts;
		float						headRimLod = 0.0F;
		float						headToneLod = 0.0F; ///< the head's and its lumps' shadow crescent
	};

	// ─── Skeleton (section 4.2) ──────────────────────────────────────────────────────────────────────────

	enum class LimbBend : uint8_t { Back, Forward };
	enum class BoneEnd : uint8_t { Bend, Foot, Straight };

	struct SkeletonBoneDef {
		std::string name;
		std::string length; ///< a body length's name
		std::string toJoint;
		BoneEnd		end = BoneEnd::Bend;
		float		along = 0.0F; ///< a foot's end is this much further along the bone before it
		float		eyeLevelOut = 0.0F; ///< degrees a foot turns out seen at eye level, where one pointing at the viewer is a disc
		/// The radius round the joint this bone starts at, inside which a same-coloured neighbour hides the rim
		/// between them (section 5.7).
		BodyTerm seam;
		float	 seamLod = 0.0F;
	};

	/// A mount point on the spine and three bones, on both sides.
	struct SkeletonLimbDef {
		std::string					   name;
		std::string					   joint; ///< the mount point's joint
		std::string					   mount; ///< the root joint or the spine's top
		std::string					   across; ///< a body length's name: how far to the side the mount point is
		float						   up = 0.0F;
		std::optional<float>		   eyeLevelUp; ///< `up` seen at eye level; unset is the same
		LimbBend					   bend = LimbBend::Back;
		float						   lowerOutShare = 0.0F;
		std::array<SkeletonBoneDef, 3> bones;
	};

	struct SkeletonDef {
		std::string rootJoint;
		float		footClearance = 0.0F;

		std::string spineBone;
		std::string spineTopJoint;
		std::string spineLength;
		float		spineBelow = 0.0F; ///< how far the spine's part runs below the root joint

		std::string headJoint;
		std::string neckBone;
		std::string neckLength;
		float		neckPartTo = 1.0F; ///< where along the neck bone its part stops
		glm::vec3	headRadii{0.0F}; ///< across, front to back, up, before the body's head scale

		std::vector<SkeletonLimbDef> limbs;

		/// Bones are numbered spine, neck, then each limb's three in order; a limb's two sides share a bone.
		static constexpr size_t kSpineBone = 0;
		static constexpr size_t kNeckBone = 1;
		[[nodiscard]] size_t	boneCount() const { return 2 + limbs.size() * 3; }
		[[nodiscard]] static constexpr size_t limbBone(size_t limb, size_t bone) { return 2 + limb * 3 + bone; }
		/// Parts are numbered spine, neck, then each side's limbs, a limb's three bones in order: the spine's and the
		/// neck's part numbers are their bones'.
		[[nodiscard]] size_t				  partCount() const { return 2 + limbs.size() * 6; }
		[[nodiscard]] size_t				  limbPart(size_t limb, size_t side, size_t bone) const { return 2 + (side * limbs.size() + limb) * 3 + bone; }
		[[nodiscard]] size_t				  partBone(size_t part) const { return part < 2 ? part : 2 + (part - 2) % (limbs.size() * 3); }
		[[nodiscard]] std::optional<size_t>	  boneIndex(std::string_view name) const {
			  if (name == spineBone) {
				  return kSpineBone;
			  }
			  if (name == neckBone) {
				  return kNeckBone;
			  }
			  for (size_t limb = 0; limb < limbs.size(); ++limb) {
				  for (size_t bone = 0; bone < 3; ++bone) {
					  if (limbs[limb].bones[bone].name == name) {
						  return limbBone(limb, bone);
					  }
				  }
			  }
			  return std::nullopt;
		}
		[[nodiscard]] std::optional<size_t> limbIndex(std::string_view name) const {
			for (size_t limb = 0; limb < limbs.size(); ++limb) {
				if (limbs[limb].name == name) {
					return limb;
				}
			}
			return std::nullopt;
		}
	};

	// ─── Clips (section 4.9) ─────────────────────────────────────────────────────────────────────────────

	enum class FigureChannel : uint8_t {
		Lean,
		Sway,
		RootHeight,
		RootForward,
		RootPitch,
		HeadPitch,
		HeadRoll,
		HeadYaw,
		ShoulderDrop,
		ShoulderForward,
		LimbSwing,
		LimbBend,
		LimbOut,
		LimbLowerOut,
		LimbInward
	};

	[[nodiscard]] constexpr bool isLimbChannel(FigureChannel channel) {
		return channel >= FigureChannel::LimbSwing;
	}

	enum class ClipWave : uint8_t { None, Sine, Triangle, HalfSine };
	enum class DriveSide : uint8_t { Both, Left, Right, Alternate };

	/// value = offset + amp * wave(freq * phase + phase offset) + perGirth * girth; drives on one channel add.
	struct ClipDrive {
		FigureChannel channel = FigureChannel::Lean;
		uint8_t		  limb = 0; ///< for a limb channel
		DriveSide	  side = DriveSide::Both;
		float		  offset = 0.0F;
		ClipWave	  wave = ClipWave::None;
		float		  amp = 0.0F;
		float		  freq = 1.0F;
		float		  phase = 0.0F;
		float		  power = 1.0F; ///< a halfsine is raised to it
		float		  perGirth = 0.0F;
	};

	/// What a clip does with the hands: the clip's own angles, solved to a surface (Pinned), or held under something
	/// carried in both arms (Holding), where the clip's angles stand and the arms are drawn at their true reach.
	enum class ClipHands : uint8_t { Free, Pinned, Holding };

	/// The clip every figure has: the pose of a figure doing nothing, and the one a posture's limb drives are laid over.
	inline constexpr std::string_view kStandClip = "stand";

	struct ClipDef {
		std::string name;
		float		period = 0.0F; ///< seconds a cycle; 0 for a clip paced by distance
		float		stride = 0.0F; ///< leg lengths (the first limb's two long bones) a cycle; 0 for a clip paced by time
		bool		lying = false;
		bool		seated = false; ///< the root sits on what the figure rests on, and the legs are solved to the ground
		ClipHands	hands = ClipHands::Free;
		std::string expression; ///< the face the clip forces; empty for none
		std::vector<ClipDrive> drives;
	};

	/// A mood's stance (section 4.10): drives laid over whatever clip plays, each replacing the clip's own value on
	/// its channel. The trunk, head, and shoulder drives hold over every clip but `walk`; a limb's only while the
	/// figure stands.
	struct PostureDef {
		std::string			   name;
		std::string			   walk; ///< the clip it walks by in place of `walk`, played whole; empty for `walk`
		std::string			   expression; ///< the face that goes with it; empty for the clip's own or content
		std::vector<ClipDrive> drives;
	};

	/// One row of a figure's <postures> table: what the sim has to say of a creature for the row to match, and the
	/// posture it then holds. An unset condition matches anything; the first row that matches wins.
	struct PostureRuleDef {
		std::optional<bool> asleep;
		std::optional<bool> episode;
		std::string			band;	 ///< a mood band's name; empty for any
		std::string			feeling; ///< a thought that felt this landed no more than withinGameMinutes ago; empty for any
		float				withinGameMinutes = 0.0F;
		std::string			posture; ///< empty for none: the clip alone
	};

	// ─── Face (section 4.6) ──────────────────────────────────────────────────────────────────────────────

	enum class EyeShape : uint8_t { Open, Closed, Happy, Lidded, Angry, Shut };
	/// As <expression eye> writes them, in the enum's order.
	inline constexpr std::array<std::string_view, 6> kEyeShapeNames = {"open", "closed", "happy", "lidded", "angry", "shut"};
	enum class MouthShape : uint8_t { Smile, Small, Open, Flat, Frown, Grimace };
	inline constexpr std::array<std::string_view, 6> kMouthShapeNames = {"smile", "small", "open", "flat", "frown", "grimace"};

	struct ExpressionDef {
		std::string			 name;
		EyeShape			 eye = EyeShape::Open;
		std::array<float, 3> brow{}; ///< inner, middle, outer elevation
		MouthShape			 mouth = MouthShape::Smile;
		float				 blush = 0.0F;
	};

	/// What a face is painted from, each with a `lod` of its own (<feature name lod>).
	enum class FaceFeature : uint8_t { Blush, EyeWhite, Iris, Glint, Lash, Brow, Mouth, Nose, Ears };
	inline constexpr size_t kFaceFeatureCount = 9;
	inline constexpr std::array<std::string_view, kFaceFeatureCount> kFaceFeatureNames = {"blush", "eyeWhite", "iris", "glint", "lash",
																			   "brow",	 "mouth",	 "nose", "ears"};

	struct FaceDef {
		float					   featureScale = 1.0F;
		float					   lift = 0.0F;
		float					   tip = 0.0F;
		float					   fringe = 0.0F;
		/// Where a hair edge across the forehead goes seen at eye level: clear of the brows, and not over the crown.
		/// Unset leaves it where the style has it.
		std::optional<float>	   eyeLevelFringe;
		cedar::Color			   whiteColor;
		cedar::Color			   irisColor;
		cedar::Color			   blushColor;
		cedar::Color			   mouthColor;
		std::array<float, kFaceFeatureCount> featureLod{};
		std::vector<ExpressionDef> expressions;

		[[nodiscard]] bool draws(FaceFeature feature, float pixelsPerMeter) const {
			return drawnAt(featureLod[static_cast<size_t>(feature)], pixelsPerMeter);
		}

		[[nodiscard]] const ExpressionDef* expression(std::string_view name) const {
			for (const ExpressionDef& candidate : expressions) {
				if (candidate.name == name) {
					return &candidate;
				}
			}
			return nullptr;
		}
	};

	// ─── Hair (section 4.5) ──────────────────────────────────────────────────────────────────────────────

	/// A cover's lower edge: its elevation by bearing folded to 0 to 180, rows ascending in bearing.
	struct HairEdgeDef {
		std::string			   name;
		std::vector<glm::vec2> rows; ///< bearing, low
	};

	struct HairMassDef {
		float	  bearing = 0.0F;
		float	  elevation = 0.0F;
		float	  reach = 1.0F;
		glm::vec3 radii{0.0F}; ///< across, front, up, before the body's head scale
		glm::vec3 eyeLevelRadii{0.0F}; ///< seen at eye level, where one behind the head shows past it at the sides alone
		float	  lod = 0.0F;
		bool	  blend = false; ///< it runs into the hair on the skull: no rim where it lies over the head
	};

	/// The strand lines drawn on a cover: toward the crown from all round, from a side parting, from a centre
	/// parting, or round a whorl at the back.
	enum class HairMarks : uint8_t { None, Radial, Side, Centre, Whorl };
	/// As <marks kind> writes them, in the enum's order after None.
	inline constexpr std::array<std::string_view, 4> kHairMarkNames = {"radial", "side", "centre", "whorl"};

	/// One cross-section of a fall: half-width and half-depth before the body's head scale.
	struct HairFallKeyDef {
		float at = 0.0F;
		float width = 0.0F;
		float depth = 0.0F;
	};

	/// Hair hanging down the back from the skull: a loft that ends `length` below the head joint, on the back.
	struct HairFallDef {
		float						length = 0.0F;
		float						lod = 0.0F;
		std::vector<HairFallKeyDef> keys;
	};

	struct HairStyleDef {
		std::string				 name;
		std::string				 label;
		std::optional<size_t>	 edge; ///< <cover edge>, into the hair's edges; none paints no cover
		float					 coverLod = 0.0F;
		float					 coverHairShare = 1.0F; ///< <cover skinTint>: the cover is the skin mixed this far toward the hair
		float					 partDrop = 0.0F; ///< <cover partDrop>: degrees the edge is lower on the head's left and higher on its right
		float					 weight = 1.0F; ///< among the styles a body is rolled from; 0 is never rolled
		bool					 beard = true; ///< a rolled body with this style may have a beard
		std::optional<HairFallDef> fall;
		bool					 shadow = false; ///< <shadow>: the cover's shadow on the forehead
		float					 shadowLod = 0.0F;
		bool					 edgeLine = false; ///< <edgeLine>: the dark line along the cover's edge
		float					 edgeLineLod = 0.0F;
		bool					 ears = false;
		HairMarks				 marks = HairMarks::None;
		float					 marksLod = 0.0F;
		bool					 shine = false;
		float					 shineLod = 0.0F;
		std::vector<HairMassDef> masses;
	};

	/// A beard's shape on the face: a band from `top` at the cheeks down by `drop` at the chin, `halfWidth` of bearing
	/// either side, in the skin mixed `hairShare` toward the hair.
	struct BeardDef {
		float					 halfWidth = 0.0F;
		float					 top = 0.0F;
		float					 dip = 0.0F;   ///< how far the upper edge drops at the middle, under the mouth
		float					 eyeLevelDip = 0.0F; ///< so much more seen at eye level, where an edge at one elevation is a straight line
		float					 drop = 0.0F;
		float					 taper = 0.0F; ///< how much narrower it is at the chin, as a share
		float					 hairShare = 1.0F;
		float					 lod = 0.0F;
		std::vector<HairMassDef> masses; ///< hung under the chin, drawn behind the head, and not at eye level
	};

	/// <beards>: how often a rolled body has one, and the two a body can have.
	struct BeardsDef {
		float	 chance = 0.0F;	   ///< of a beard, for a style that allows one
		float	 fullShare = 0.0F; ///< of the bearded, those with a full beard; the rest have stubble
		BeardDef stubble;
		BeardDef full;
	};

	struct HairDef {
		std::vector<HairEdgeDef>  edges;
		std::vector<HairStyleDef> styles;
		BeardsDef				  beards;

		[[nodiscard]] const HairStyleDef* style(std::string_view name) const {
			for (const HairStyleDef& candidate : styles) {
				if (candidate.name == name) {
					return &candidate;
				}
			}
			return nullptr;
		}
	};

	// ─── Garments and outfits (sections 4.7 and 4.8) ─────────────────────────────────────────────────────

	enum class DecalKind : uint8_t { Line, Patch, Ring };
	enum class DecalColorSource : uint8_t { Garment, Skin, Fixed };

	/// A mark on a piece, placed by (fraction along the bone, bearing round it in degrees: 0 the front, positive
	/// toward the figure's left).
	struct GarmentDecalDef {
		DecalKind			   kind = DecalKind::Line;
		DecalColorSource	   colorSource = DecalColorSource::Garment;
		size_t				   garmentColor = 0; ///< into the garment's colours
		cedar::Color		   fixedColor;
		float				   width = 0.0F;
		bool				   rim = false;
		float				   ringAt = 0.0F;
		std::vector<glm::vec2> points; ///< fraction, bearing
		float				   lod = 0.0F; ///< the larger of its own and its piece's
	};

	/// A layer on one bone's part between two fractions, standing off the body.
	struct GarmentPieceDef {
		std::string					 bone;
		float						 from = 0.0F;
		float						 to = 1.0F;
		float						 standOffStart = 0.0F;
		float						 standOffEnd = 0.0F;
		size_t						 color = 0; ///< into the garment's colours
		int							 over = 0;
		float						 lod = 0.0F;
		std::vector<GarmentDecalDef> decals;
	};

	/// A piece that hangs from a joint over both of the limbs mounted there: a coat's skirt.
	struct GarmentHangDef {
		std::string					 from; ///< the figure's root joint
		float						 hem = 1.0F; ///< where it ends, in lengths of the limb's first bone; past 1 it runs on down the second
		float						 standOff = 0.0F;
		float						 flare = 1.0F; ///< how much wider the hem is than the limbs it holds
		size_t						 color = 0;
		float						 lod = 0.0F;
		std::vector<GarmentDecalDef> decals; ///< by fraction along the hang and bearing round it
	};

	/// An ellipsoid at a bone's start joint: a pauldron.
	struct GarmentCapDef {
		std::string bone;
		glm::vec3	radii{0.0F}; ///< across, front, up
		glm::vec3	shift{0.0F}; ///< out to the side, front, up
		size_t		color = 0;
		float		lod = 0.0F;
	};

	/// A box-like loft on the back of a trunk bone.
	struct GarmentPackDef {
		std::string bone;
		float		from = 0.0F;
		float		to = 1.0F;
		float		halfWidth = 0.0F;
		float		halfDepth = 0.0F;
		size_t		color = 0;
		size_t		trim = 0;		///< its end cap, ring, and the line down its back
		float		squareness = 0.0F; ///< its cross-section's exponent: 2 an ellipse, more a squarer box
		float		capTone = 0.0F;	   ///< its far end is its trim colour times this
		float		lod = 0.0F;
		float		trimLod = 0.0F; ///< the ring and the line
		bool		ring = false;	///< <ring>: a band round it
		float		ringAt = 0.0F;	///< where along it, 0 its start and 1 its end
		float		ringWidth = 0.0F;
		bool		backLine = false; ///< <backLine>: a line down its back
		float		backLineFrom = 0.0F; ///< along it, as the ring's
		float		backLineTo = 0.0F;
		float		backLineWidth = 0.0F;
	};

	/// Marks drawn over whatever a bone's part shows: a pack's straps over a shirt.
	struct GarmentShellDef {
		std::string					 bone;
		float						 from = 0.0F;
		float						 to = 1.0F;
		float						 standOff = 0.0F;
		float						 lod = 0.0F;
		std::vector<GarmentDecalDef> decals;
	};

	/// A helmet: the head's cover in this garment's colour along one of the figure's hair edges, in place of the hair's.
	struct GarmentCoverDef {
		std::string edge;		  ///< a hair edge's name
		float		scale = 1.0F; ///< the head's ellipsoid under it, times this
		size_t		color = 0;
		size_t		trim = 0;
		float		lod = 0.0F;
		bool		edgeLine = false; ///< <edgeLine>: the rim along its edge, with a trim line on it
		float		edgeLineLod = 0.0F;
		float		edgeLineWidth = 0.0F;
		float		edgeLineTrimWidth = 0.0F;
		bool		ridge = false; ///< <ridge>: from the brow over the crown to the nape
		float		ridgeLod = 0.0F;
		float		ridgeWidth = 0.0F;
		float		ridgeTone = 0.0F; ///< the cover's colour times this
		float		ridgeTo = 0.0F;	  ///< the elevation at the back of the head it runs down to, degrees
		bool		nasal = false; ///< <nasal>: a bar down from the edge over the nose
		float		nasalLod = 0.0F;
		float		nasalDrop = 0.0F; ///< how far below the edge it ends, degrees
		float		nasalWidth = 0.0F;
		float		nasalTrimWidth = 0.0F;
	};

	/// One of a garment's colours. `main` is the first, and is what the garment is made of: it has neither a value nor
	/// a shade here (wornGarment, FigureLoft.h).
	struct GarmentColorDef {
		std::string			 name;
		cedar::Color		 value; ///< a fixed colour's
		std::optional<float> shade; ///< set for one that is main this many times as light
	};

	[[nodiscard]] inline std::optional<size_t> colorIndex(std::span<const GarmentColorDef> colors, std::string_view name) {
		const auto found = std::ranges::find(colors, name, &GarmentColorDef::name);
		return found == colors.end() ? std::nullopt : std::optional(static_cast<size_t>(found - colors.begin()));
	}

	// ─── Garments drawn on slots (docs/technical/rendering/garment-slots.md) ─────────────────────────────

	enum class GarmentSlot : uint8_t { Head, Body, Legs, LeftArm, RightArm, LeftHand, RightHand, LeftLeg, RightLeg, LeftFoot, RightFoot };
	/// Which of a slot's two drawings: a foot's front is its top and its back its sole.
	enum class SlotSide : uint8_t { Front, Back };

	/// The cells one side of a slot is cut into: the lines between them, in template units.
	struct ClothGrid {
		std::vector<float> columns;
		std::vector<float> rows;

		[[nodiscard]] size_t columnCount() const { return columns.size() - 1; }
		[[nodiscard]] size_t rowCount() const { return rows.size() - 1; }
		[[nodiscard]] size_t cell(size_t row, size_t column) const { return row * columnCount() + column; }
		[[nodiscard]] bool	 operator==(const ClothGrid&) const = default;
	};

	struct ClothColor {
		std::optional<size_t> garmentColor; ///< of the garment's colours; none for a paint left as drawn
		cedar::Color		  fixed;
	};

	struct ClothShape {
		ClothColor color;
		bool	   big = false; ///< outlined; the rest are marks
		bool	   stroke = false; ///< a line's band, whose pieces can lie over each other
	};

	/// A convex piece of one shape inside one cell.
	struct ClothPiece {
		std::vector<glm::vec2> ring; ///< template units
		uint32_t			   shape = 0;
		uint16_t			   row = 0;
		uint16_t			   column = 0;
		bool				   atEdge = false; ///< its shape doesn't fill the cell and those over and under it
	};

	/// A run of a big shape's own drawn edge, to be drawn as a line: none of it along a seam or the grid.
	struct ClothLine {
		struct Point {
			glm::vec2 at{0.0F}; ///< template units
			uint16_t  row = 0;	///< the cell the run is in from here to its next point
			uint16_t  column = 0;
		};
		std::vector<Point> points;
	};

	struct ClothSide {
		std::vector<ClothShape> shapes; ///< in painting order
		std::vector<ClothPiece> pieces; ///< by shape
		std::vector<ClothLine>	lines;
		std::vector<uint8_t>	full;	///< by cell: one shape fills it
		std::vector<uint8_t>	topCrossed;	   ///< by row: cloth runs from seam to seam along its top
		std::vector<uint8_t>	bottomCrossed; ///< and along its bottom
	};

	/// A slot's drawings cut for one detail level.
	struct ClothCut {
		ClothGrid				 grid;
		std::array<ClothSide, 2> sides; ///< by SlotSide
		bool					 closed = false; ///< closedRound, down to the slot's drawnTo
	};

	/// The cells of a cut whose cloth is not drawn, by side and then as ClothSide::full.
	using CoveredCells = std::array<std::vector<uint8_t>, 2>;

	/// A drawing as its file holds it: it is cut again when the figure it fits is loaded again (cutGarments).
	struct SlotDrawing {
		std::string file; ///< its name, for a message
		std::string svg;
		float		drawnFrom = 0.0F; ///< the template's y its cloth runs between
		float		drawnTo = 0.0F;
	};

	/// One slot a garment is drawn on (<slot>, or a slot's drawings with no row).
	struct GarmentSlotDef {
		GarmentSlot								 slot = GarmentSlot::Body;
		float									 looseStart = 0.0F; ///< metres off the body at the template's top
		float									 looseEnd = 0.0F;	///< and at its bottom
		std::optional<GarmentSlot>				 mirrorOf;			///< this side is that one, mirrored
		bool									 plainBack = false;
		std::array<std::optional<SlotDrawing>, 2> drawings; ///< by SlotSide; none on a mirrored slot
		float									 drawnFrom = 0.0F; ///< of its two drawings together
		float									 drawnTo = 0.0F;
		std::vector<std::shared_ptr<const ClothCut>> cuts; ///< by detail level
	};

	/// What a garment is worn in, each holding one garment (docs/design/game-systems/colonists/clothing/slots.md), in the
	/// order they are drawn: innermost first. Not where its cloth is drawn, which is GarmentSlot.
	enum class ClothingSlot : uint8_t { Underwear, Tops, Bottoms, Footwear, Midlayer, Belt, Outerwear, Hands, Neck, Face, Eyes, Head };
	/// As <garment wornIn> writes them, in the enum's order.
	inline constexpr std::array<std::string_view, 12> kClothingSlotNames = {
		"Underwear", "Tops", "Bottoms", "Footwear", "Midlayer", "Belt", "Outerwear", "Hands", "Neck", "Face", "Eyes", "Head"
	};

	/// How much of one thing a garment holds off (<garment> <effect>): warmth, in degrees Celsius.
	struct GarmentEffectDef {
		std::string name;
		float		value = 0.0F; ///< in a garment whose material doesn't change it (ItemProperties::effectFactors)
	};

	struct GarmentDef {
		std::string					 fits; ///< the figure def it is cut for
		std::vector<ClothingSlot>	 wornIn; ///< each once, the first saying what it lies over; none for one worn only on the back
		bool						 onBack = false; ///< it takes up the back, which holds one thing and is no slot
		bool						 armour = false;
		bool						 everyday = true; ///< somebody would wear it with nothing asking for it: not a nightshirt
		std::vector<std::string>	 type; ///< the branches it is under in the tree of types, broadest first (GarmentTypes.h)
		std::string					 materialGroup; ///< the item group of what it is made of: cloth, leather
		std::vector<GarmentEffectDef> effects; ///< each name once; one it doesn't have is one it doesn't help with
		std::vector<GarmentColorDef> colors; ///< `main` first
		std::vector<GarmentPieceDef> pieces;
		std::vector<GarmentHangDef>	 hangs;
		std::vector<GarmentCapDef>	 caps;
		std::vector<GarmentPackDef>	 packs;
		std::vector<GarmentShellDef> shells;
		std::optional<GarmentCoverDef> cover;
		std::vector<GarmentSlotDef>	 slots; ///< those with cloth, in GarmentSlot's order

		/// Whether it stays on a figure playing `clip`: a pack is put by to lie down and to sit, since its wearer would
		/// be on it, and armour to lie down.
		[[nodiscard]] bool wornDuring(const ClipDef& clip) const {
			return !(armour && clip.lying) && (packs.empty() || !(clip.lying || clip.seated));
		}

		[[nodiscard]] std::optional<size_t> colorIndex(std::string_view name) const { return assets::colorIndex(colors, name); }
	};

	struct OutfitWearDef {
		std::string garment;  ///< a garment def's name
		std::string material; ///< the item it is made of; empty for one the outfit doesn't say (usualMaterial, FigureLook.h)
	};

	/// Garments that can be worn together, in any order: their slots say what lies over what.
	struct OutfitDef {
		std::string				   name;
		std::vector<OutfitWearDef> wears;
	};

	/// One of the outfits a figure may start in, and how often against the others.
	struct WardrobeStartDef {
		std::string outfit;
		float		weight = 1.0F;
	};

	/// The items a garment may be made of when a figure is dressed at its start.
	struct WardrobeMaterialsDef {
		std::string				 garment;
		std::vector<std::string> values;
	};

	/// What a figure is dressed from when it is made (<wardrobe>): empty for a figure that always starts in its first outfit.
	struct WardrobeDef {
		std::vector<WardrobeStartDef>	  starts;
		std::vector<WardrobeMaterialsDef> materials;
	};

	// ─── The figure ──────────────────────────────────────────────────────────────────────────────────────

	/// How finely each detail level is cut, one entry a level of the def's <detailLevels> (<tessellation>).
	struct FigureTessellation {
		std::vector<int> ringPoints;	///< points round a part's cross-section
		std::vector<int> roundEndRings; ///< rings closing a rounded end; 0 leaves it cut square
		std::vector<int> midStations;	///< stations added between two neighbouring section keys
		std::vector<int> lumpPoints;	///< points round the head's and a lump's outline
		std::vector<int> coverColumns;	///< columns round the head a hair cover is cut into
		std::vector<int> coverRows;		///< rows from the cover's edge to the crown
		std::vector<int> clothColumns;	///< cells across one side of a slot
		std::vector<int> clothSteps;	///< a slot's rows: 0 its joints, 1 every mark and bend, 2 those halved
		std::vector<float> clothCurve;	///< template units a drawing's flattened curve may stray
	};

	struct FigureDef {
		/// The def's <detailLevels>: the screen densities (px/m, ascending) a figure's mesh is cut for.
		std::vector<float> detailLevels;
		FigureTessellation tessellation;
		SkeletonDef			   skeleton;
		BodyDef				   body;
		std::vector<ClipDef>   clips;
		std::vector<PostureDef> postures; ///< the clips file's <posture>s
		/// The def's <postures> table; empty for a figure that holds none.
		std::vector<PostureRuleDef> postureRules;
		FaceDef				   face;
		HairDef				   hair;
		float				   shade = 1.0F; ///< a lofted part's shaded tone, of its colour
		std::vector<OutfitDef> outfits;
		WardrobeDef			   wardrobe;

		[[nodiscard]] const ClipDef* clip(std::string_view name) const {
			for (const ClipDef& candidate : clips) {
				if (candidate.name == name) {
					return &candidate;
				}
			}
			return nullptr;
		}
		[[nodiscard]] const PostureDef* posture(std::string_view name) const {
			for (const PostureDef& candidate : postures) {
				if (candidate.name == name) {
					return &candidate;
				}
			}
			return nullptr;
		}
		[[nodiscard]] const OutfitDef* outfit(std::string_view name) const {
			for (const OutfitDef& candidate : outfits) {
				if (candidate.name == name) {
					return &candidate;
				}
			}
			return nullptr;
		}
	};

} // namespace assets
