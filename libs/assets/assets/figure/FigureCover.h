#pragma once

// The cloth an item's <cover> spreads over a figure lying on it (docs/technical/rendering/skeleton-figures.md, section
// 5.16). A Lua script shapes it: it is handed the lying figure and what he lies on as plain numbers, and answers with
// shapes in three dimensions. Nothing here knows what a blanket looks like.
//
// The sleeper's frame, which the script works in and its shapes come back in: metres, the origin on the ground under
// his head's centre, x across him, +y toward his feet, +z up, before the turn of what he lies on.

#include "assets/AssetDefinition.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureLoft.h"
#include "assets/figure/FigurePose.h"

#include <cedar/graphics/Color.h>

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {

	/// A cross-section of one of his parts as he lies, with what he wears there.
	struct CoverSection {
		glm::vec3 centre{0.0F};
		float	  radius = 0.0F; ///< how far it reaches from its centre over the ground
		float	  top = 0.0F;	 ///< its highest point
	};

	struct CoverPart {
		std::string				  bone;
		std::string				  limb; ///< the limb's name; empty for the torso and the neck
		std::string				  side; ///< "left" or "right"; empty for the torso and the neck
		bool					  neck = false;
		glm::vec3				  from{0.0F};
		glm::vec3				  to{0.0F};
		std::vector<CoverSection> sections; ///< in order from `from` to `to`
	};

	/// What a cover's script is told of the figure under it.
	struct CoverSleeper {
		glm::vec3			   hips{0.0F};
		glm::vec3			   neck{0.0F};
		glm::vec3			   head{0.0F};
		std::vector<CoverPart> parts;		 ///< numbered as figurePartSpans numbers them
		float				   restTop = 0.0F; ///< the top of what he lies on
	};

	/// The figure lying in `clip` as it first holds it, at no turn, on a part whose top is `pins.restTop`.
	[[nodiscard]] CoverSleeper coverSleeper(
		const FigureDef& figure, const FigureBody& body, std::span<const FigureWorn> outfit, const ClipDef& clip, const FigurePins& pins
	);

	enum class CoverShapeKind : uint8_t {
		Flat,	 ///< a convex polygon in one colour
		Loft,	 ///< a solid through its rings, drawn as a part of the figure is: rimmed, in two tones
		Outline, ///< a line in the outline every part and placed item takes
		Line,	 ///< a line in its own colour and width
		Cut,	 ///< a hole: its hull on the screen is taken out of every shape before it
	};

	struct CoverShape {
		CoverShapeKind						kind = CoverShapeKind::Flat;
		std::vector<glm::vec3>				points; ///< a Loft's are in `rings`
		std::vector<std::vector<glm::vec3>> rings;
		cedar::Color						color;
		float								lod = 0.0F; ///< drawn at a level of this density or more
		/// The way it faces; it is left out when that is away from the viewer. Unset: seen from anywhere.
		std::optional<glm::vec3> facing;
		bool					 faceToned = false; ///< a Flat with a facing: toned as a placed part's side facing that way
		bool					 closed = false;	///< an Outline or a Line that joins its end to its start
		float					 widthMeters = 0.0F; ///< a Line's
	};

	struct CoverCloth {
		std::vector<CoverShape> shapes; ///< in the order they are drawn
		std::vector<size_t>		hides;	///< the sleeper's parts that are not drawn under it
	};

	struct CoverSpread {
		CoverCloth	cloth;
		std::string error; ///< why there is none: the script's error, or what it wrote that cannot be drawn
	};

	/// One cover's script, ready to run: its Lua state made, the prelude loaded, and the script compiled, once, when
	/// this is made. Each `spread` is then one call of the compiled script. A spread after the script file was saved
	/// readies it again first; an edit to a prelude library is seen by a script made after it (the asset registry's
	/// reload).
	class CoverScript {
	  public:
		explicit CoverScript(const UseCover& cover);
		~CoverScript();
		CoverScript(CoverScript&&) noexcept;
		CoverScript& operator=(CoverScript&&) noexcept;
		CoverScript(const CoverScript&) = delete;
		CoverScript& operator=(const CoverScript&) = delete;

		/// The cloth for `sleeper`. Every draw of math.random follows from `seed`, and a run leaves nothing behind
		/// for the next: one seed and one sleeper give one cloth, whatever ran before.
		[[nodiscard]] CoverSpread spread(const CoverSleeper& sleeper, uint32_t seed);

	  private:
		struct Kept;
		std::unique_ptr<Kept> kept;
	};

} // namespace assets
