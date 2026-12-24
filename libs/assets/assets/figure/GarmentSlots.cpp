#include "assets/figure/GarmentSlots.h"

#include "assets/figure/FigurePose.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace assets {

	namespace {

		/// The template's marks along a body: the torso's keys, the last first.
		constexpr std::array<float, kBodySlotKeys> kBodyMarks = {0.0F, 50.0F, 105.0F, 165.0F, kBodyHips, kBodyCrotch};

		// Rows at step 0, where a slot bends, and at step 1, at every mark and bend.
		constexpr std::array<float, 4> kBodyJoints = {0.0F, 50.0F, 165.0F, kBodyCrotch};
		constexpr std::array<float, 4> kArmJoints = {0.0F, 30.0F, 140.0F, 240.0F};
		constexpr std::array<float, 7> kArmMarks = {0.0F, 15.0F, 30.0F, 126.0F, 140.0F, 154.0F, 240.0F};
		constexpr std::array<float, 3> kHandJoints = {0.0F, 100.0F, 140.0F};
		constexpr std::array<float, 5> kHandMarks = {0.0F, 50.0F, 100.0F, 120.0F, 140.0F};
		constexpr std::array<float, 4> kLegJoints = {0.0F, 30.0F, 180.0F, 330.0F};
		constexpr std::array<float, 7> kLegMarks = {0.0F, 15.0F, 30.0F, 166.0F, 180.0F, 194.0F, 330.0F};
		constexpr std::array<float, 4> kFootJoints = {0.0F, 40.0F, 140.0F, 180.0F};
		constexpr std::array<float, 6> kFootMarks = {0.0F, 20.0F, 40.0F, 140.0F, 160.0F, 180.0F};
		constexpr std::array<float, 3> kLegsJoints = {0.0F, kLegsKnee, kLegsAnkle};
		constexpr std::array<float, 5> kLegsMarks = {0.0F, kLegsMidThigh, kLegsKnee, kLegsMidShin, kLegsAnkle};
		constexpr std::array<float, 3> kHeadJoints = {0.0F, 100.0F, 200.0F};

		struct Slot {
			std::string_view				 name;
			glm::vec2						 size{0.0F};
			std::span<const float>			 joints;
			std::span<const float>			 marks;
			std::optional<GarmentSlot>		 other;
		};

		/// In GarmentSlot's order.
		const std::array<Slot, kGarmentSlotCount> kSlots = {{
			{"head", {200.0F, 200.0F}, kHeadJoints, kHeadJoints, std::nullopt},
			{"body", {200.0F, 260.0F}, kBodyJoints, kBodyMarks, std::nullopt},
			{"legs", {200.0F, 300.0F}, kLegsJoints, kLegsMarks, std::nullopt},
			{"left-arm", {100.0F, 240.0F}, kArmJoints, kArmMarks, GarmentSlot::RightArm},
			{"right-arm", {100.0F, 240.0F}, kArmJoints, kArmMarks, GarmentSlot::LeftArm},
			{"left-hand", {100.0F, 140.0F}, kHandJoints, kHandMarks, GarmentSlot::RightHand},
			{"right-hand", {100.0F, 140.0F}, kHandJoints, kHandMarks, GarmentSlot::LeftHand},
			{"left-leg", {100.0F, 330.0F}, kLegJoints, kLegMarks, GarmentSlot::RightLeg},
			{"right-leg", {100.0F, 330.0F}, kLegJoints, kLegMarks, GarmentSlot::LeftLeg},
			{"left-foot", {100.0F, 180.0F}, kFootJoints, kFootMarks, GarmentSlot::RightFoot},
			{"right-foot", {100.0F, 180.0F}, kFootJoints, kFootMarks, GarmentSlot::LeftFoot},
		}};

		const Slot& slotRow(GarmentSlot slot) {
			return kSlots[static_cast<size_t>(slot)];
		}

		bool isFoot(GarmentSlot slot) {
			return slot == GarmentSlot::LeftFoot || slot == GarmentSlot::RightFoot;
		}

		// A rounded end closes to a point.
		constexpr float kRoundEndDegrees = 90.0F;
		// This far either side of an elbow or a knee the cloth is on a curve from one bone to the other.
		constexpr float kBend = 14.0F;

	} // namespace

	std::string_view slotName(GarmentSlot slot) {
		return slotRow(slot).name;
	}

	std::optional<GarmentSlot> slotNamed(std::string_view name) {
		const auto found = std::ranges::find(kSlots, name, &Slot::name);
		return found == kSlots.end() ? std::nullopt : std::optional(static_cast<GarmentSlot>(found - kSlots.begin()));
	}

	std::string slotFile(GarmentSlot slot, SlotSide side) {
		const std::string_view suffix = side == SlotSide::Front ? (isFoot(slot) ? "-top.svg" : "-front.svg") : (isFoot(slot) ? "-sole.svg" : "-back.svg");
		return std::string(slotName(slot)) + std::string(suffix);
	}

	std::optional<GarmentSlot> otherSideOf(GarmentSlot slot) {
		return slotRow(slot).other;
	}

	glm::vec2 slotSize(GarmentSlot slot) {
		return slotRow(slot).size;
	}

	std::pair<bool, bool> closedEnds(GarmentSlot slot) {
		switch (slot) {
			case GarmentSlot::Body: // between the legs, and where a skirt goes on
			case GarmentSlot::LeftHand:
			case GarmentSlot::RightHand:
				return {false, true};
			case GarmentSlot::Legs:
			case GarmentSlot::LeftArm:
			case GarmentSlot::RightArm:
			case GarmentSlot::LeftLeg:
			case GarmentSlot::RightLeg:
				return {true, false};
			case GarmentSlot::LeftFoot:
			case GarmentSlot::RightFoot:
				return {true, true};
			case GarmentSlot::Head:
				break;
		}
		return {false, false};
	}

	ClothGrid slotGrid(GarmentSlot slot, int columns, int step) {
		const Slot& row = slotRow(slot);
		const auto	halved = [](std::vector<float> lines) {
			 std::vector<float> out;
			 for (size_t line = 0; line + 1 < lines.size(); ++line) {
				 out.push_back(lines[line]);
				 out.push_back((lines[line] + lines[line + 1]) / 2.0F);
			 }
			 out.push_back(lines.back());
			 return out;
		};
		ClothGrid grid;
		if (slot == GarmentSlot::Head) {
			// Squares: 50 on a side, then 25, then 12.5.
			grid.columns = halved({kHeadJoints.begin(), kHeadJoints.end()});
			for (int halving = 0; halving < step; ++halving) {
				grid.columns = halved(std::move(grid.columns));
			}
			grid.rows = grid.columns;
			return grid;
		}
		for (int line = 0; line <= columns; ++line) {
			grid.columns.push_back(row.size.x * static_cast<float>(line) / static_cast<float>(columns));
		}
		const std::span<const float> lines = step == 0 ? row.joints : row.marks;
		grid.rows.assign(lines.begin(), lines.end());
		if (step == 2) {
			grid.rows = halved(std::move(grid.rows));
		}
		return grid;
	}

	uint16_t cellAt(std::span<const float> lines, float at) {
		uint16_t cell = 0;
		while (cell + 2U < lines.size() && at > lines[cell + 1U]) {
			++cell;
		}
		return cell;
	}

	size_t spineKeyCount(const FigureDef& figure) {
		const auto spine = std::ranges::find(figure.body.parts, figure.skeleton.spineBone, &BodyPartDef::bone);
		return spine == figure.body.parts.end() ? 0 : spine->keys.size();
	}

	std::optional<SlotBones> slotBones(GarmentSlot slot, const SkeletonDef& skeleton, const FigureBody& body) {
		const auto onLimb = [&](size_t side, bool arm, size_t firstBone, size_t boneCount, std::array<float, 3> marks) -> std::optional<SlotBones> {
			for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
				if (skeleton.limbs[limb].mount == (arm ? skeleton.spineTopJoint : skeleton.rootJoint)) {
					return SlotBones{.limb = limb, .side = side, .firstBone = firstBone, .boneCount = boneCount, .marks = marks};
				}
			}
			return std::nullopt;
		};
		const size_t side = slot == GarmentSlot::RightArm || slot == GarmentSlot::RightHand || slot == GarmentSlot::RightLeg || slot == GarmentSlot::RightFoot
								? kRightSide
								: kLeftSide;
		switch (slot) {
			case GarmentSlot::Body: {
				const std::vector<SectionKey>& keys = body.sections[SkeletonDef::kSpineBone];
				if (keys.size() != kBodySlotKeys) {
					return std::nullopt;
				}
				SlotBones bones{.spine = true, .marks = {kBodyMarks.front(), kBodyMarks.back(), kBodyMarks.back()}};
				std::ranges::transform(keys, bones.spineKeys.rbegin(), &SectionKey::at);
				return bones;
			}
			case GarmentSlot::LeftArm:
			case GarmentSlot::RightArm:
				return onLimb(side, true, 0, 2, {30.0F, 140.0F, 240.0F});
			case GarmentSlot::LeftHand:
			case GarmentSlot::RightHand:
				return onLimb(side, true, 2, 1, {0.0F, 100.0F, 100.0F});
			case GarmentSlot::LeftLeg:
			case GarmentSlot::RightLeg:
				return onLimb(side, false, 0, 2, {30.0F, 180.0F, 330.0F});
			case GarmentSlot::LeftFoot:
			case GarmentSlot::RightFoot:
				return onLimb(side, false, 2, 1, {40.0F, 140.0F, 140.0F});
			case GarmentSlot::Head:
			case GarmentSlot::Legs:
				break;
		}
		return std::nullopt;
	}

	float SlotBones::fraction(size_t bone, float y) const {
		if (!spine) {
			return std::clamp((y - marks[bone]) / (marks[bone + 1] - marks[bone]), 0.0F, 1.0F);
		}
		const float at = std::clamp(y, kBodyMarks.front(), kBodyMarks.back());
		size_t		mark = 0;
		while (mark + 2 < kBodySlotKeys && at > kBodyMarks[mark + 1]) {
			++mark;
		}
		const float share = (at - kBodyMarks[mark]) / (kBodyMarks[mark + 1] - kBodyMarks[mark]);
		return std::lerp(spineKeys[mark], spineKeys[mark + 1], share);
	}

	float aroundBody(GarmentSlot slot, SlotSide side, float x, bool mirrored) {
		const float share = x / slotSize(slot).x;
		float		around = side == SlotSide::Front ? 2.0F * share - 1.0F : 1.0F + 2.0F * share;
		if (mirrored) {
			around = 4.0F - around;
		}
		return around - 4.0F * std::floor(around / 4.0F);
	}

	const ClothRing::Quarter& ClothRing::quarterOf(float exponent) {
		// A figure has a few exponents, and every layer of every build asks for them. Figures are built on more than one thread.
		thread_local std::map<float, Quarter> kept;
		const auto [entry, added] = kept.try_emplace(exponent);
		Quarter& quarter = entry->second;
		if (added) {
			for (size_t step = 0; step <= kQuarterSteps; ++step) {
				const float angle = static_cast<float>(step) / static_cast<float>(kQuarterSteps) * std::numbers::pi_v<float> / 2.0F;
				quarter[step] = {std::pow(std::sin(angle), 2.0F / exponent), std::pow(std::max(0.0F, std::cos(angle)), 2.0F / exponent)};
			}
			quarter.front() = {0.0F, 1.0F};
			quarter.back() = {1.0F, 0.0F};
		}
		return quarter;
	}

	ClothRing::ClothRing(glm::vec3 newCentre, glm::vec3 newAcross, glm::vec3 newFront, glm::vec2 newHalf, float exponent)
		: centre(newCentre),
		  across(newAcross),
		  front(newFront),
		  half(newHalf),
		  quarter(&quarterOf(exponent)) {
		for (size_t step = 1; step <= kQuarterSteps; ++step) {
			run[step] = run[step - 1] + glm::length(((*quarter)[step] - (*quarter)[step - 1]) * half);
		}
	}

	glm::vec3 ClothRing::point(float around) const {
		// The four quarters are one, read forward or back and turned about.
		const float which = std::min(3.0F, std::floor(around));
		const float share = around - which;
		const bool	back = which == 1.0F || which == 3.0F;
		const float acrossSign = which < 2.0F ? 1.0F : -1.0F;
		const float frontSign = which == 0.0F || which == 3.0F ? 1.0F : -1.0F;
		const float want = (back ? 1.0F - share : share) * run.back();
		size_t		step = 1;
		while (step < kQuarterSteps && run[step] < want) {
			++step;
		}
		const float		along = run[step] > run[step - 1] ? (want - run[step - 1]) / (run[step] - run[step - 1]) : 0.0F;
		const glm::vec2 at = glm::mix((*quarter)[step - 1], (*quarter)[step], along) * half;
		return centre + across * (at.x * acrossSign) + front * (at.y * frontSign);
	}

	SlotSurface::SlotSurface(GarmentSlot newSlot, const SlotBones& newBones, std::span<const LoftSpec> newSpecs, Looseness newLoose)
		: slot(newSlot),
		  bones(newBones),
		  specs(newSpecs.begin(), newSpecs.end()),
		  loose(newLoose) {}

	ClothRing SlotSurface::ringOn(size_t bone, float y) const {
		const LoftSpec& spec = specs[bone];
		const float		at = bones.fraction(bone, y);
		const float		off = std::lerp(loose.start, loose.end, y / slotSize(slot).y);
		// Past the end of a bone that is not another's start, the ring climbs the ball the bone ends in.
		float			  turn = 0.0F;
		const float		  height = slotSize(slot).y;
		const float		  lastMark = bones.marks[bones.boneCount];
		if (bone == 0 && y < bones.marks[0] && bones.marks[0] > 0.0F) {
			turn = -kRoundEndDegrees * (1.0F - y / bones.marks[0]);
		} else if (bone + 1 == bones.boneCount && y > lastMark && lastMark < height) {
			turn = kRoundEndDegrees * (y - lastMark) / (height - lastMark);
		}
		const LoftSection section = sectionAt(spec.keys, at);
		const glm::vec2	  half{section.width + off, section.depth + off};
		const float		  angle = glm::radians(turn);
		return ClothRing(
			spec.start + spec.along * (at * spec.length + std::sin(angle) * (half.x + half.y) / 2.0F) + spec.front * section.forward, spec.across, spec.front,
			half * std::max(0.0F, std::cos(angle)), spec.exponent
		);
	}

	RingMix SlotSurface::rowAt(float y) const {
		RingMix		row;
		const float joint = bones.marks[1];
		if (bones.boneCount == 2 && std::abs(y - joint) < kBend) {
			// The quadratic curve from the first bone's ring to the second's that is half-way at the mean of the two at the joint.
			const float share = (y - (joint - kBend)) / (2.0F * kBend);
			const float middle = 2.0F * share * (1.0F - share);
			row.count = 4;
			row.rings = {ringOn(0, joint - kBend), ringOn(0, joint), ringOn(1, joint), ringOn(1, joint + kBend)};
			row.weights = {(1.0F - share) * (1.0F - share) - middle / 2.0F, middle, middle, share * share - middle / 2.0F};
			return row;
		}
		row.count = 1;
		row.rings[0] = ringOn(bones.boneAt(y), y);
		row.weights[0] = 1.0F;
		return row;
	}

	glm::vec3 SlotSurface::point(float around, float y) {
		const RingMix& row = rows.at(y, [this](float at) { return rowAt(at); });
		glm::vec3	   sum{0.0F};
		for (size_t index = 0; index < row.count; ++index) {
			sum += row.rings[index].point(around) * row.weights[index];
		}
		return sum;
	}

	HangSurface::HangSurface(const LoftSpec& newSpec, const std::array<float, 3>& newMarks, const std::optional<ClothRing>& newWaist)
		: spec(newSpec),
		  marks(newMarks),
		  waist(newWaist),
		  topAt(newSpec.keys.front().at) {
		if (waist.has_value()) {
			topAt = glm::dot((waist->point(1.0F) + waist->point(3.0F)) / 2.0F - spec.start, spec.along) / spec.length;
		}
	}

	glm::vec3 HangSurface::point(float around, float y) {
		const glm::vec3 hung = rows
			.at(y,
				[this](float row) {
					const size_t	  above = row > marks[1] ? 1 : 0;
					const float		  at = std::lerp(above == 0 ? topAt : spec.keys[above].at, spec.keys[above + 1].at, (row - marks[above]) / (marks[above + 1] - marks[above]));
					const LoftSection section = sectionAt(spec.keys, at);
					return ClothRing(
						spec.start + spec.along * (at * spec.length) + spec.front * section.forward, spec.across, spec.front, {section.width, section.depth},
						spec.exponent
					);
				})
			.point(around);
		// It has come from the waist to its own loft by the middle of the thigh.
		const float share = y / std::min(kLegsMidThigh, marks[1]);
		if (!waist.has_value() || share >= 1.0F) {
			return hung;
		}
		// The waist's ring comes down with the cloth, so only the shape changes on the way.
		const float fallen = (spec.keys[1].at - topAt) * spec.length * y / marks[1];
		return glm::mix(waist->point(around) + spec.along * fallen, hung, share);
	}

	glm::vec3 clothPoint(GarmentSlot slot, SlotSurface& surface, BodySkirt* skirt, SlotSide side, glm::vec2 at, bool mirrored) {
		const float around = aroundBody(slot, side, at.x, mirrored);
		return skirt != nullptr && at.y > kBodyHips ? skirt->surface.point(around, skirt->overlap * (at.y - kBodyHips) / (kBodyCrotch - kBodyHips))
													: surface.point(around, at.y);
	}

} // namespace assets
