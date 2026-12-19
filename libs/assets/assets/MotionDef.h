#pragma once

// Motion definitions: declarative, per-part animation clips for an asset.
//
// A motion file (`<Motion>` XML, referenced by an AssetDef's <motion>) holds named <clip>s,
// each a list of <drive> rows. A driver is pure data: which part (by SVG id), which node of
// which part is the pivot, which channel, a held `offset`, and a waveform with amp/freq/phase.
// The animator evaluates `value = offset + amp * fn(freq*phase + phaseOffset)` each frame; a
// part's drivers apply in the order written, each about its own pivot, so a limb can swing at
// its joint and then the whole figure be laid down about another. No scripting.
// /docs/technical/vector-graphics/creature-motion.md has the file format.

#include <string>
#include <string_view>
#include <vector>

#include <glm/mat2x2.hpp>
#include <glm/vec2.hpp>

namespace assets {

	/// One part's pose for one frame: `linear * v + translate`, in the coordinate space of the vertices
	/// it is applied to.
	struct PartTransform {
		glm::mat2 linear{1.0F};
		glm::vec2 translate{0.0F, 0.0F};

		[[nodiscard]] glm::vec2 apply(glm::vec2 v) const { return linear * v + translate; }

		/// This transform, then `next`.
		[[nodiscard]] PartTransform then(const PartTransform& next) const {
			return {.linear = next.linear * linear, .translate = next.linear * translate + next.translate};
		}

		/// The same pose for vertices that were mapped `v -> v * scale + offset` (a fitted preview).
		[[nodiscard]] PartTransform inSpace(float scale, glm::vec2 offset) const {
			return {.linear = linear, .translate = translate * scale + offset - linear * offset};
		}

		[[nodiscard]] static PartTransform linearAbout(const glm::mat2& linear, glm::vec2 pivot) {
			return {.linear = linear, .translate = pivot - linear * pivot};
		}
	};

	/// Which transform component a driver animates.
	enum class MotionChannel { Rotation, PosX, PosY, ScaleX, ScaleY };

	/// Driver waveform over one cycle. HalfSine is a sine's positive half and 0 for the other half
	/// (a foot that lifts on the swing and stays planted on the stance).
	enum class MotionWave { Sine, Triangle, HalfSine };

	/// One animated channel of one part: a held offset plus a waveform, about a pivot for rotation/scale.
	struct MotionDriver {
		std::string	  part;					   // Target part = SVG shape id
		bool		  wholeBody = false;	   // Written for every part (part="*"): moves the creature as one
		std::string	  pivotPart;			   // The part whose node is the pivot; the target part when empty
		int			  node = 0;				   // Pivot = this authored node index of the pivot part's path
		MotionChannel channel = MotionChannel::Rotation;
		MotionWave	  wave = MotionWave::Sine;
		float		  offset = 0.0F;		   // Held value: degrees (rotation), SVG units (pos), ratio delta (scale)
		float		  amp = 0.0F;			   // Swing about the offset, same units
		float		  freq = 1.0F;			   // Cycles per clip period
		float		  phaseOffset = 0.0F;	   // [0,1) offset into the cycle

		// Resolved at load against this asset's geometry: pivot in the mesh local-meter frame
		// (the same frame the rendered vertices live in), offset and amp in radians or meters.
		glm::vec2 pivot{0.0F, 0.0F};
	};

	/// A named animation made of per-part drivers. Its cycle runs with distance walked (`stride`) or,
	/// when `period` is set, with time.
	struct MotionClip {
		std::string				  name;
		float					  stride = 1.0F; // Meters of travel per full cycle
		float					  period = 0.0F; // Seconds per full cycle; 0 for a clip paced by travel
		std::vector<MotionDriver> drivers;

		[[nodiscard]] bool timed() const { return period > 0.0F; }
	};

	/// All clips for an asset, resolved into its local-meter frame and cached on the template.
	struct MotionDef {
		std::vector<MotionClip> clips;

		[[nodiscard]] bool empty() const { return clips.empty(); }

		[[nodiscard]] const MotionClip* findClip(std::string_view name) const {
			for (const auto& clip : clips) {
				if (clip.name == name) {
					return &clip;
				}
			}
			return nullptr;
		}

		/// The clip `name` as drawn from one side: `name + variant` ("work" + "_left") when the file has it,
		/// else `name`. A clip whose limbs swing toward the facing is written once for each side.
		[[nodiscard]] const MotionClip* findClip(std::string_view name, std::string_view variant) const {
			if (!variant.empty()) {
				std::string sided(name);
				sided += variant;
				if (const MotionClip* clip = findClip(sided)) {
					return clip;
				}
			}
			return findClip(name);
		}
	};

} // namespace assets
