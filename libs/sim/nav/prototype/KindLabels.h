#pragma once

#include "SharedVector.h"

#include <core/ScratchArray.h>
#include <nav/MeshComponents.h>
#include <nav/NavMesh.h>

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// The game's nav::MeshComponents on shared pages (SharedVector.h), so that a version's labels share what a patch didn't
// change. What an update works in is kept apart, for one thread to use on one version after another.

namespace geometry::globe {

	using TrianglePages = SharedVector<nav::NavTriangle, 16>;
	using FlagPages = SharedVector<std::uint8_t, 1024>;

	// The triangles labels are made of.
	struct LabelledGround {
		TrianglePages::Reader triangles;
		FlagPages::Reader	  live;
		std::int32_t		  slots = 0;

		const nav::NavTriangle& triangle(std::int32_t id) const { return triangles[static_cast<std::size_t>(id)]; }
		bool					isLive(std::int32_t id) const { return live[static_cast<std::size_t>(id)] != 0; }
	};

	struct LabelScratch {
		struct Attachment {
			nav::ComponentLabel label = nav::kNoComponent;
			std::int32_t		group = -1;
			std::int32_t		triangle = -1;
		};
		// A label's kept ground that ends up in one group class: either listed (a piece the split check flooded to its end) or
		// the rest of the label, never enumerated.
		struct Piece {
			nav::ComponentLabel label = nav::kNoComponent;
			std::int32_t		group = -1;
			std::int32_t		begin = 0; // listed: into pieceTriangles; else into attachments
			std::int32_t		end = 0;
			std::int32_t		size = 0;
			bool				rest = false;
			bool				listed = false;
		};
		struct Side {
			std::int32_t			  group = -1;
			std::vector<std::int32_t> queue; // every triangle it visited, in order
			std::size_t				  head = 0;
		};

		ScratchArray<std::uint64_t>						   marks; // per triangle: stamp << 32 | value
		std::uint32_t									   markStamp = 0;
		std::vector<std::uint8_t>						   lost; // per label: lost triangles this update
		std::vector<nav::ComponentLabel>				   lostLabels;
		std::vector<std::int32_t>						   groupTriangles; // new triangles, by group
		std::vector<std::int32_t>						   groupBegin;
		std::vector<std::int32_t>						   groupParent;
		std::vector<Attachment>							   attachments;
		std::vector<Piece>								   pieces;
		std::vector<std::int32_t>						   pieceTriangles;
		std::vector<Side>								   sides;
		std::vector<std::int32_t>						   flood;
		std::vector<std::int32_t>						   sideParent;
		std::vector<std::int32_t>						   openMembers;
		std::vector<std::pair<std::int32_t, std::int32_t>> byRoot;
	};

	class KindLabels {
	  public:
		KindLabels(ShareWriter& writer, const std::vector<std::int64_t>& openTags);
		KindLabels(const KindLabels& other, const Carry& carry);

		bool passable(const nav::NavTriangle& triangle) const;

		// Brings the labels up to date with a patch, from the ground as it is after it.
		void update(const LabelledGround& ground, std::span<const nav::ChangedTriangle> changes, bool opens, LabelScratch& scratch);

		nav::ComponentLabel label(std::int32_t triangle) const;
		// False when either id is off the mesh or on ground that blocks.
		bool		  sameComponent(std::int32_t one, std::int32_t other) const;
		std::int32_t  componentSize(nav::ComponentLabel label) const { return sizes[static_cast<std::size_t>(label)]; }
		std::uint64_t epoch() const { return connectivityEpoch; } // nav::MeshComponents'

		// SharedVector's.
		void countCopied(const KindLabels& base, CopiedPages& copied) const {
			labels.countCopied(base.labels, copied);
			sizes.countCopied(base.sizes, copied);
			freeLabels.countCopied(base.freeLabels, copied);
		}

	  private:
		class Update;

		std::vector<std::int64_t>			   openTags;
		SharedVector<nav::ComponentLabel, 512> labels; // per triangle slot
		SharedVector<std::int32_t, 128>		   sizes;  // triangles per label, 0 when free
		SharedVector<nav::ComponentLabel, 128> freeLabels;
		std::uint64_t						   connectivityEpoch = nav::nextMeshGeneration();
	};

} // namespace geometry::globe
