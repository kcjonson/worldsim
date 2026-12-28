#pragma once

#include "KindMesh.h"
#include "KindSearch.h"
#include "Solids.h"

#include <globe/Place.h>
#include <globe/PlacePredicates.h>
#include <globe/PlainVector.h>
#include <globe/SpaceGrid.h>
#include <nav/MeshComponents.h>
#include <nav/PathQuery.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

// Where the detailed mesh and the sparse one meet. They share no corner and no triangle: sparse ground runs on underneath
// detailed ground, and at the edge of that there are gates, places that both meshes have ground at, where an animal may go
// over from one to the other.
//
// And round each solid that isn't wholly inside detailed ground there are places to turn, off its outer corners by the
// walker's radius. A way over sparse ground knows of no solid, so it has to be put together of legs that turn there. They are
// kept and searched as gates are, though most have no detailed ground to go over to.

namespace prototype {

	enum Layer : std::uint8_t { kSparse, kDetailed };
	inline constexpr std::array kLayers{kSparse, kDetailed};

	// Both meshes in one state.
	struct TwoMeshes {
		const geometry::globe::KindMesh& sparse;
		const geometry::globe::KindMesh& detailed;
		const Solids&					 solids;

		const geometry::globe::KindMesh& on(Layer layer) const { return layer == kSparse ? sparse : detailed; }
	};

	// The triangle a walker stands on in each mesh, or -1 in one he can't stand in.
	using Footing = std::array<std::int32_t, 2>;

	// An animal's, with every wall and opening in its belief. Where the detailed mesh has ground, what it says goes for both.
	Footing footingOf(const TwoMeshes& meshes, const geometry::globe::Place& place, const geometry::nav::BeliefFilter& belief);

	struct Gate {
		geometry::globe::Place		  place;
		geometry::globe::PlainVector3 spot;
		Footing						  on; // sparse ground always, and -1 for a place to turn that is on no detailed ground
	};

	// One at a spot, if a walker can stand there on sparse ground and has his radius on every side. Adds the work it was.
	std::optional<Gate> gateAt(
		const TwoMeshes&					meshes,
		const geometry::nav::BeliefFilter&	belief,
		const geometry::globe::PlainVector3& spot,
		std::int64_t						radiusMillimeters,
		std::int64_t&						work
	);

	class Seam {
	  public:
		explicit Seam(std::int64_t radiusMillimeters)
			: radiusMillimeters(radiusMillimeters) {}

		// Something changed there, in either mesh or among the solids. Nothing is worked out before `refresh`.
		void note(const geometry::globe::SpaceBox& changed);

		// Makes the gates anew where something changed, so that they are those of these meshes, whatever was there before. It stops
		// once it has done `most` work, as the path search counts it, and goes on from there next time, even if more has changed
		// since. Returns the work, `most` at the most: what its last piece took beyond that comes out of the next time, before
		// anything else. Nothing may be asked of it before it is fresh, which it is once all is made and paid for.
		std::int64_t refresh(
			const TwoMeshes&				   meshes,
			const geometry::nav::BeliefFilter& belief,
			std::int64_t					   most = std::numeric_limits<std::int64_t>::max()
		);
		bool isFresh(const TwoMeshes& meshes) const { return owed == 0 && isMade(meshes); }

		// The spots of the gates that came or went since the last call, or are on another triangle now. Once it is fresh.
		std::vector<geometry::globe::PlainVector3> takeMoved();
		// All the work it has done, paid for or not.
		std::int64_t workDone() const { return done; }
		// How often all of them were made anew.
		std::int64_t wholeTimes() const { return madeWhole; }

		std::size_t gateCount() const { return gates; }

		// Calls `visit` with each gate whose edge or solid has a box that meets this one, in no order to rely on.
		template <typename Visit>
		void eachNear(const geometry::globe::SpaceBox& box, const Visit& visit) const {
			for (const std::int32_t slot : grid.idsIn(box)) {
				for (const Gate& gate : groups[static_cast<std::size_t>(slot)].gates) {
					visit(gate);
				}
			}
		}
		template <typename Visit>
		void each(const Visit& visit) const {
			for (const Group& group : groups) {
				for (const Gate& gate : group.gates) {
					visit(gate);
				}
			}
		}

		// Whether the labels of both meshes and the gates between them leave a way open. For a walker of no width: true may
		// be wrong, and false isn't.
		bool mayReach(const TwoMeshes& meshes, const Footing& from, const Footing& to) const;

	  private:
		using Ends = std::pair<geometry::globe::Place, geometry::globe::Place>;
		// What gates are there for: a link of the detailed ground's edge, or a solid.
		using Origin = std::variant<Ends, OutlineId>;
		struct Group {
			std::optional<Origin> origin; // none for a free slot
			std::vector<Gate>	  gates;
		};
		struct Making {
			const TwoMeshes&				   meshes;
			const geometry::nav::BeliefFilter& belief;
			std::int64_t					   work = 0;
		};

		bool isMade(const TwoMeshes& meshes) const;
		bool isGathered() const { return !isAllChanged && nextChange == changes.size(); }
		void gatherAll(Making& making);
		void gather(const geometry::globe::SpaceBox& changed, Making& making);
		void gatherFrom(const geometry::globe::SpaceBox& changed, Making& making);
		void makeNext(Making& making);

		std::vector<Gate> gatesOf(const Ends& ends, Making& making) const;
		std::vector<Gate>
		turnsRound(const std::vector<geometry::globe::PlainVector3>& corners, const geometry::globe::SpaceBox& box, Making& making) const;
		std::vector<geometry::globe::PlainVector3> cornersOff(const std::vector<geometry::globe::PlainVector3>& corners) const;
		void									   put(const Origin& origin, const geometry::globe::SpaceBox& box, std::vector<Gate> made);
		void									   drop(std::int32_t slot);
		void									   joinLabels(const TwoMeshes& meshes);

		std::int64_t						   radiusMillimeters;
		std::vector<Group>					   groups;
		std::vector<std::int32_t>			   freeSlots;
		std::map<Origin, std::int32_t>		   slotOf; // of those with gates
		geometry::globe::SpaceGrid			   grid;   // by a box round all that a group's gates hang on
		std::size_t							   gates = 0;
		std::vector<geometry::globe::SpaceBox> changes;
		std::size_t							   nextChange = 0;
		bool								   isAllChanged = true;
		std::set<Ends>						   edges;  // to be made anew
		std::uint64_t						   edgesOf = 0; // the detailed mesh's epoch the first of them was found on
		std::set<OutlineId>					   solids; // the same
		std::vector<Gate>					   gone;   // since takeMoved
		std::vector<Gate>					   come;
		std::int64_t						   madeWhole = 0;
		std::int64_t						   done = 0; // work
		std::int64_t						   owed = 0; // and of that, what isn't paid for
		// The sparse mesh's labels, and then the detailed one's: each names the least it is joined to.
		std::vector<std::size_t>			   joined;
		std::size_t							   sparseLabels = 0;
		std::array<std::uint64_t, 2>		   labelEpochs{}; // that `joined` was made of
	};

} // namespace prototype
