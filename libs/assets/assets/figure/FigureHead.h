#pragma once

// A figure's head (docs/technical/rendering/skeleton-figures.md, sections 4.5, 4.6, and 5.6): one ellipsoid, the face
// and hair painted on its surface, and the lumps hung on it, all as functions of how far the head faces the viewer.

#include "assets/ViewProjection.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigurePose.h"
#include "assets/figure/HeadCloth.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace assets {

	/// An ellipsoid in the world: its centre, its radii along its axes, and the axes (unit, square to each other).
	struct Ellipsoid {
		glm::vec3				 centre{0.0F};
		glm::vec3				 radii{0.0F};
		std::array<glm::vec3, 3> axes{};
	};

	/// The viewer's direction in the ellipsoid's own unit-sphere frame: a surface direction `q` is seen when
	/// `dot(q, seenNormal) >= 0`.
	[[nodiscard]] glm::vec3 seenNormal(const Ellipsoid& volume, const ViewProjection& view);

	/// The point of the surface in direction `direction` (a unit vector on the axes; longer reaches beyond it).
	[[nodiscard]] glm::vec3 surfacePoint(const Ellipsoid& volume, glm::vec3 direction);

	/// The ellipsoid's outline on the screen, `count` points, in view metres.
	[[nodiscard]] std::vector<glm::vec2> outlineOf(const Ellipsoid& volume, int count, const ViewProjection& view);

	/// A lump on an ellipsoid as the viewer sees it, in view metres.
	struct LumpSeen {
		/// A run of the line where the two surfaces meet that is in sight.
		struct Run {
			std::vector<glm::vec2> meeting;
			std::vector<glm::vec2> edge; ///< the ellipsoid's outline over the lump from one end of it to the other, point for point
		};
		std::vector<glm::vec2> outline;		   ///< of what stands out of the ellipsoid
		bool				   toward = false; ///< its middle is on the side the viewer sees, and all of `outline` is in sight
		/// Of a lump that is not `toward`: over the ellipsoid, what is between a run and its edge is in sight.
		std::vector<Run> runs;
		float			 hidden = 0.0F; ///< 1 until some of it comes into sight over the ellipsoid, down to 0 as its middle does
	};

	/// The lump of `radii` on the axes of `volume` at `direction`, its lines of about `count` points. What is seen of it
	/// changes smoothly as it comes round.
	[[nodiscard]] LumpSeen lumpSeen(const Ellipsoid& volume, glm::vec3 direction, glm::vec3 radii, int count, const ViewProjection& view);

	/// A direction on a head: bearing from its front toward its left, and elevation above its equator, in degrees.
	[[nodiscard]] glm::vec3 headDirection(float bearingDegrees, float elevationDegrees);

	enum class HeadPaintKind : uint8_t {
		Fill,  ///< one closed shape, star-shaped about its middle
		Line,  ///< a stroke, cut into the runs that are seen
		Quads, ///< four directions a quad
	};

	/// One thing painted on the head's surface, as directions on it.
	struct HeadPaint {
		HeadPaintKind		   kind = HeadPaintKind::Fill;
		std::vector<glm::vec3> directions;
		cedar::Color		   color;
		float				   width = 0.0F; ///< a line's, metres
	};

	/// An ellipsoid hung on the head: an ear, the nose, a mass of hair.
	struct HeadLump {
		glm::vec3	 direction{0.0F}; ///< where on the head, times its reach
		glm::vec3	 radii{0.0F};
		cedar::Color color;
		bool		 flat = false; ///< one tone
		bool		 behind = false; ///< drawn behind the head at every turn: a beard's mass under the chin
		bool		 hair = false; ///< a mass of hair: those drawn together show no rim between them
		bool		 blend = false;	   ///< it has its rim only where it is outside the head's outline
		bool		 rimUnder = false; ///< its rim is under it and the head, so only the outer half shows and none on the face
	};

	struct FigureHead {
		glm::vec3			   radii{0.0F};
		cedar::Color		   skin;
		std::vector<HeadPaint> paint; ///< in painting order
		std::vector<HeadLump>  lumps;
	};

	/// A helmet on the head (a garment's <cover>), with the lines the level draws: the head's cover is the helmet's, in
	/// its colour along its edge, and the hair and ears under it are not drawn.
	struct HeadHelmet {
		const HairEdgeDef* edge = nullptr;
		float			   scale = 1.0F; ///< the head's ellipsoid under it, times this
		cedar::Color	   color;
		cedar::Color	   trim;
		const GarmentCoverDef* marks = nullptr; ///< the sizes of the lines below
		bool			   edgeLine = false;
		bool			   ridge = false;
		bool			   nasal = false;
	};

	struct HeadArgs {
		const FigureDef&	 figure;
		const FigureBody&	 body;
		const ExpressionDef& expression;
		float				 strength = 0.0F; ///< FigurePose's
		float				 away = 0.0F;
		float				 steepCheats = 1.0F; ///< ViewProjection's
		std::array<glm::vec3, 3> headAxes{}; ///< FigurePose's, for the hair's shine, which stays where the light is
		glm::vec3			 light{0.0F, 0.0F, 1.0F}; ///< ViewProjection's
		cedar::Color		 outlineColor; ///< the view's part outline colour: the lashes, lid lines, and a helmet's edge
		float				 pixelsPerMeter = 0.0F; ///< the detail level's density: what its lod tags are read against
		int					 coverColumns = 60;
		int					 coverRows = 3;
		const HeadHelmet*	 helmet = nullptr; ///< null for a bare head
		std::span<const HeadClothLayer> cloth; ///< the drawn cloth on it: an ear or a mass of hair under it is left out
	};

	[[nodiscard]] FigureHead describeHead(const HeadArgs& args);

	/// A style's fall at one pose: a loft from the back of the skull to a point on the back.
	struct HairFall {
		glm::vec3				start{0.0F};
		glm::vec3				end{0.0F};
		std::vector<SectionKey> keys;
		cedar::Color			color;
	};

	struct HairFallArgs {
		const FigureDef&  figure;
		const FigureBody& body;
		const FigurePose& pose;
		float			  wornOnBack = 0.0F; ///< the stand-off of what the back wears where the fall lies on it
		bool			  covered = false;	 ///< under a helmet or a hat it leaves the skull lower and further back
		float			  pixelsPerMeter = 0.0F;
	};

	/// The fall of the body's hair style; none for a style with no <fall> and at a level its fall is not drawn at.
	[[nodiscard]] std::optional<HairFall> hairFall(const HairFallArgs& args);

	/// A colour's brightness, 0 to 255, as the face's rules read it.
	[[nodiscard]] float luminance(cedar::Color color);

} // namespace assets
