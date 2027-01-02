#include "world/rendering/TilledGroundRenderer.h"

#include "world/rendering/RowsCamera.h"

#include <assets/ConstructionRegistry.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/primitives/WorldCamera.h>
#include <fields/RowAxes.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <utility>

namespace worldview {

	namespace {

		// Between two furrows on the screen.
		constexpr float kNoFurrowsPx = 2.0F;
		constexpr float kWholeFurrowsPx = 6.0F;

		// Only builds that fail again and again leave this many.
		constexpr std::size_t kMostKept = 64;

		constexpr float kFurrowSpacingMeters = static_cast<float>(kFurrowSpacingMm) / static_cast<float>(geometry::kMillimetersPerMeter);

		std::optional<TilledGroundMesh> buildPatch(const TilledGroundKey& key) {
			return buildTilledGroundMesh(*key.ground, key.stubble);
		}

		void uploadAll(const std::vector<cedar::TessellatedMesh>& chunks, std::vector<cedar::InstancedMeshHandle>& handles) {
			handles.clear();
			for (const cedar::TessellatedMesh& chunk : chunks) {
				handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk, 1));
			}
		}

		void drawAll(
			std::span<const cedar::InstancedMeshHandle> handles,
			const cedar::Color&							tint,
			const cedar::Primitives::WorldCamera&		camera
		) {
			const cedar::InstanceData instance({0.0F, 0.0F}, 0.0F, 1.0F, tint);
			for (const cedar::InstancedMeshHandle& handle : handles) {
				cedar::Primitives::drawInstanced(handle, &instance, 1, camera);
			}
		}

		// Whether any of `box` is within `reach` of `from`.
		bool isNear(const cedar::Rect& box, const glm::vec2& from, float reach) {
			const float along = std::max({box.x - from.x, from.x - box.x - box.width, 0.0F});
			const float across = std::max({box.y - from.y, from.y - box.y - box.height, 0.0F});
			return std::hypot(along, across) <= reach;
		}

		// What ground of one use is tinted with.
		struct Look {
			cedar::Color soil;
			cedar::Color furrows; // its alpha is their strength, as the straws' is
			cedar::Color straws;
		};

		cedar::Color mixed(const cedar::Color& under, const cedar::Color& over, float share) {
			return {std::lerp(under.r, over.r, share), std::lerp(under.g, over.g, share), std::lerp(under.b, over.b, share)};
		}

		Look lookOf(fields::GroundState state, const cedar::Color& overSoil, float pixelsPerMeter) {
			const assets::TilledGroundStyle& style = assets::ConstructionRegistry::Get().rendering().tilledGround;
			const float						 share = furrowShare(pixelsPerMeter);
			const cedar::Color straws{style.stubbleColor.r, style.stubbleColor.g, style.stubbleColor.b, style.stubbleStrength * share};
			const auto		   look = [&straws, share](const cedar::Color& soil, float strength) -> Look {
				return {.soil = soil, .furrows = {soil.r, soil.g, soil.b, strength * share}, .straws = straws};
			};
			const cedar::Color soil{style.soilColor.r, style.soilColor.g, style.soilColor.b};
			if (state == fields::GroundState::Sown) {
				return look(mixed(soil, overSoil, overSoil.a), style.sownFurrowStrength);
			}
			return look(soil, state == fields::GroundState::Worked ? style.sownFurrowStrength : style.furrowStrength);
		}

		std::optional<Stubble> stubbleOn(fields::GroundState state) {
			if (state != fields::GroundState::Worked) {
				return std::nullopt;
			}
			const assets::TilledGroundStyle& style = assets::ConstructionRegistry::Get().rendering().tilledGround;
			return Stubble{
				.rowMm = std::llround(style.stubbleRowMeters * static_cast<float>(geometry::kMillimetersPerMeter)),
				.strawsPerSquareMeter = style.stubbleStrawsPerSquareMeter,
			};
		}

		/// What the ground of a stretch that is drawn becomes.
		fields::GroundState madeBy(const fields::Stretch& stretch) {
			return stretch.strip.work == fields::StripWork::Reap ? fields::GroundState::Worked : fields::GroundState::Tilled;
		}

		bool isSameStretch(const fields::Stretch& one, const fields::Stretch& other) {
			return one.strip == other.strip && one.from == other.from && one.to == other.to && one.rows == other.rows &&
				   one.ground == other.ground;
		}

	} // namespace

	float furrowShare(float pixelsPerMeter) {
		return std::clamp((kFurrowSpacingMeters * pixelsPerMeter - kNoFurrowsPx) / (kWholeFurrowsPx - kNoFurrowsPx), 0.0F, 1.0F);
	}

	std::size_t TilledGroundKey::Hash::operator()(const TilledGroundKey& key) const noexcept {
		return static_cast<std::size_t>(foundation::hashCombine(key.patch, key.revision));
	}

	TilledGroundRenderer::TilledGroundRenderer()
		: TilledGroundRenderer(buildPatch) {}

	TilledGroundRenderer::TilledGroundRenderer(Builder::BuildFn build)
		: build(std::move(build)) {}

	void TilledGroundRenderer::draw(
		const fields::WorkedGround&	  worked,
		const assets::RenderFrame&	  frame,
		std::span<const cedar::Color> overSoil
	) {
		const std::vector<fields::GroundPatch>& grounds = worked.patches();
		patches.resize(grounds.size());
		if (!builder && !grounds.empty()) {
			builder.emplace(build);
		}
		if (builder) {
			collectFinished();
			uploadBuilt(grounds);
		}
		followStretches(worked);
		dropKept(grounds);

		struct InView {
			const Uploaded*				   mesh;
			cedar::Primitives::WorldCamera camera;
			Look						   look;
		};
		std::vector<InView> inView;
		const auto add = [&](const Uploaded& mesh, const fields::RowAxes& rows, fields::GroundState state, const cedar::Color& over) {
			if (const auto there = rowsInView(rows, mesh.origin, mesh.reachMeters, frame)) {
				inView.push_back({&mesh, there->camera, lookOf(state, over, frame.scale())});
			}
		};
		// Of what is drawn together all of the soil comes first, so that no hem lies over furrows.
		const assets::VisibleBounds view = frame.visible(0.0F);
		const float					viewReach = std::hypot(view.maxX - view.minX, view.maxY - view.minY) / 2.0F;
		const auto					drawInView = [&inView, viewReach] {
			 for (const InView& ground : inView) {
				 drawAll(ground.mesh->soil, ground.look.soil, ground.camera);
			 }
			 for (const InView& ground : inView) {
				 if (ground.look.furrows.a > 0.0F) {
					 drawAll(ground.mesh->furrows, ground.look.furrows, ground.camera);
				 }
			 }
			 for (const InView& ground : inView) {
				 if (ground.look.straws.a <= 0.0F) {
					 continue;
				 }
				 // Close up, most of a field's straws are out of view.
				 for (std::size_t chunk = 0; chunk < ground.mesh->straws.size(); ++chunk) {
					 if (isNear(ground.mesh->strawBoxes[chunk], glm::vec2(ground.camera.position), viewReach)) {
						 drawAll({&ground.mesh->straws[chunk], 1}, ground.look.straws, ground.camera);
					 }
				 }
			 }
			 inView.clear();
		};
		const cedar::Color bare = cedar::Color::transparent();

		const auto addKept = [&](bool isStretch) {
			for (const Kept& old : kept) {
				if (old.joinedTo.has_value() == isStretch) {
					add(old.mesh, old.rows, old.state, bare);
				}
			}
		};

		addKept(false);
		drawInView();

		for (std::size_t index = 0; index < patches.size(); ++index) {
			Patch&					   patch = patches[index];
			const fields::GroundPatch& ground = grounds[index];
			// One build at a time, and the next only once its mesh is laid: ground joined to every moment would never show
			// if each join threw away the build before it.
			if (!patch.building && !patch.built && patch.revision != ground.revision) {
				patch.building = TilledGroundKey{
					.patch = index,
					.revision = ground.revision,
					.ground = std::make_shared<const std::vector<geometry::RegionPolygon>>(ground.ground),
					.stubble = stubbleOn(ground.use.state),
				};
			}
			if (patch.building) {
				builder->want(*patch.building);
			}
			if (!patch.drawn.soil.empty()) {
				add(patch.drawn, ground.rows, ground.use.state, index < overSoil.size() ? overSoil[index] : bare);
			}
		}
		if (builder) {
			builder->endFrame();
		}
		drawInView();

		addKept(true);
		for (ShownStretch& shown : stretches) {
			constexpr double   kLeastMovePx = 0.5;
			const double	   pixelsPerMm = static_cast<double>(frame.scale()) / static_cast<double>(geometry::kMillimetersPerMeter);
			const std::int64_t reached = shown.stretch.reached();
			const bool isMoved = !shown.cutAt || static_cast<double>(std::abs(reached - *shown.cutAt)) * pixelsPerMm >= kLeastMovePx;
			if (isMoved && rowsInView(shown.stretch.rows, shown.drawn.origin, shown.drawn.reachMeters, frame)) {
				cutToReached(shown);
			}
			add(shown.drawn, shown.stretch.rows, madeBy(shown.stretch), bare);
		}
		drawInView();
	}

	void TilledGroundRenderer::followStretches(const fields::WorkedGround& worked) {
		for (auto shown = stretches.begin(); shown != stretches.end();) {
			const fields::Stretch* const now = worked.stretchOn(shown->stretch.strip);
			if (now != nullptr && isSameStretch(*now, shown->stretch)) {
				shown->stretch.workedMm = now->workedMm;
				++shown;
			} else {
				keepJoined(*shown, worked.patches());
				shown = stretches.erase(shown);
			}
		}
		for (const fields::Stretch& stretch : worked.stretches()) {
			if (stretch.strip.work == fields::StripWork::Sow) {
				continue; // it is drawn as the ground it is, till it is Sown
			}
			const bool isShown =
				std::ranges::any_of(stretches, [&stretch](const ShownStretch& shown) { return shown.stretch.strip == stretch.strip; });
			if (!isShown) {
				ShownStretch& added = stretches.emplace_back();
				added.stretch = stretch;
				added.whole = buildTilledGroundMesh({&stretch.ground, 1}, stubbleOn(madeBy(stretch))).value_or(TilledGroundMesh{});
				added.drawn.origin = added.whole.origin;
				added.drawn.reachMeters = added.whole.reachMeters;
			}
		}
	}

	void TilledGroundRenderer::keepJoined(ShownStretch& shown, const std::vector<fields::GroundPatch>& grounds) {
		const auto joined = std::ranges::find_if(grounds, [&shown](const fields::GroundPatch& each) {
			return each.rows == shown.stretch.rows && each.use.state == madeBy(shown.stretch);
		});
		if (joined == grounds.end()) {
			return; // too little was worked
		}
		// All of them: the ground may have been Worked or Sown until now, or be sown already.
		std::vector<Awaited> awaited = notYetDrawn(grounds);
		if (awaited.empty()) {
			return;
		}
		cutToReached(shown); // where it ends, since somebody may go on from there
		keep({
			.mesh = std::move(shown.drawn),
			.rows = shown.stretch.rows,
			.state = madeBy(shown.stretch),
			.joinedTo = static_cast<std::size_t>(std::distance(grounds.begin(), joined)),
			.awaited = std::move(awaited),
		});
	}

	void TilledGroundRenderer::keep(Kept old) {
		if (kept.size() == kMostKept) {
			kept.erase(kept.begin());
		}
		kept.push_back(std::move(old));
	}

	std::vector<TilledGroundRenderer::Awaited> TilledGroundRenderer::notYetDrawn(const std::vector<fields::GroundPatch>& grounds) const {
		std::vector<Awaited> awaited;
		for (std::size_t index = 0; index < grounds.size(); ++index) {
			const std::uint64_t revision = grounds[index].revision;
			if (patches[index].drawnRevision != revision && !patches[index].hasFailed(revision)) {
				awaited.push_back({.patch = index, .revision = revision});
			}
		}
		return awaited;
	}

	void TilledGroundRenderer::dropKept(const std::vector<fields::GroundPatch>& grounds) {
		for (auto old = kept.begin(); old != kept.end();) {
			bool isPassed = false;
			std::erase_if(old->awaited, [&](const Awaited& change) {
				const std::uint64_t drawn = patches[change.patch].drawnRevision;
				isPassed = isPassed || drawn > change.revision;
				return drawn >= change.revision;
			});
			// A patch drawn with a later change may have passed the ground on already, to one not drawn with it yet.
			if (isPassed) {
				old->awaited = notYetDrawn(grounds);
			}
			// A stretch lies over all patches, so one that waits for a failed build hides what is sown there later. The patch that
			// took it is still waited for: without the stretch its ground is bare.
			if (old->joinedTo) {
				std::erase_if(old->awaited, [&](const Awaited& change) {
					return change.patch != *old->joinedTo && patches[change.patch].hasFailed(change.revision);
				});
			}
			old = old->awaited.empty() ? kept.erase(old) : std::next(old);
		}
	}

	void TilledGroundRenderer::collectFinished() {
		for (Builder::Finished& done : builder->takeFinished()) {
			Patch& patch = patches[done.key.patch];
			patch.building.reset();
			patch.revision = done.key.revision;
			// After a build that failed, which is logged there, the mesh before it draws until the patch changes again.
			patch.built = std::move(done.result);
			if (patch.built) {
				patch.rising.origin = patch.built->origin;
				patch.rising.reachMeters = patch.built->reachMeters;
				patch.rising.strawBoxes = std::move(patch.built->strawBoxes);
				patch.builtVertices = 0;
				for (const std::vector<cedar::TessellatedMesh>* chunks :
					 {&patch.built->soil, &patch.built->furrows, &patch.built->straws}) {
					for (const cedar::TessellatedMesh& chunk : *chunks) {
						patch.builtVertices += chunk.vertices.size();
					}
				}
				toUpload.push_back(done.key.patch);
			}
		}
	}

	void TilledGroundRenderer::uploadBuilt(const std::vector<fields::GroundPatch>& grounds) {
		std::size_t spent = 0;
		const auto	upload = [&](const std::vector<cedar::TessellatedMesh>& chunks, std::vector<cedar::InstancedMeshHandle>& handles) {
			 while (handles.size() < chunks.size()) {
				 const cedar::TessellatedMesh& chunk = chunks[handles.size()];
				 const std::size_t			   vertices = chunk.vertices.size();
				 if (spent > 0 && spent + vertices > kTilledChunkVertices) {
					 return false;
				 }
				 spent += vertices;
				 handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk, 1));
			 }
			 return true;
		};
		while (!toUpload.empty()) {
			const auto smallest = std::ranges::min_element(toUpload, {}, [&](std::size_t each) { return patches[each].builtVertices; });
			const std::size_t index = *smallest;
			Patch&			  patch = patches[index];
			if (!upload(patch.built->soil, patch.rising.soil) || !upload(patch.built->furrows, patch.rising.furrows) ||
				!upload(patch.built->straws, patch.rising.straws)) {
				return;
			}
			toUpload.erase(smallest);
			Uploaded before = std::exchange(patch.drawn, std::exchange(patch.rising, {}));
			patch.drawnRevision = patch.revision; // no other is built while one waits here
			patch.built.reset();
			++laid;
			if (before.soil.empty()) {
				continue;
			}
			std::vector<Awaited> awaited = notYetDrawn(grounds);
			std::erase_if(awaited, [index](const Awaited& change) { return change.patch == index; });
			if (!awaited.empty()) {
				keep({
					.mesh = std::move(before),
					.rows = grounds[index].rows,
					.state = grounds[index].use.state,
					.awaited = std::move(awaited),
				});
			}
		}
	}

	void TilledGroundRenderer::cutToReached(ShownStretch& shown) {
		const std::int64_t reached = shown.stretch.reached();
		if (shown.cutAt == reached) {
			return;
		}
		// Past the end work began at is the hem, and past the place it has come to is nothing.
		std::int64_t begun = shown.stretch.from;
		if (reached != begun) {
			begun += reached > begun ? -kSoilHemMm : kSoilHemMm;
		}
		const auto [low, high] = std::minmax(begun, reached);
		const TilledGroundMesh part = partBetween(shown.whole, low, high);
		uploadAll(part.soil, shown.drawn.soil);
		uploadAll(part.furrows, shown.drawn.furrows);
		uploadAll(part.straws, shown.drawn.straws);
		shown.drawn.strawBoxes = part.strawBoxes;
		shown.cutAt = reached;
	}

} // namespace worldview
