#include "assets/figure/FigurePose.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace assets {

	namespace {

		// The hand rests this far above a surface it is pinned to, and this far to its side of the figure's middle.
		constexpr float kHandOverSurface = 0.03F;
		constexpr float kHandAside = 0.15F;
		// A pinned arm's out angle, and the share of the hand that counts as arm when it reaches.
		constexpr float kPinnedArmOut = -5.0F;
		constexpr float kReachingHandShare = 0.6F;
		// A pinned arm is straight at this share of its length, and a figure whose arms would be past it leans from
		// the hips until they are not, this far at most, in degrees, found in this many halvings.
		constexpr float kPinnedReachShare = 0.999F;
		constexpr float kMostPinnedLean = 45.0F;
		constexpr int	kPinnedLeanSteps = 20;
		// A lying figure's back is this far above what it lies on, over its back's depth.
		constexpr float kLyingClearance = 0.012F;
		// A seated figure's hips are this far above what it sits on, over its thigh's radius.
		constexpr float kSeatedClearance = 0.03F;

		float smoothStep(float low, float high, float value) {
			const float share = std::clamp((value - low) / (high - low), 0.0F, 1.0F);
			return share * share * (3.0F - 2.0F * share);
		}

		float wave(const ClipDrive& drive, float cycles) {
			const float turn = 2.0F * std::numbers::pi_v<float>;
			switch (drive.wave) {
				case ClipWave::None:
					return 0.0F;
				case ClipWave::Sine:
					return std::sin(turn * cycles);
				case ClipWave::Triangle: {
					// 0 at 0, 1 at a quarter, 0 at a half, -1 at three quarters: MotionEval's triangle.
					const float share = cycles - std::floor(cycles);
					return share < 0.25F ? 4.0F * share : share < 0.75F ? 2.0F - 4.0F * share : 4.0F * share - 4.0F;
				}
				case ClipWave::HalfSine:
					return std::pow(std::max(0.0F, std::sin(turn * cycles)), drive.power);
			}
			return 0.0F;
		}

		float* bodyChannel(FigureChannels& channels, FigureChannel channel) {
			switch (channel) {
				case FigureChannel::Lean:
					return &channels.lean;
				case FigureChannel::Sway:
					return &channels.sway;
				case FigureChannel::RootForward:
					return &channels.rootForward;
				case FigureChannel::RootPitch:
					return &channels.rootPitch;
				case FigureChannel::HeadPitch:
					return &channels.headPitch;
				case FigureChannel::HeadRoll:
					return &channels.headRoll;
				case FigureChannel::HeadYaw:
					return &channels.headYaw;
				case FigureChannel::ShoulderDrop:
					return &channels.shoulderDrop;
				case FigureChannel::ShoulderForward:
					return &channels.shoulderForward;
				default:
					return nullptr;
			}
		}

		bool drivesSide(const ClipDrive& drive, size_t side) {
			return !((drive.side == DriveSide::Left && side != kLeftSide) || (drive.side == DriveSide::Right && side != kRightSide));
		}

		void addDrive(const ClipDrive& drive, float phase, float girth, FigureChannels& channels);

	} // namespace

	FigureChannels evaluateClip(const FigureDef& figure, const ClipDef& clip, float phase, float girth) {
		FigureChannels channels;
		channels.limbs.assign(figure.skeleton.limbs.size(), {});
		for (const ClipDrive& drive : clip.drives) {
			addDrive(drive, phase, girth, channels);
		}
		return channels;
	}

	FigureChannels layPosture(const FigureDef& figure, const ClipDef& clip, FigureChannels channels, const PostureDef& posture, float girth) {
		if (clip.lying || clip.name == posture.walk) {
			return channels;
		}
		const float leanOfClip = channels.lean;
		const bool stands = clip.name == kStandClip;
		const auto laid = [&](const ClipDrive& drive) { return stands || !isLimbChannel(drive.channel); };
		// Drives on one channel add, so each channel the posture drives is emptied of the clip's value first.
		for (const ClipDrive& drive : posture.drives) {
			if (!laid(drive)) {
				continue;
			}
			if (float* value = bodyChannel(channels, drive.channel)) {
				*value = 0.0F;
				continue;
			}
			for (const size_t side : {kLeftSide, kRightSide}) {
				if (!drivesSide(drive, side)) {
					continue;
				}
				LimbChannels& limb = channels.limbs[drive.limb][side];
				switch (drive.channel) {
					case FigureChannel::LimbSwing:
						limb.swing = 0.0F;
						break;
					case FigureChannel::LimbBend:
						limb.bend = 0.0F;
						break;
					case FigureChannel::LimbOut:
						limb.out = 0.0F;
						break;
					case FigureChannel::LimbLowerOut:
						limb.lowerOut.reset();
						break;
					case FigureChannel::LimbInward:
						limb.inward = 0.0F;
						break;
					default:
						break;
				}
			}
		}
		for (const ClipDrive& drive : posture.drives) {
			if (laid(drive)) {
				addDrive(drive, 0.0F, girth, channels);
			}
		}
		// A limb swings against the spine, so the legs of a clip paced by the ground take back what the lean changed.
		for (size_t limb = 0; limb < channels.limbs.size() && clip.stride > 0.0F; ++limb) {
			if (figure.skeleton.limbs[limb].mount == figure.skeleton.rootJoint) {
				for (LimbChannels& leg : channels.limbs[limb]) {
					leg.swing += channels.lean - leanOfClip;
				}
			}
		}
		return channels;
	}

	namespace {

		void addDrive(const ClipDrive& drive, float phase, float girth, FigureChannels& channels) {
			const auto value = [&](bool laterHalf) {
				return drive.offset + drive.amp * wave(drive, drive.freq * phase + drive.phase + (laterHalf ? 0.5F : 0.0F)) + drive.perGirth * girth;
			};
			if (!isLimbChannel(drive.channel)) {
				if (drive.channel == FigureChannel::RootHeight) {
					channels.rootHeight = channels.rootHeight.value_or(0.0F) + value(false);
				} else if (float* channel = bodyChannel(channels, drive.channel)) {
					*channel += value(false);
				}
				return;
			}
			for (const size_t side : {kLeftSide, kRightSide}) {
				if (!drivesSide(drive, side)) {
					continue;
				}
				const float	  amount = value(drive.side == DriveSide::Alternate && side == kRightSide);
				LimbChannels& limb = channels.limbs[drive.limb][side];
				switch (drive.channel) {
					case FigureChannel::LimbSwing:
						limb.swing += amount;
						break;
					case FigureChannel::LimbBend:
						limb.bend += amount;
						break;
					case FigureChannel::LimbOut:
						limb.out += amount;
						break;
					case FigureChannel::LimbLowerOut:
						limb.lowerOut = limb.lowerOut.value_or(0.0F) + amount;
						break;
					case FigureChannel::LimbInward:
						limb.inward += amount;
						break;
					default:
						break;
				}
			}
		}

		/// A seated leg (section 5.3): the clip's spread, with the foot flat on the ground under the knee from hips
		/// `rootHeight` up. The thigh takes the slope that puts the knee a shin above the ground: down to it for a
		/// body whose shin is shorter than the seat is high, and up to it for one whose shin is longer.
		LimbChannels seatedLeg(
			const SkeletonDef& skeleton, const FigureBody& body, size_t limbIndex, LimbChannels leg, float leanDegrees, float rootHeight
		) {
			const SkeletonLimbDef& limb = skeleton.limbs[limbIndex];
			if (limb.bend != LimbBend::Back) {
				return leg;
			}
			const float lean = glm::radians(leanDegrees);
			// A bone swung out to the side is that much shorter down its swing's plane.
			const auto	spread = [](float outDegrees) { return std::sqrt(1.0F + std::pow(std::sin(glm::radians(outDegrees)), 2.0F)); };
			const float thigh = body.boneLengths[SkeletonDef::limbBone(limbIndex, 0)] / spread(leg.out);
			const float shinSpread = spread(leg.lowerOut.value_or(leg.out * limb.lowerOutShare));
			const float shin = body.boneLengths[SkeletonDef::limbBone(limbIndex, 1)] / shinSpread;
			const float sole = limb.bones[2].along / shinSpread;
			const float hipHeight = rootHeight + limb.up * std::cos(lean);
			// The thigh's angle from straight down, forward positive, in the world: a limb swings against the spine,
			// and the shin hangs straight down.
			const float flatKnee = skeleton.footClearance + shin + sole;
			const float thighAngle = std::acos(std::clamp((hipHeight - flatKnee) / thigh, -1.0F, 1.0F));
			leg.swing = glm::degrees(thighAngle + lean);
			leg.bend = glm::degrees(thighAngle);
			return leg;
		}

		/// How far up the spine an arm's mount point is, as the view has it.
		float mountUp(const SkeletonLimbDef& limb, float steepCheats) {
			return std::lerp(limb.eyeLevelUp.value_or(limb.up), limb.up, steepCheats);
		}

		FigurePose posed(
			const FigureDef&	  figure,
			const FigureBody&	  body,
			const ClipDef&		  clip,
			const FigureChannels& channels,
			const FigurePins&	  pins,
			float				  turnRadians,
			float				  steepCheats
		) {
			const SkeletonDef& skeleton = figure.skeleton;
			const size_t	   jointCount = limbJoint(skeleton.limbs.size(), 0, 0);
			const float		   pitch = glm::radians(channels.rootPitch);
			const float		   lean = glm::radians(channels.lean);
			const auto		   yaw = [&](glm::vec3 point) {
				return glm::vec3{
					point.x * std::cos(turnRadians) - point.y * std::sin(turnRadians), point.x * std::sin(turnRadians) + point.y * std::cos(turnRadians), point.z
				};
			};
			const auto turned = [&](glm::vec3 point) {
				return yaw({point.x, point.y * std::cos(pitch) - point.z * std::sin(pitch), point.y * std::sin(pitch) + point.z * std::cos(pitch)});
			};
			const glm::vec3 left{1.0F, 0.0F, 0.0F};
			const glm::vec3 up{0.0F, std::sin(lean), std::cos(lean)};
			const glm::vec3 front{0.0F, std::cos(lean), -std::sin(lean)};
			// The trunk tips to the side about the hips and takes the head and arms with it; the legs hang as they were.
			const float		sway = glm::radians(channels.sway);
			const glm::vec3 trunkUp = up * std::cos(sway) + left * std::sin(sway);
			const glm::vec3 trunkLeft = left * std::cos(sway) - up * std::sin(sway);
			const auto		swing = [&](bool arm, float angleDegrees, float outDegrees, float side) {
				 const float angle = glm::radians(angleDegrees);
				 return glm::normalize(
					 (arm ? -trunkUp : -up) * std::cos(angle) + front * std::sin(angle) +
					 (arm ? trunkLeft : left) * (side * std::sin(glm::radians(outDegrees)))
				 );
			};

			FigurePose pose;
			std::vector<glm::vec3> local(jointCount, glm::vec3{0.0F});
			local[kSpineTopJoint] = trunkUp * body.boneLengths[SkeletonDef::kSpineBone];

			const float		headYaw = glm::radians(channels.headYaw);
			const glm::vec3 frontYawed = front * std::cos(headYaw) + trunkLeft * std::sin(headYaw);
			const glm::vec3 sideYawed = trunkLeft * std::cos(headYaw) - front * std::sin(headYaw);
			pose.facing = turned(frontYawed).y;
			const float upright = std::clamp(turned(trunkUp).z, 0.0F, 1.0F);
			pose.strength = smoothStep(-0.3F, 0.5F, pose.facing) * upright * steepCheats;
			pose.away = (1.0F - smoothStep(-0.7F, 0.1F, pose.facing)) * upright * steepCheats;
			const float		headPitch = glm::radians(channels.headPitch - figure.face.tip * pose.strength);
			const float		headRoll = glm::radians(channels.headRoll);
			const glm::vec3 upPitched = trunkUp * std::cos(headPitch) + frontYawed * std::sin(headPitch);
			const glm::vec3 headFront = frontYawed * std::cos(headPitch) - trunkUp * std::sin(headPitch);
			const glm::vec3 headUp = upPitched * std::cos(headRoll) + sideYawed * std::sin(headRoll);
			const glm::vec3 headSide = sideYawed * std::cos(headRoll) - upPitched * std::sin(headRoll);
			local[kHeadJoint] = local[kSpineTopJoint] + headUp * body.boneLengths[SkeletonDef::kNeckBone];

			const auto isArm = [&](const SkeletonLimbDef& limb) { return limb.mount == skeleton.spineTopJoint; };
			const auto placeLimb = [&](size_t limbIndex, size_t side, const LimbChannels& limbChannels) {
				const SkeletonLimbDef& limb = skeleton.limbs[limbIndex];
				const float			   sign = side == kLeftSide ? 1.0F : -1.0F;
				const bool			   arm = isArm(limb);
				glm::vec3			   mount = (arm ? trunkLeft : left) * (sign * body.value(limb.across));
				if (arm) {
					mount += local[kSpineTopJoint] + trunkUp * (mountUp(limb, steepCheats) - channels.shoulderDrop) +
							 front * channels.shoulderForward;
				} else {
					mount += up * limb.up;
				}
				const float		lowerAngle = limb.bend == LimbBend::Back ? limbChannels.swing - limbChannels.bend : limbChannels.swing + limbChannels.bend;
				const glm::vec3 upper = swing(arm, limbChannels.swing, limbChannels.out, sign);
				glm::vec3		lower = swing(arm, lowerAngle, limbChannels.lowerOut.value_or(limbChannels.out * limb.lowerOutShare), sign);
				if (limbChannels.inward != 0.0F) {
					lower = glm::normalize(lower + (arm ? trunkLeft : left) * (-sign * limbChannels.inward));
				}
				const glm::vec3 first = mount + upper * body.boneLengths[SkeletonDef::limbBone(limbIndex, 0)];
				const glm::vec3 second = first + lower * body.boneLengths[SkeletonDef::limbBone(limbIndex, 1)];
				glm::vec3		last = lower;
				if (limb.bones[2].end == BoneEnd::Foot) {
					const float angle = glm::radians(lowerAngle);
					const float splay = glm::radians(limb.bones[2].eyeLevelOut * (1.0F - steepCheats));
					last = up * std::sin(angle) + (front * std::cos(splay) + left * (sign * std::sin(splay))) * std::cos(angle);
				}
				local[limbJoint(limbIndex, side, 0)] = mount;
				local[limbJoint(limbIndex, side, 1)] = first;
				local[limbJoint(limbIndex, side, 2)] = second;
				local[limbJoint(limbIndex, side, 3)] = second + last * body.boneLengths[SkeletonDef::limbBone(limbIndex, 2)] + lower * limb.bones[2].along;
			};

			// The limbs on the root first: the root's height comes from their feet, and a pinned arm reaches from it. A
			// seated root's comes from the seat, and its legs are solved down from it.
			const std::optional<float> seatedHeight = clip.seated && !channels.rootHeight.has_value()
														  ? std::optional<float>(pins.restTop + body.value("thighTop") + kSeatedClearance)
														  : std::nullopt;
			for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
				if (!isArm(skeleton.limbs[limb])) {
					for (const size_t side : {kLeftSide, kRightSide}) {
						const LimbChannels& leg = channels.limbs[limb][side];
						placeLimb(limb, side, seatedHeight.has_value() ? seatedLeg(skeleton, body, limb, leg, channels.lean, *seatedHeight) : leg);
					}
				}
			}
			float rootHeight = 0.0F;
			if (channels.rootHeight.has_value()) {
				rootHeight = *channels.rootHeight;
			} else if (seatedHeight.has_value()) {
				rootHeight = *seatedHeight;
			} else if (clip.lying) {
				rootHeight = pins.restTop + body.value("backDepth") + kLyingClearance;
			} else {
				float lowest = std::numeric_limits<float>::max();
				for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
					if (!isArm(skeleton.limbs[limb])) {
						for (const size_t side : {kLeftSide, kRightSide}) {
							lowest = std::min({lowest, turned(local[limbJoint(limb, side, 2)]).z, turned(local[limbJoint(limb, side, 3)]).z});
						}
					}
				}
				rootHeight = (lowest == std::numeric_limits<float>::max() ? 0.0F : -lowest) + skeleton.footClearance;
			}
			pose.rootHeight = rootHeight;

			const bool pinned = clip.hands == ClipHands::Pinned && pins.handSurface.has_value();
			for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
				if (!isArm(skeleton.limbs[limb])) {
					continue;
				}
				for (const size_t side : {kLeftSide, kRightSide}) {
					LimbChannels limbChannels = channels.limbs[limb][side];
					if (pinned) {
						// A two-bone reach in the spine's plane from the shoulder to the hand's place on the surface.
						const float sign = side == kLeftSide ? 1.0F : -1.0F;
						placeLimb(limb, side, limbChannels);
						const glm::vec3 target{sign * kHandAside, pins.handForward, *pins.handSurface + kHandOverSurface - rootHeight};
						const glm::vec3 toward = target - local[limbJoint(limb, side, 0)];
						const float		forward = glm::dot(toward, front);
						const float		down = -glm::dot(toward, up);
						const float		upperLength = body.boneLengths[SkeletonDef::limbBone(limb, 0)];
						const float lowerLength = body.boneLengths[SkeletonDef::limbBone(limb, 1)] + kReachingHandShare * body.boneLengths[SkeletonDef::limbBone(limb, 2)];
						const float reach = std::min(std::hypot(forward, down), (upperLength + lowerLength) * kPinnedReachShare);
						const float alpha =
							std::acos(std::clamp((upperLength * upperLength + reach * reach - lowerLength * lowerLength) / (2.0F * upperLength * reach), -1.0F, 1.0F));
						const float beta =
							std::acos(std::clamp((lowerLength * lowerLength + reach * reach - upperLength * upperLength) / (2.0F * lowerLength * reach), -1.0F, 1.0F));
						limbChannels = {.swing = glm::degrees(std::atan2(forward, down) - alpha), .bend = glm::degrees(alpha + beta), .out = kPinnedArmOut};
					}
					placeLimb(limb, side, limbChannels);
				}
			}

			// A lying figure is placed by its head: the hips are the spine and neck from the origin, on the side it faces.
			const float forward = channels.rootForward + (clip.lying ? body.boneLengths[SkeletonDef::kSpineBone] + body.boneLengths[SkeletonDef::kNeckBone] : 0.0F);
			const glm::vec3 root = yaw({0.0F, forward, 0.0F}) + glm::vec3{0.0F, 0.0F, rootHeight};
			pose.honest.resize(jointCount);
			for (size_t joint = 0; joint < jointCount; ++joint) {
				pose.honest[joint] = turned(local[joint]) + root;
			}

			// The reach rule: a free joint keeps its height and sits `share` as far from its parent along the ground.
			pose.joints.resize(jointCount);
			pose.joints[kRootJoint] = pose.honest[kRootJoint];
			const float squeeze = clip.lying ? 1.0F : std::lerp(1.0F, body.reach, steepCheats);
			const auto	place = [&](size_t joint, size_t parent, float share) {
				 const glm::vec3 offset = pose.honest[joint] - pose.honest[parent];
				 pose.joints[joint] = pose.joints[parent] + glm::vec3{offset.x * share, offset.y * share, offset.z};
			};
			place(kSpineTopJoint, kRootJoint, squeeze);
			place(kHeadJoint, kSpineTopJoint, squeeze);
			for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
				const bool	arm = isArm(skeleton.limbs[limb]);
				// Arms on a surface or under something carried are drawn at their true reach.
				const bool	trueReach = arm && (pinned || clip.hands == ClipHands::Holding);
				const float share = trueReach ? 1.0F : squeeze;
				for (const size_t side : {kLeftSide, kRightSide}) {
					place(limbJoint(limb, side, 0), arm ? kSpineTopJoint : kRootJoint, 1.0F);
					place(limbJoint(limb, side, 1), limbJoint(limb, side, 0), share);
					place(limbJoint(limb, side, 2), limbJoint(limb, side, 1), share);
					place(limbJoint(limb, side, 3), limbJoint(limb, side, 2), skeleton.limbs[limb].bones[2].end == BoneEnd::Foot ? 1.0F : share);
					if (trueReach) {
						pose.joints[limbJoint(limb, side, 2)] = pose.honest[limbJoint(limb, side, 2)];
						pose.joints[limbJoint(limb, side, 3)] = pose.honest[limbJoint(limb, side, 3)];
					}
				}
			}

			pose.across = turned(trunkLeft);
			pose.up = turned(trunkUp);
			pose.front = turned(front);
			pose.headAxes = {turned(headSide), turned(headFront), turned(headUp)};
			return pose;
		}

		/// The lean, in degrees, at which every pinned arm of `body` reaches its hand's place with the root at
		/// `rootHeight`: the clip's own for a body that reaches already, and otherwise the least lean past it that
		/// brings the shoulders near enough, up to kMostPinnedLean.
		float pinnedLean(
			const SkeletonDef& skeleton, const FigureBody& body, const FigureChannels& channels, const FigurePins& pins, float rootHeight,
			float steepCheats
		) {
			const glm::vec2 target{pins.handForward, *pins.handSurface + kHandOverSurface - rootHeight};
			const auto		reaches = [&](float leanDegrees) {
				 const float	 lean = glm::radians(leanDegrees);
				 const glm::vec2 up{std::sin(lean), std::cos(lean)};
				 const glm::vec2 front{std::cos(lean), -std::sin(lean)};
				 for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
					 if (skeleton.limbs[limb].mount != skeleton.spineTopJoint) {
						 continue;
					 }
					 const glm::vec2 shoulder = up * (body.boneLengths[SkeletonDef::kSpineBone] +
													  mountUp(skeleton.limbs[limb], steepCheats) - channels.shoulderDrop) +
												front * channels.shoulderForward;
					 const float arm = body.boneLengths[SkeletonDef::limbBone(limb, 0)] + body.boneLengths[SkeletonDef::limbBone(limb, 1)] +
									   kReachingHandShare * body.boneLengths[SkeletonDef::limbBone(limb, 2)];
					 if (glm::distance(shoulder, target) > arm * kPinnedReachShare) {
						 return false;
					 }
				 }
				 return true;
			};
			// A target no lean brings within reach (too high, or not a number) is not leaned to: he stands as the clip has him.
			if (reaches(channels.lean) || channels.lean >= kMostPinnedLean || !reaches(kMostPinnedLean)) {
				return channels.lean;
			}
			float tooUpright = channels.lean;
			float enough = kMostPinnedLean;
			for (int step = 0; step < kPinnedLeanSteps; ++step) {
				const float middle = (tooUpright + enough) * 0.5F;
				(reaches(middle) ? enough : tooUpright) = middle;
			}
			return enough;
		}

	} // namespace

	FigurePose poseFigure(
		const FigureDef&	  figure,
		const FigureBody&	  body,
		const ClipDef&		  clip,
		const FigureChannels& channels,
		const FigurePins&	  pins,
		float				  turnRadians,
		float				  steepCheats
	) {
		FigurePose pose = posed(figure, body, clip, channels, pins, turnRadians, steepCheats);
		if (clip.hands != ClipHands::Pinned || !pins.handSurface.has_value()) {
			return pose;
		}
		const float lean = pinnedLean(figure.skeleton, body, channels, pins, pose.rootHeight, steepCheats);
		if (lean == channels.lean) {
			return pose;
		}
		// He bends at the hips over what his hands are on: the legs stay as the clip stood them, so each swings back
		// against the spine by what it leans further.
		FigureChannels bent = channels;
		bent.lean = lean;
		for (size_t limb = 0; limb < figure.skeleton.limbs.size(); ++limb) {
			if (figure.skeleton.limbs[limb].mount != figure.skeleton.spineTopJoint) {
				for (LimbChannels& side : bent.limbs[limb]) {
					side.swing += lean - channels.lean;
				}
			}
		}
		return posed(figure, body, clip, bent, pins, turnRadians, steepCheats);
	}

	std::vector<FigurePartSpan> figurePartSpans(const SkeletonDef& skeleton, const FigurePose& pose) {
		const glm::vec3 hips = pose.joints[kRootJoint];
		const glm::vec3 neck = pose.joints[kSpineTopJoint];
		std::vector<FigurePartSpan> spans;
		spans.reserve(2 + skeleton.limbs.size() * 6);
		spans.push_back({.bone = SkeletonDef::kSpineBone, .start = hips - glm::normalize(neck - hips) * skeleton.spineBelow, .end = neck, .trunk = true});
		spans.push_back({
			.bone = SkeletonDef::kNeckBone,
			.start = neck,
			.end = glm::mix(neck, pose.joints[kHeadJoint], skeleton.neckPartTo),
			.trunk = true,
		});
		for (const size_t side : {kLeftSide, kRightSide}) {
			for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
				for (size_t bone = 0; bone < 3; ++bone) {
					spans.push_back({
						.bone = SkeletonDef::limbBone(limb, bone),
						.start = pose.joints[limbJoint(limb, side, bone)],
						.end = pose.joints[limbJoint(limb, side, bone + 1)],
						.limb = limb,
						.side = side,
						.limbBone = bone,
					});
				}
			}
		}
		return spans;
	}

} // namespace assets
