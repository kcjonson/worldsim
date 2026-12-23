#pragma once

// What a skeleton figure's mesh is built from (docs/technical/rendering/skeleton-figures.md, sections 5.1 and 5.14):
// its look and its key, and the one way from those to a mesh. The game's frame (FigureDrawing), the asset manager's
// preview (FigureStage), and the Equipped tab's figure all build through here, so what one draws the others do.

#include "world/rendering/PackagedLayout.h"

#include <assets/AssetDefinition.h>
#include <assets/figure/FigureDef.h>
#include <assets/figure/FigureLook.h>
#include <assets/figure/FigureMesh.h>
#include <assets/figure/FigurePose.h>
#include <ecs/components/Body.h>
#include <ecs/figure/WornLooks.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace worldview {

	/// A clip's cycle and a full turn are cut into steps, and a figure is drawn at the nearest: 32 and 64 where a
	/// step shows, fewer at a coarser level, where a step would move nothing on the screen by a pixel.
	[[nodiscard]] uint16_t figurePhaseSteps(float levelPixelsPerMeter);
	[[nodiscard]] uint16_t figureTurnSteps(float levelPixelsPerMeter);

	/// The nearest of `count` steps round a cycle to `share` of it.
	[[nodiscard]] uint16_t figureStep(float share, uint16_t count);
	/// Whether every moment of a clip is one pose.
	[[nodiscard]] bool holdsOnePose(const assets::ClipDef& clip);
	/// A length as a key holds it.
	[[nodiscard]] int32_t keyMillimeters(float meters);

	/// Everything a figure's mesh is built from: a figure keeps the mesh it draws for as long as its key stays.
	struct FigureKey {
		const assets::FigureDef* figure = nullptr;
		/// Who: whoever draws figures numbers each distinct body in each distinct set of garments it draws (an
		/// ecs::Body with the ecs::WornLooks of what is worn), and 0 is the def's base body in its first outfit.
		uint32_t person = 0;
		const assets::ClipDef*	 clip = nullptr;
		/// The stance its mood lays over the clip (ecs::Posture, which the sim settles); null for none, and for a figure lying down.
		const assets::PostureDef* posture = nullptr;
		uint16_t				 phaseStep = 0; ///< 0 for a clip that holds one pose
		uint16_t				 turnStep = 0;
		assets::Viewpoint		 viewpoint = assets::Viewpoint::Game;
		int32_t					 restTopMillimeters = 0;
		int32_t					 handSurfaceMillimeters = kNoHandSurface;
		int32_t					 handForwardMillimeters = 0;
		/// Lying on an item: its turn as it is, since what it lies on is drawn at exactly that turn, and `turnStep` is 0.
		std::optional<float> restTurnRadians;
		/// The cover of that item spread over it, and the seed its cloth is spread by; null and 0 for none.
		const assets::UseCover* cover = nullptr;
		uint32_t				coverSeed = 0;
		/// Seated in an item: the item's def, its turn, and its pivot from the figure's origin on the ground. Its mesh
		/// is cut among that item's depth strips, and `restTurnRadians` is its own turn as it is.
		const assets::AssetDefinition* seat = nullptr;
		uint32_t					   seatTurnQuanta = 0;
		int32_t						   seatAcrossMillimeters = 0;
		int32_t						   seatAlongMillimeters = 0;
		uint8_t					 level = 0;
		/// The box of what he carries in both arms (assets::FigureCarried), which places it and orders his parts about
		/// it: all 0 for nothing. What the thing is does not enter the key.
		int32_t carriedHalfWidthMillimeters = 0;
		int32_t carriedHalfDepthMillimeters = 0;
		int32_t carriedHalfHeightMillimeters = 0;

		static constexpr int32_t kNoHandSurface = INT32_MIN;
		bool					 operator==(const FigureKey&) const = default;
	};

	/// The turn the mesh of `key` is built at.
	[[nodiscard]] float figureTurn(const FigureKey& key);

	struct FigureKeyHash {
		[[nodiscard]] size_t operator()(const FigureKey& key) const;
	};

	/// How a person of `def` looks: no body is the base body, and no worn a figure def's first outfit or a garment def's
	/// garment over the figure's `under` outfit. The def of a figure, or of a garment whose figure is loaded.
	[[nodiscard]] assets::FigureLook personLook(const assets::AssetDefinition& def, const ecs::Body* body, const ecs::WornLooks* worn);

	/// A key and what its mesh is made from that the asset registry works out, read on the main thread: the strips of
	/// the seat, and the running view config. With the look and the cloth it is all a build reads, so while those stay
	/// put the builds below may run on any thread, whatever the registry does meanwhile. The key's figure, clip, and
	/// posture are the look's own figure's; its seat and cover are not read.
	struct FigureBuild {
		FigureKey							 key;
		std::optional<assets::FigureSeat>	 seat;
		std::optional<assets::FigureCarried> carried;
		const assets::ViewConfig*			 view = nullptr; ///< GameViewConfig keeps it for the program's life
	};
	[[nodiscard]] FigureBuild figureBuild(const FigureKey& key);

	/// The mesh of a build's key, whose person looks as `look` does, under `cloth` (null for none).
	[[nodiscard]] assets::FigureMesh buildFigureMesh(const FigureBuild& build, const assets::FigureLook& look, const assets::CoverCloth* cloth = nullptr);
	/// Its outline hulls and slices, at the reference level whatever level the key is.
	[[nodiscard]] assets::FigureMesh buildFigureOutline(const FigureBuild& build, const assets::FigureLook& look, const assets::CoverCloth* cloth = nullptr);
	/// The joints its mesh is built on, true and as drawn.
	[[nodiscard]] assets::FigurePose figurePose(const FigureBuild& build, const assets::FigureLook& look);

	/// The box a packaged item on its crate fills in a carrier's arms: the crate's ground and the taller of the crate
	/// and the item on it, so his head and arms are ordered about what stands in them.
	[[nodiscard]] assets::FigureCarried crateBox(const CratedItem& crated);
	/// The ground under what a mesh carries, from the figure's origin: the mesh gives its middle on the screen.
	[[nodiscard]] glm::vec2 carriedGroundFromFigure(const assets::FigureCarry& carry, const assets::FigureCarried& box);

	/// The depth key of a slice of a seated figure: just after its strip of the item, or for a slice before or after
	/// the whole item, where its parts stand when that is further from the item than its edge. `seatY` and `figureY`
	/// are the item's pivot and the figure's origin down the screen.
	[[nodiscard]] float figureSliceKey(const assets::FigureSlice& slice, float seatY, float figureY);

} // namespace worldview
