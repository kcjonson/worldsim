#pragma once

// The stands of crops as they are drawn (docs/technical/crops.md, The look), as groundcover is: one mesh on the GPU for each
// stage and variant of a crop, and lists of places. Where stands are follows from the ground and the planting alone
// (fields/StandLayout.h), so lists are all that is kept, and any of them can be made again at any time. A patch's are split
// into blocks of ground, in metres from a block's middle along its rows, and only blocks in view are sent.
//
// A patch is listed again when its ground changes or a day moves a stand of it to another stage: a few blocks a frame, one
// patch after another, and the lists before draw until all the new ones are there. A stand a reaper has passed is taken out of
// the lists there are, so it goes at their feet and never comes back. Meshes come from the registry's templates,
// which the load makes for every stage of every crop, and go to the GPU one a frame once the crop is first sown, which is
// before it sprouts. Main thread only.

#include "world/rendering/RenderStats.h"

#include <assets/AssetDefinition.h>
#include <assets/TreeTraits.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/RenderFrame.h>
#include <cedar/graphics/Color.h>
#include <cedar/primitives/InstanceData.h>
#include <cedar/vector/Types.h>
#include <core/Vec2i64.h>
#include <fields/CropGrowth.h>
#include <fields/Plantings.h>
#include <fields/RowAxes.h>
#include <fields/StandLayout.h>
#include <fields/WorkedGround.h>

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace worldview {

	/// The ground colonists have worked, and what stands on it.
	struct SownGround {
		const fields::WorkedGround& worked;
		const fields::Plantings&	plantings;
		fields::GrowthPace			pace;
	};

	class CropRenderer {
	  public:
		/// The mesh of one variant of an age class, or null when it has none.
		using ShapeFn = std::function<const cedar::TessellatedMesh*(const assets::AssetDefinition& crop, assets::TreeTraits traits)>;

		/// Stands of one shape, from north to south.
		struct List {
			std::uint8_t					 ageClass = 0;
			std::uint16_t					 variant = 0;
			std::vector<cedar::InstanceData> instances;
		};
		struct Block {
			geometry::Vec2i64 middle; // in the rows
			float			  reachMeters = 0.0F;
			double			  uprightAtTurn = 0.0; // of the ground on the screen, in radians
			double			  orderedAtTurn = 0.0;
			std::vector<List> lists; // by age class, then by variant
		};

		CropRenderer();
		/// Takes each shape from `shapeOf` instead, for tests.
		explicit CropRenderer(ShapeFn shapeOf);

		/// Takes what has changed, and does a frame's share of the work it makes.
		void follow(const SownGround& sown, const assets::RenderFrame& frame);

		/// For each patch, what its stands have faded into at that scale: their colour, and in its alpha how much of the soil
		/// it hides. So a field keeps its colour when it is too far off for its plants.
		[[nodiscard]] std::vector<cedar::Color> overSoil(float pixelsPerMeter) const;

		/// Every block in view, drawn at once.
		void draw(const assets::RenderContext& ctx, RenderStats& stats);

		/// What is drawn of a patch, for tests, and how many blocks have been listed.
		[[nodiscard]] const std::vector<Block>& blocksOf(std::size_t patch) const;
		[[nodiscard]] std::uint64_t				blocksListed() const { return listed; }

	  private:
		struct Stage {
			std::vector<cedar::InstancedMeshHandle> variants;
			float									heightMeters = 0.0F;
			float									reachMeters = 0.0F;
			double									paintedArea = 0.0; // of all the variants, in square metres
			glm::dvec3								painted{0.0};	   // their colours, each times its area
		};

		struct Crop {
			std::vector<Stage> stages; // by age class
			bool			   isWhole = false;
		};

		/// What decides which stage each stand is at.
		struct Growing {
			double		degreeDays = 0.0;
			std::size_t slowest = 0; // the stages begun by the slowest stand there can be
			std::size_t fastest = 0;
			bool		isPastRipe = false;

			[[nodiscard]] bool looksLike(const Growing& other) const;
		};

		struct Lists {
			fields::RowAxes			   rows;
			fields::PlantingId		   planting = fields::kInvalidPlanting;
			std::uint32_t			   crop = 0;
			std::uint64_t			   revision = 0; // of the patch when they were begun
			Growing					   growing;
			std::vector<Block>		   blocks;
			std::vector<std::uint32_t> standsByClass;
			std::uint32_t			   stands = 0; // with those not up yet
		};

		/// A stretch whose stands have gone as far as it was last seen to have come.
		struct Reaped {
			fields::Stretch				 stretch;
			std::int64_t				 slots = 0; // whose middles it had passed, counted from the rows' origin
			std::optional<std::uint64_t> endedAt;	// the patch's revision when it was gone: lists from then on are without its ground
		};

		struct Patch {
			std::optional<Lists>			shown;
			std::optional<Lists>			next;
			std::vector<fields::StandBlock> toList; // for `next`
			std::vector<Reaped>				reaped;
			bool							isToBeListedAgain = false; // stands are out of `shown` on ground that was not cut after all
		};

		void		followReaping(const fields::WorkedGround& worked);
		static void takeOutPassed(Lists& lists, const fields::Stretch& stretch);

		/// Uploads one more of the crop's meshes.
		void uploadNext(Crop& crop, const assets::AssetDefinition& plant) const;
		void listBlock(
			Lists&										lists,
			const std::vector<geometry::RegionPolygon>& ground,
			const assets::AssetDefinition&				plant,
			const fields::StandBlock&					block,
			const assets::RenderFrame&					frame
		) const;

		ShapeFn									shapeOf;
		std::unordered_map<std::uint32_t, Crop> crops;
		std::vector<Patch>						patches; // as WorkedGround has them
		std::deque<std::size_t>					queue;	 // the patches with lists to make, the first changed first
		std::uint64_t							listed = 0;
	};

} // namespace worldview
