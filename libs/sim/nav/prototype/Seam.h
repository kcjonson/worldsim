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
#include <map>
#include <optional>
#include <utility>
#include <vector>

// Where the detailed mesh and the sparse one meet. They share no corner and no triangle: sparse ground runs on underneath
// detailed ground, and at the edge of that there are gates, places that both meshes have ground at, where an animal may go
// over from one to the other.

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
		Footing						  on;
	};

	class Seam {
	  public:
		explicit Seam(std::int64_t radiusMillimeters)
			: radiusMillimeters(radiusMillimeters) {}

		// Something changed there, in either mesh or among the solids. Nothing is worked out before `refresh`.
		void note(const geometry::globe::SpaceBox& changed);

		// Makes the gates anew where something changed, so that they are those of these meshes, whatever was there before.
		// Returns the work it did, as the path search counts it.
		std::int64_t refresh(const TwoMeshes& meshes, const geometry::nav::BeliefFilter& belief);

		std::size_t gateCount() const { return gates; }

		// Calls `visit` with each gate of an edge whose box meets this one, in no order to rely on.
		template <typename Visit>
		void eachNear(const geometry::globe::SpaceBox& box, const Visit& visit) const {
			for (const std::int32_t slot : grid.idsIn(box)) {
				for (const Gate& gate : edges[static_cast<std::size_t>(slot)].gates) {
					visit(gate);
				}
			}
		}
		template <typename Visit>
		void each(const Visit& visit) const {
			for (const Edge& edge : edges) {
				for (const Gate& gate : edge.gates) {
					visit(gate);
				}
			}
		}

		// Whether the labels of both meshes and the gates between them leave a way open. For a walker of no width: true may
		// be wrong, and false isn't.
		bool mayReach(const TwoMeshes& meshes, const Footing& from, const Footing& to) const;

	  private:
		using Ends = std::pair<geometry::globe::Place, geometry::globe::Place>;
		// A link of the detailed ground's edge.
		struct Edge {
			std::optional<Ends> ends; // none for a free slot
			std::vector<Gate>	gates;
		};

		void makeGates(Edge& edge, const TwoMeshes& meshes, const geometry::nav::BeliefFilter& belief, std::int64_t& work) const;
		void joinLabels(const TwoMeshes& meshes);
		std::size_t rootOf(std::size_t label) const;

		std::int64_t								  radiusMillimeters;
		std::vector<Edge>							  edges;
		std::vector<std::int32_t>					  freeEdges;
		std::map<Ends, std::int32_t>				  edgeAt;
		geometry::globe::SpaceGrid					  grid; // by a box round each edge and its gates
		std::size_t									  gates = 0;
		std::vector<geometry::globe::SpaceBox>		  changes;
		bool										  isAllChanged = true;
		std::vector<std::size_t>					  joined;		 // the sparse mesh's labels, and then the detailed one's
		std::size_t									  sparseLabels = 0;
		std::array<std::uint64_t, 2>				  labelEpochs{}; // that `joined` was made of
	};

} // namespace prototype
