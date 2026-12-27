#include "KindLabels.h"

#include <algorithm>
#include <cassert>
#include <numeric>
#include <tuple>

// nav/MeshComponents.cpp says how the update goes, step by step. This is the same with another storage.

namespace geometry::globe {

	using nav::ChangedTriangle;
	using nav::ComponentLabel;
	using nav::kNoComponent;
	using nav::NavTriangle;

	namespace {

		std::size_t index(std::int32_t id) {
			return static_cast<std::size_t>(id);
		}

	} // namespace

	class KindLabels::Update {
	  public:
		Update(KindLabels& kept, const LabelledGround& ground, LabelScratch& scratch)
			: kept(kept),
			  ground(ground),
			  scratch(scratch) {}

		void run(std::span<const ChangedTriangle> changes, bool opens);

	  private:
		using Attachment = LabelScratch::Attachment;
		using Piece = LabelScratch::Piece;
		using Side = LabelScratch::Side;

		bool isPassable(std::int32_t triangle) const { return ground.isLive(triangle) && kept.passable(ground.triangle(triangle)); }

		void newStamp() {
			if (++scratch.markStamp == 0) {
				scratch.marks.zero();
				scratch.markStamp = 1;
			}
		}
		std::int32_t markOf(std::int32_t triangle) const {
			const std::uint64_t mark = scratch.marks[index(triangle)];
			return static_cast<std::uint32_t>(mark >> 32) == scratch.markStamp ? static_cast<std::int32_t>(static_cast<std::uint32_t>(mark))
																			   : -1;
		}
		void setMark(std::int32_t triangle, std::int32_t value) {
			scratch.marks[index(triangle)] = (static_cast<std::uint64_t>(scratch.markStamp) << 32) | static_cast<std::uint32_t>(value);
		}

		std::int32_t newGroup() {
			const auto group = static_cast<std::int32_t>(scratch.groupBegin.size());
			scratch.groupBegin.push_back(static_cast<std::int32_t>(scratch.groupTriangles.size()));
			scratch.groupParent.push_back(group);
			return group;
		}
		std::int32_t findGroup(std::int32_t group) {
			std::vector<std::int32_t>& parent = scratch.groupParent;
			while (parent[index(group)] != group) {
				group = parent[index(group)] = parent[index(parent[index(group)])];
			}
			return group;
		}
		void uniteGroups(std::int32_t one, std::int32_t other) {
			one = findGroup(one);
			other = findGroup(other);
			if (one != other) {
				scratch.groupParent[index(std::max(one, other))] = std::min(one, other);
			}
		}

		ComponentLabel takeLabel() {
			if (!kept.freeLabels.empty()) {
				const ComponentLabel label = kept.freeLabels.back();
				kept.freeLabels.pop_back();
				return label;
			}
			kept.sizes.push_back(0);
			if (scratch.lost.size() < kept.sizes.size()) {
				scratch.lost.resize(kept.sizes.size(), 0);
			}
			return static_cast<ComponentLabel>(kept.sizes.size() - 1);
		}
		void dropTriangles(ComponentLabel label, std::int32_t count) {
			kept.sizes.write(index(label)) -= count;
			if (scratch.lost[index(label)] == 0) {
				scratch.lost[index(label)] = 1;
				scratch.lostLabels.push_back(label);
			}
		}

		void		 checkSplit(ComponentLabel label, std::size_t begin, std::size_t end);
		std::int32_t relabelRest(const Piece& rest, std::int32_t root, ComponentLabel to);
		void		 groupNew(std::span<const ChangedTriangle> changes);

		KindLabels&			  kept;
		const LabelledGround& ground;
		LabelScratch&		  scratch;
	};

	KindLabels::KindLabels(ShareWriter& writer, const std::vector<std::int64_t>& openTags)
		: openTags(openTags),
		  labels(writer, kNoComponent),
		  sizes(writer, 0),
		  freeLabels(writer, 0) {}

	KindLabels::KindLabels(const KindLabels& other, const Carry& carry)
		: openTags(other.openTags),
		  labels(other.labels, carry),
		  sizes(other.sizes, carry),
		  freeLabels(other.freeLabels, carry),
		  connectivityEpoch(other.connectivityEpoch) {}

	bool KindLabels::passable(const NavTriangle& triangle) const {
		return !nav::isCommonKnowledgeTerrainFace(triangle) || std::ranges::find(openTags, triangle.faceBlocker) != openTags.end();
	}

	ComponentLabel KindLabels::label(std::int32_t triangle) const {
		return triangle >= 0 && index(triangle) < labels.size() ? labels[index(triangle)] : kNoComponent;
	}

	bool KindLabels::sameComponent(std::int32_t one, std::int32_t other) const {
		const ComponentLabel first = label(one);
		return first != kNoComponent && first == label(other);
	}

	void KindLabels::update(const LabelledGround& ground, std::span<const ChangedTriangle> changes, bool opens, LabelScratch& scratch) {
		Update(*this, ground, scratch).run(changes, opens);
	}

	// Floods the rest from its meeting triangles in this class. Listed pieces of the same label in the class are relabelled
	// first, so the flood never enters them.
	std::int32_t KindLabels::Update::relabelRest(const Piece& rest, std::int32_t root, ComponentLabel to) {
		const ComponentLabel	   from = rest.label;
		std::vector<std::int32_t>& flood = scratch.flood;
		flood.clear();
		for (std::int32_t at = rest.begin; at < rest.end; ++at) {
			const Attachment& each = scratch.attachments[index(at)];
			if (kept.labels[index(each.triangle)] == from && findGroup(each.group) == root) {
				kept.labels.write(index(each.triangle)) = to;
				flood.push_back(each.triangle);
			}
		}
		for (std::size_t head = 0; head < flood.size(); ++head) {
			for (const std::int32_t neighbor : ground.triangle(flood[head]).neighbor) {
				if (neighbor >= 0 && kept.labels[index(neighbor)] == from) {
					kept.labels.write(index(neighbor)) = to;
					flood.push_back(neighbor);
				}
			}
		}
		return static_cast<std::int32_t>(flood.size());
	}

	void KindLabels::Update::checkSplit(ComponentLabel label, std::size_t begin, std::size_t end) {
		std::vector<Side>&	sides = scratch.sides;
		std::vector<Piece>& pieces = scratch.pieces;
		newStamp();
		// One side per group class the label meets, seeded with its meeting triangles.
		std::size_t sideCount = 0;
		for (std::size_t at = begin; at < end; ++at) {
			const Attachment&  each = scratch.attachments[at];
			const std::int32_t root = findGroup(each.group);
			std::size_t		   side = 0;
			while (side < sideCount && sides[side].group != root) {
				++side;
			}
			if (side == sideCount) {
				if (sides.size() == sideCount) {
					sides.emplace_back();
				}
				sides[side].group = root;
				sides[side].queue.clear();
				sides[side].head = 0;
				++sideCount;
			}
			if (markOf(each.triangle) < 0) {
				setMark(each.triangle, static_cast<std::int32_t>(side));
				sides[side].queue.push_back(each.triangle);
			}
			assert(!sides[side].queue.empty() && "KindLabels: a kept triangle meets two group classes");
		}
		const std::size_t firstPiece = pieces.size();
		const auto		  addRest = [&](std::int32_t group) {
			   std::int32_t listed = 0;
			   for (std::size_t piece = firstPiece; piece < pieces.size(); ++piece) {
				   listed += pieces[piece].size;
			   }
			   pieces.push_back(
				   {label,
					group,
					static_cast<std::int32_t>(begin),
					static_cast<std::int32_t>(end),
					kept.sizes[index(label)] - listed,
					true,
					false}
			   );
		};
		if (sideCount == 1) {
			addRest(sides[0].group);
			return;
		}

		// Sides that meet are joined; a joined side's open count is how many of its members still have triangles to visit.
		std::vector<std::int32_t>& sideParent = scratch.sideParent;
		std::vector<std::int32_t>& openMembers = scratch.openMembers;
		sideParent.resize(sideCount);
		std::iota(sideParent.begin(), sideParent.end(), 0);
		const auto findSide = [&](std::int32_t side) {
			while (sideParent[index(side)] != side) {
				side = sideParent[index(side)];
			}
			return side;
		};
		openMembers.assign(sideCount, 1);
		std::size_t openSides = sideCount;
		const auto	listPiece = [&](std::int32_t root) {
			 const auto first = static_cast<std::int32_t>(scratch.pieceTriangles.size());
			 for (std::size_t side = 0; side < sideCount; ++side) {
				 if (findSide(static_cast<std::int32_t>(side)) == root) {
					 scratch.pieceTriangles.insert(scratch.pieceTriangles.end(), sides[side].queue.begin(), sides[side].queue.end());
				 }
			 }
			 const auto last = static_cast<std::int32_t>(scratch.pieceTriangles.size());
			 pieces.push_back({label, sides[index(root)].group, first, last, last - first, false, true});
		};
		while (openSides > 1) {
			for (std::size_t at = 0; at < sideCount && openSides > 1; ++at) {
				Side& side = sides[at];
				if (side.head >= side.queue.size()) {
					continue;
				}
				const std::int32_t triangle = side.queue[side.head++];
				for (const std::int32_t neighbor : ground.triangle(triangle).neighbor) {
					if (neighbor < 0 || kept.labels[index(neighbor)] != label) {
						continue;
					}
					const std::int32_t mark = markOf(neighbor);
					if (mark < 0) {
						setMark(neighbor, static_cast<std::int32_t>(at));
						side.queue.push_back(neighbor);
						continue;
					}
					const std::int32_t one = findSide(mark);
					const std::int32_t other = findSide(static_cast<std::int32_t>(at));
					if (one != other) {
						assert(openMembers[index(one)] > 0 && openMembers[index(other)] > 0);
						const std::int32_t root = std::min(one, other);
						const std::int32_t gone = std::max(one, other);
						sideParent[index(gone)] = root;
						openMembers[index(root)] += openMembers[index(gone)];
						--openSides;
						uniteGroups(sides[index(one)].group, sides[index(other)].group);
					}
				}
				if (side.head == side.queue.size()) {
					const std::int32_t root = findSide(static_cast<std::int32_t>(at));
					if (--openMembers[index(root)] == 0) {
						--openSides;
						listPiece(root);
					}
				}
			}
		}
		if (openSides == 1) {
			for (std::size_t side = 0; side < sideCount; ++side) {
				const std::int32_t root = findSide(static_cast<std::int32_t>(side));
				if (openMembers[index(root)] > 0) {
					addRest(sides[index(root)].group);
					return;
				}
			}
		}
		// Every flood ran out: the largest listed piece is the rest.
		std::size_t largest = firstPiece;
		for (std::size_t piece = firstPiece + 1; piece < pieces.size(); ++piece) {
			if (pieces[piece].size > pieces[largest].size) {
				largest = piece;
			}
		}
		pieces[largest].rest = true;
	}

	// Floods the new triangles into groups, each with the kept ones beside it.
	void KindLabels::Update::groupNew(std::span<const ChangedTriangle> changes) {
		const auto isCreated = [&](std::int32_t triangle) {
			const auto found = std::ranges::lower_bound(changes, triangle, {}, &ChangedTriangle::id);
			return found != changes.end() && found->id == triangle && (found->why & nav::kTriangleCreated) != 0;
		};
		std::vector<std::int32_t>& groupTriangles = scratch.groupTriangles;
		for (const ChangedTriangle& change : changes) {
			if ((change.why & nav::kTriangleCreated) == 0 || !isPassable(change.id) || markOf(change.id) >= 0) {
				continue;
			}
			const std::int32_t group = newGroup();
			setMark(change.id, group);
			groupTriangles.push_back(change.id);
			for (std::size_t at = index(scratch.groupBegin[index(group)]); at < groupTriangles.size(); ++at) {
				for (const std::int32_t neighbor : ground.triangle(groupTriangles[at]).neighbor) {
					if (neighbor < 0 || !isPassable(neighbor)) {
						continue;
					}
					const std::int32_t mark = markOf(neighbor);
					if (mark == group) {
						continue;
					}
					if (isCreated(neighbor)) {
						setMark(neighbor, group);
						groupTriangles.push_back(neighbor);
						continue;
					}
					if (mark >= 0) {
						uniteGroups(mark, group);
					}
					setMark(neighbor, group);
					scratch.attachments.push_back({kept.labels[index(neighbor)], group, neighbor});
				}
			}
		}
	}

	void KindLabels::Update::run(std::span<const ChangedTriangle> changes, bool opens) {
		std::vector<Attachment>& attachments = scratch.attachments;
		std::vector<Piece>&		 pieces = scratch.pieces;
		bool					 hasMoved = opens;
		kept.labels.growTo(index(ground.slots));
		scratch.marks.growTo(index(ground.slots));
		if (scratch.lost.size() < kept.sizes.size()) {
			scratch.lost.resize(kept.sizes.size(), 0);
		}
		scratch.lostLabels.clear();

		for (const ChangedTriangle& change : changes) {
			if ((change.why & nav::kTriangleFreed) == 0) {
				continue;
			}
			if (const ComponentLabel label = kept.labels[index(change.id)]; label != kNoComponent) {
				kept.labels.write(index(change.id)) = kNoComponent;
				dropTriangles(label, 1);
			}
		}

		newStamp();
		scratch.groupTriangles.clear();
		scratch.groupBegin.clear();
		scratch.groupParent.clear();
		attachments.clear();
		groupNew(changes);
		const auto groupsWithTriangles = static_cast<std::int32_t>(scratch.groupBegin.size());
		for (const ChangedTriangle& change : changes) {
			if ((change.why & nav::kTriangleBorder) == 0 || (change.why & nav::kTriangleCreated) != 0 || !isPassable(change.id) ||
				markOf(change.id) >= 0) {
				continue;
			}
			const ComponentLabel label = kept.labels[index(change.id)];
			if (scratch.lost[index(label)] == 0) {
				continue;
			}
			const std::int32_t group = newGroup();
			setMark(change.id, group);
			attachments.push_back({label, group, change.id});
		}
		scratch.groupBegin.push_back(static_cast<std::int32_t>(scratch.groupTriangles.size()));

		std::ranges::sort(attachments, {}, [](const Attachment& each) { return std::tuple(each.label, each.group, each.triangle); });
		pieces.clear();
		scratch.pieceTriangles.clear();
		for (std::size_t first = 0; first < attachments.size();) {
			const ComponentLabel label = attachments[first].label;
			assert(label != kNoComponent && "KindLabels: kept passable ground without a label");
			std::size_t end = first + 1;
			while (end < attachments.size() && attachments[end].label == label) {
				++end;
			}
			if (scratch.lost[index(label)] == 0) {
				for (std::size_t at = first + 1; at < end; ++at) {
					uniteGroups(attachments[first].group, attachments[at].group);
				}
				pieces.push_back(
					{label,
					 attachments[first].group,
					 static_cast<std::int32_t>(first),
					 static_cast<std::int32_t>(end),
					 kept.sizes[index(label)],
					 true,
					 false}
				);
			} else {
				checkSplit(label, first, end);
			}
			first = end;
		}

		// Each class of joined groups, with the pieces and new triangles it holds.
		std::vector<std::pair<std::int32_t, std::int32_t>>& byRoot = scratch.byRoot;
		byRoot.clear();
		for (std::size_t piece = 0; piece < pieces.size(); ++piece) {
			byRoot.emplace_back(findGroup(pieces[piece].group), static_cast<std::int32_t>(piece));
		}
		for (std::int32_t group = 0; group < groupsWithTriangles; ++group) {
			byRoot.emplace_back(findGroup(group), -1 - group);
		}
		std::ranges::sort(byRoot);
		for (std::size_t first = 0; first < byRoot.size();) {
			std::size_t end = first;
			while (end < byRoot.size() && byRoot[end].first == byRoot[first].first) {
				++end;
			}
			const Piece* keeper = nullptr;
			for (std::size_t at = first; at < end; ++at) {
				if (byRoot[at].second < 0) {
					continue;
				}
				const Piece& piece = pieces[index(byRoot[at].second)];
				if (piece.rest &&
					(keeper == nullptr || piece.size > keeper->size || (piece.size == keeper->size && piece.label < keeper->label))) {
					keeper = &piece;
				}
			}
			hasMoved = hasMoved || keeper == nullptr;
			const ComponentLabel to = keeper != nullptr ? keeper->label : takeLabel();
			// New triangles and listed pieces first, then the rests (see relabelRest). A piece already under the class's label
			// rejoined it through new ground.
			for (const bool rests : {false, true}) {
				for (std::size_t at = first; at < end; ++at) {
					const std::int32_t entry = byRoot[at].second;
					if (entry < 0) {
						if (!rests) {
							const std::int32_t begins = scratch.groupBegin[index(-1 - entry)];
							const std::int32_t ends = scratch.groupBegin[index(-entry)];
							for (std::int32_t made = begins; made < ends; ++made) {
								kept.labels.write(index(scratch.groupTriangles[index(made)])) = to;
							}
							kept.sizes.write(index(to)) += ends - begins;
						}
						continue;
					}
					const Piece& piece = pieces[index(entry)];
					if (piece.label == to || piece.listed == rests) {
						continue;
					}
					std::int32_t moved = 0;
					if (piece.listed) {
						for (std::int32_t listed = piece.begin; listed < piece.end; ++listed) {
							kept.labels.write(index(scratch.pieceTriangles[index(listed)])) = to;
						}
						moved = piece.end - piece.begin;
					} else {
						moved = relabelRest(piece, byRoot[first].first, to);
					}
					hasMoved = true;
					kept.sizes.write(index(to)) += moved;
					dropTriangles(piece.label, moved);
				}
			}
			first = end;
		}

		for (const ComponentLabel label : scratch.lostLabels) {
			scratch.lost[index(label)] = 0;
			if (kept.sizes[index(label)] == 0) {
				kept.freeLabels.push_back(label);
				hasMoved = true;
			}
		}
		if (hasMoved) {
			kept.connectivityEpoch = nav::nextMeshGeneration();
		}
	}

} // namespace geometry::globe
