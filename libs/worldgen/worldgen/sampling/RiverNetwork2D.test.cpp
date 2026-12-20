// RiverNetwork2D tests — 2D channel synthesis from the coarse drainage graph.
//
// Worlds are built synthetically: an all-land disk around (0,0) with a small
// ocean "mouth", and a river chain walked greedily tile-to-tile toward the
// mouth (downhill + kFlagRiver + increasing flowAccum set by hand). The full
// PlanetGenerator pipeline is never run here.

#include "worldgen/sampling/RiverNetwork2D.h"

#include "worldgen/data/PlanetParams.h"
#include "worldgen/data/WorldData.h"
#include "worldgen/sampling/MainSheet.test.h"
#include "worldgen/sampling/SheetMapping.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <limits>
#include <memory>
#include <unordered_set>
#include <vector>

namespace worldgen {

namespace {

constexpr uint32_t kSubdivision = 24;  // 5762 tiles, ~300 km tile width
constexpr float kLand = 500.0f;        // meters above sea level
constexpr float kOcean = -3000.0f;

double dot(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

std::shared_ptr<GeneratedWorld> makeLandWorld() {
    auto world = std::make_shared<GeneratedWorld>();
    world->params.gridSubdivision = kSubdivision;
    world->params.seed = 0x5151ABCDULL;
    setPlanet(*world, world->params);
    world->grid = std::make_shared<SphereGrid>(kSubdivision);
    world->data.allocate(world->grid->tileCount());
    world->seaLevelMeters = 0.0f;
    world->validFields = static_cast<uint32_t>(WorldField::Elevation) |
                         static_cast<uint32_t>(WorldField::Flags) |
                         static_cast<uint32_t>(WorldField::FlowAccum) |
                         static_cast<uint32_t>(WorldField::Downhill);
    for (TileId t = 0; t < world->grid->tileCount(); ++t) {
        world->data.elevation[t] = kLand;
        world->data.biome[t] = static_cast<uint8_t>(Biome::TemperateGrassland);
    }
    return world;
}

// Greedily walk neighbor-to-neighbor from source toward mouth, flagging each step
// as a river with increasing flow. Returns the ordered chain of river tiles
// (mouth excluded). The mouth tile is set to ocean.
std::vector<TileId> buildRiver(GeneratedWorld& world, double srcLat, double srcLon,
                               double mouthLat, double mouthLon,
                               float startFlow = 6.0f, float flowStep = 4.0f) {
    const SphereGrid& grid = *world.grid;
    const TileId mouth = grid.fromLatLon(mouthLat, mouthLon);
    world.data.elevation[mouth] = kOcean;
    world.data.flags[mouth] = kFlagOcean;
    world.data.biome[mouth] = static_cast<uint8_t>(Biome::Ocean);

    const Vec3d target = grid.tileCenter(mouth);
    std::vector<TileId> chain;
    std::unordered_set<TileId> visited;

    TileId cur = grid.fromLatLon(srcLat, srcLon);
    float flow = startFlow;  // >= ~7.4 makes a channel wide enough (>3 m) to grow feeders
    for (int guard = 0; guard < 10000; ++guard) {
        if (cur == mouth || !visited.insert(cur).second) break;

        std::array<TileId, 6> nbrs{};
        const uint32_t count = grid.neighbors(cur, nbrs);

        // Closest neighbor to the mouth (max dot with the target direction).
        int bestIdx = -1;
        double bestDot = -2.0;
        for (uint32_t i = 0; i < count; ++i) {
            const double d = dot(grid.tileCenter(nbrs[i]), target);
            if (d > bestDot) { bestDot = d; bestIdx = static_cast<int>(i); }
        }
        if (bestIdx < 0) break;

        world.data.flags[cur] |= kFlagRiver;
        world.data.flowAccum[cur] = flow;
        world.data.downhill[cur] = static_cast<uint8_t>(bestIdx);
        chain.push_back(cur);
        flow += flowStep;

        cur = nbrs[bestIdx];
    }
    return chain;
}

WorldPos2d tilePos(const GeneratedWorld& world, const SheetMapping& proj, TileId t) {
    double lat = 0.0;
    double lon = 0.0;
    world.grid->latLonOf(t, lat, lon);
    return test_support::sheetPos(proj, {lat, lon});
}

} // namespace

TEST(RiverNetwork2DWidth, MonotonicAndClamped) {
    EXPECT_FLOAT_EQ(RiverNetwork2D::channelWidthMeters(0.0f), 0.6f);   // clamped to min (trickle)
    EXPECT_GE(RiverNetwork2D::channelWidthMeters(10.0f), 0.6f);
    EXPECT_FLOAT_EQ(RiverNetwork2D::channelWidthMeters(1e9f), 110.0f); // clamped to max (kMaxWidth)
    // Strictly increasing in the unclamped band.
    EXPECT_LT(RiverNetwork2D::channelWidthMeters(10.0f),
              RiverNetwork2D::channelWidthMeters(100.0f));
    EXPECT_LT(RiverNetwork2D::channelWidthMeters(100.0f),
              RiverNetwork2D::channelWidthMeters(1000.0f));
}

TEST(RiverNetwork2D, RiverTileCentersSampleAsRiver) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0);
    ASSERT_GE(chain.size(), 5u);

    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);

    for (TileId t : chain) {
        WorldPos2d p = tilePos(*world, proj, t);
        auto s = net.sampleAt(p.x, p.y);
        EXPECT_TRUE(s.isRiver) << "tile " << t << " center should be inside its channel";
        EXPECT_GT(s.widthMeters, 0.0f);
    }
}

TEST(RiverNetwork2D, WidthGrowsDownstream) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0);
    ASSERT_GE(chain.size(), 6u);

    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);

    // Sampled channel width at the headwater vs near the mouth (flow increases
    // monotonically along the chain).
    WorldPos2d head = tilePos(*world, proj, chain.front());
    WorldPos2d foot = tilePos(*world, proj, chain.back());
    float headW = net.sampleAt(head.x, head.y).widthMeters;
    float footW = net.sampleAt(foot.x, foot.y).widthMeters;
    EXPECT_GT(footW, headW);
}

TEST(RiverNetwork2D, ChannelIsContinuousAcrossASplitBox) {
    // A river point sampled from a tiny box (a chunk) must still be a river: the
    // channel does not vanish when only a local window is gathered. Sampling on
    // both sides of an arbitrary boundary line proves cross-chunk continuity.
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0);
    ASSERT_GE(chain.size(), 5u);

    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);

    TileId mid = chain[chain.size() / 2];
    WorldPos2d p = tilePos(*world, proj, mid);
    // The center is covered; so are points a meter to either side along x.
    EXPECT_TRUE(net.sampleAt(p.x, p.y).isRiver);
    EXPECT_TRUE(net.sampleAt(p.x - 1.0, p.y).isRiver);
    EXPECT_TRUE(net.sampleAt(p.x + 1.0, p.y).isRiver);
}

TEST(RiverNetwork2D, DryGroundFarFromRiverIsNotRiver) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0);
    ASSERT_GE(chain.size(), 5u);

    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);

    // A point ~100 km off the equatorial chain, well outside any channel.
    WorldPos2d p = tilePos(*world, proj, chain[chain.size() / 2]);
    auto s = net.sampleAt(p.x, p.y + 100000.0);
    EXPECT_FALSE(s.isRiver);
}

// The headline seamlessness invariant: geometry is identical where two different
// query boxes overlap, so adjacent chunks render a continuous river. Every segment
// lying fully inside the overlap of two offset boxes must appear bit-for-bit in
// both gathers (box-culling may only DROP segments, never alter their geometry).
TEST(RiverNetwork2D, OverlappingBoxesAgreeOnGeometry) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0, 400.0f, 0.0f); // wide -> feeders too
    ASSERT_GE(chain.size(), 5u);
    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);
    const WorldPos2d c = tilePos(*world, proj, chain[chain.size() / 2]);

    std::vector<RiverNetwork2D::Segment> a;
    std::vector<RiverNetwork2D::Segment> b;
    net.gatherSegments(c.x - 3000.0, c.y - 3000.0, c.x + 1000.0, c.y + 1000.0, a);
    net.gatherSegments(c.x - 1000.0, c.y - 1000.0, c.x + 3000.0, c.y + 3000.0, b);
    ASSERT_FALSE(a.empty());
    ASSERT_FALSE(b.empty());

    // Region common to both boxes.
    const double oMinX = c.x - 1000.0;
    const double oMinY = c.y - 1000.0;
    const double oMaxX = c.x + 1000.0;
    const double oMaxY = c.y + 1000.0;
    auto fullyInsideOverlap = [&](const RiverNetwork2D::Segment& s) {
        return std::min(s.x0, s.x1) >= oMinX && std::max(s.x0, s.x1) <= oMaxX &&
               std::min(s.y0, s.y1) >= oMinY && std::max(s.y0, s.y1) <= oMaxY;
    };
    auto sameSeg = [](const RiverNetwork2D::Segment& p, const RiverNetwork2D::Segment& q) {
        return p.x0 == q.x0 && p.y0 == q.y0 && p.x1 == q.x1 && p.y1 == q.y1 &&
               p.halfWidth0 == q.halfWidth0 && p.halfWidth1 == q.halfWidth1 && p.s0 == q.s0 && p.s1 == q.s1;
    };

    int matched = 0;
    for (const auto& s : a) {
        if (!fullyInsideOverlap(s)) continue;
        bool found = false;
        for (const auto& t : b) {
            if (sameSeg(s, t)) { found = true; break; }
        }
        EXPECT_TRUE(found) << "a segment inside the overlap is missing or differs in the other box's gather";
        if (found) ++matched;
    }
    EXPECT_GT(matched, 0) << "expected shared channel/feeder geometry in the overlap region";
}

TEST(RiverNetwork2D, GatherIsDeterministic) {
    auto worldA = makeLandWorld();
    auto chainA = buildRiver(*worldA, 0.0, -30.0, 0.0, 30.0);
    auto worldB = makeLandWorld();
    auto chainB = buildRiver(*worldB, 0.0, -30.0, 0.0, 30.0);
    ASSERT_EQ(chainA.size(), chainB.size());

    RiverNetwork2D netA(worldA, test_support::mainSheetOf(*worldA));
    RiverNetwork2D netB(worldB, test_support::mainSheetOf(*worldB));

    std::vector<RiverNetwork2D::Segment> a;
    std::vector<RiverNetwork2D::Segment> b;
    netA.gatherSegments(-2.0e6, -2.0e6, 2.0e6, 2.0e6, a);
    netB.gatherSegments(-2.0e6, -2.0e6, 2.0e6, 2.0e6, b);

    ASSERT_FALSE(a.empty());
    ASSERT_EQ(a.size(), b.size());
    for (size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].x0, b[i].x0);
        EXPECT_EQ(a[i].y0, b[i].y0);
        EXPECT_EQ(a[i].x1, b[i].x1);
        EXPECT_EQ(a[i].y1, b[i].y1);
        EXPECT_EQ(a[i].halfWidth0, b[i].halfWidth0);
        EXPECT_EQ(a[i].halfWidth1, b[i].halfWidth1);
    }
}

// A wide river sprouts procedural feeder streams; a thin one (below the feeder
// width gate) does not, so the wide gather has many more segments.
TEST(RiverNetwork2D, WideRiverGrowsFeeders) {
    auto wide = makeLandWorld();
    auto wchain = buildRiver(*wide, 0.0, -30.0, 0.0, 30.0, 400.0f, 0.0f);
    auto thin = makeLandWorld();
    auto tchain = buildRiver(*thin, 0.0, -30.0, 0.0, 30.0, 6.0f, 0.0f);
    ASSERT_GE(wchain.size(), 5u);
    ASSERT_EQ(wchain.size(), tchain.size());

    RiverNetwork2D wnet(wide, test_support::mainSheetOf(*wide));
    RiverNetwork2D tnet(thin, test_support::mainSheetOf(*thin));
    const SheetMapping proj = test_support::mainSheetOf(*wide);
    const WorldPos2d c = tilePos(*wide, proj, wchain[wchain.size() / 2]);
    const double r = 2000.0;

    std::vector<RiverNetwork2D::Segment> ws;
    std::vector<RiverNetwork2D::Segment> ts;
    wnet.gatherSegments(c.x - r, c.y - r, c.x + r, c.y + r, ws);
    tnet.gatherSegments(c.x - r, c.y - r, c.x + r, c.y + r, ts);

    EXPECT_GT(ts.size(), 0u) << "the river channel itself should render";
    EXPECT_GT(ws.size(), ts.size() + 50)
        << "a wide river should sprout many feeder segments a thin one does not";
}

// Feeders taper from the parent width at the confluence to a true trickle --
// RiverNetwork2D no longer floors any emitted half-width (the render-grid floor
// now lives with the tile rasterizer, ChunkSampleResult::riverHalfWidthAt). The
// wide trunk stays wide.
TEST(RiverNetwork2D, FeedersTaperToTrickle) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0, 400.0f, 0.0f);
    ASSERT_GE(chain.size(), 5u);
    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);
    const WorldPos2d c = tilePos(*world, proj, chain[chain.size() / 2]);
    const double r = 2000.0;

    std::vector<RiverNetwork2D::Segment> segs;
    net.gatherSegments(c.x - r, c.y - r, c.x + r, c.y + r, segs);
    ASSERT_FALSE(segs.empty());

    float minHalf = 1e9f;
    float maxHalf = 0.0f;
    for (const auto& s : segs) {
        minHalf = std::min({minHalf, s.halfWidth0, s.halfWidth1});
        maxHalf = std::max({maxHalf, s.halfWidth0, s.halfWidth1});
    }
    EXPECT_GT(minHalf, 0.0f) << "a trickle is still a channel, never zero or negative width";
    EXPECT_LT(minHalf, 0.4f)
        << "feeder spring ends should taper to a true trickle, well under the old 0.8 m render floor";
    EXPECT_GE(maxHalf, 5.0f) << "the wide trunk should remain wide";
}

// A river's headwater is a convergence of springs: even a thin head (below the
// along-channel feeder gate) sprouts streams that run into the upstream hemisphere
// and fan to both banks. The channel flows *downstream* from the source, so any
// water upstream of it can only be a spring -- a clean discriminator independent
// of the channel's own meander.
TEST(RiverNetwork2D, HeadwaterSproutsConvergingSprings) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0); // default thin flow
    ASSERT_GE(chain.size(), 5u);
    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);

    const WorldPos2d src = tilePos(*world, proj, chain.front());
    const WorldPos2d nxt = tilePos(*world, proj, chain[1]);
    double ux = nxt.x - src.x;
    double uy = nxt.y - src.y;
    const double ulen = std::sqrt(ux * ux + uy * uy);
    ASSERT_GT(ulen, 0.0);
    ux /= ulen;
    uy /= ulen;
    const double perpx = -uy;
    const double perpy = ux;

    const double r = 1500.0;
    std::vector<RiverNetwork2D::Segment> segs;
    net.gatherSegments(src.x - r, src.y - r, src.x + r, src.y + r, segs);
    ASSERT_FALSE(segs.empty());

    bool leftBank = false;
    bool rightBank = false;
    for (const auto& s : segs) {
        const double xs[2] = {s.x0, s.x1};
        const double ys[2] = {s.y0, s.y1};
        for (int i = 0; i < 2; ++i) {
            const double along = (xs[i] - src.x) * (-ux) + (ys[i] - src.y) * (-uy);
            const double lateral = (xs[i] - src.x) * perpx + (ys[i] - src.y) * perpy;
            if (along > 8.0) { // upstream of the source: only a spring can be here
                if (lateral > 12.0) leftBank = true;
                if (lateral < -12.0) rightBank = true;
            }
        }
    }
    EXPECT_TRUE(leftBank && rightBank)
        << "a headwater should be fed by springs from both banks, upstream of the source";
}

// Every feeder segment carries the same orientation contract as a trunk segment
// (RiverNetwork2D.h): (x0,y0) upstream (toward the spring), (x1,y1) downstream
// (toward the confluence with the parent channel). Isolate feeder segments the
// same way HeadwaterSproutsConvergingSprings does -- the spring-ward endpoint
// strictly upstream of the source, a place only a feeder can reach -- and check
// the width trend and the confluence location against that orientation. Only
// x0 is required upstream: the mouth-ward endpoint (x1) of the segment nearest
// the confluence sits right at the anchor point near the source itself, so
// requiring it upstream too would exclude exactly the segment that proves the
// mouth end lands at the parent.
TEST(RiverNetwork2D, FeederSegmentsOrientedSpringToMouth) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0);
    ASSERT_GE(chain.size(), 5u);
    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);

    const WorldPos2d src = tilePos(*world, proj, chain.front());
    const WorldPos2d nxt = tilePos(*world, proj, chain[1]);
    double ux = nxt.x - src.x;
    double uy = nxt.y - src.y;
    const double ulen = std::sqrt(ux * ux + uy * uy);
    ASSERT_GT(ulen, 0.0);
    ux /= ulen;
    uy /= ulen;

    auto alongOf = [&](double x, double y) { return (x - src.x) * (-ux) + (y - src.y) * (-uy); };

    const double r = 1500.0;
    std::vector<RiverNetwork2D::Segment> segs;
    net.gatherSegments(src.x - r, src.y - r, src.x + r, src.y + r, segs);
    ASSERT_FALSE(segs.empty());

    double sumHw0 = 0.0;
    double sumHw1 = 0.0;
    int    count = 0;
    double minMouthDistToSrc = std::numeric_limits<double>::max();
    for (const auto& s : segs) {
        if (alongOf(s.x0, s.y0) <= 8.0) continue; // trunk, not a feeder: x0 never reaches upstream of the source
        sumHw0 += s.halfWidth0;
        sumHw1 += s.halfWidth1;
        ++count;
        const double dx = s.x1 - src.x;
        const double dy = s.y1 - src.y;
        minMouthDistToSrc = std::min(minMouthDistToSrc, std::sqrt(dx * dx + dy * dy));
    }
    ASSERT_GT(count, 0) << "expected feeder segments upstream of the headwater source";
    EXPECT_GE(sumHw1 / count, sumHw0 / count)
        << "half-width should not decrease, on average, toward (x1,y1): x1 is the mouth end";
    // Generous on purpose: the along>8 filter itself discards a step or two near
    // the boundary (a feeder can leave at a steep angle to the trunk, so one
    // ~11 m step is only a few meters of upstream projection), which pushes the
    // nearest *surviving* segment's mouth-ward point out from the true anchor.
    // What this proves is orientation, not the exact confluence offset (already
    // covered by HeadwaterSproutsConvergingSprings): the mouth end sits close to
    // the source, nowhere near the spring end tens to hundreds of meters out.
    EXPECT_LT(minMouthDistToSrc, 30.0)
        << "the feeder segment nearest the source should end (x1,y1) right at the confluence";
}

// The local per-point query (which gathers only a small box, as a chunk does)
// must agree with a single large gather, proving feeders are not dropped by
// chunk-local gathering -- i.e. they are continuous across chunk seams.
TEST(RiverNetwork2D, FeederGatherIsLocallyConsistent) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0, 400.0f, 0.0f);
    ASSERT_GE(chain.size(), 5u);
    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);
    const WorldPos2d c = tilePos(*world, proj, chain[chain.size() / 2]);

    std::vector<RiverNetwork2D::Segment> big;
    net.gatherSegments(c.x - 3000.0, c.y - 3000.0, c.x + 3000.0, c.y + 3000.0, big);
    auto coveredByBig = [&](double x, double y) {
        for (const auto& s : big) {
            const double dx = s.x1 - s.x0;
            const double dy = s.y1 - s.y0;
            const double len2 = dx * dx + dy * dy;
            double t = 0.0;
            if (len2 > 0.0) t = std::clamp(((x - s.x0) * dx + (y - s.y0) * dy) / len2, 0.0, 1.0);
            const double ex = x - (s.x0 + dx * t);
            const double ey = y - (s.y0 + dy * t);
            const float hw = s.halfWidth0 + (s.halfWidth1 - s.halfWidth0) * static_cast<float>(t);
            if (ex * ex + ey * ey <= static_cast<double>(hw) * static_cast<double>(hw)) return true;
        }
        return false;
    };

    for (double dy = -500.0; dy <= 500.0; dy += 60.0) {
        for (double dx = -500.0; dx <= 500.0; dx += 60.0) {
            const double x = c.x + dx;
            const double y = c.y + dy;
            EXPECT_EQ(net.sampleAt(x, y).isRiver, coveredByBig(x, y))
                << "mismatch at offset (" << dx << ", " << dy << ")";
        }
    }
}

// The arc coordinate increases downstream along every segment, and where one
// segment ends at another's start it carries on unchanged, except at a coarse
// tile joint, where the next tile pair starts over at zero.
TEST(RiverNetwork2D, ArcCoordinateIncreasesDownstreamAndCarriesAcrossJoins) {
    auto world = makeLandWorld();
    auto chain = buildRiver(*world, 0.0, -30.0, 0.0, 30.0, 400.0f, 0.0f); // wide -> feeders too
    ASSERT_GE(chain.size(), 5u);
    RiverNetwork2D net(world, test_support::mainSheetOf(*world));
    const SheetMapping proj = test_support::mainSheetOf(*world);
    // Straddle the joint at chain[2]'s center.
    const WorldPos2d c = tilePos(*world, proj, chain[2]);
    std::vector<RiverNetwork2D::Segment> segs;
    net.gatherSegments(c.x - 1500.0, c.y - 1500.0, c.x + 1500.0, c.y + 1500.0, segs);
    ASSERT_FALSE(segs.empty());

    int joins = 0;
    int resets = 0;
    for (const auto& s : segs) {
        EXPECT_GT(s.s1, s.s0);
        EXPECT_GE(s.s0, 0.0);
        for (const auto& t : segs) {
            if (t.x0 != s.x1 || t.y0 != s.y1) continue;
            ++joins;
            if (t.s0 == 0.0 && s.s1 != 0.0) {
                ++resets;
            } else {
                EXPECT_EQ(t.s0, s.s1);
            }
        }
    }
    EXPECT_GT(joins, 20);
    // The joint's two ends need not match to the bit (each pair evaluates its own end).
    EXPECT_LE(resets, 1) << "one coarse tile joint in the box";
}

} // namespace worldgen

// On the main sheet a river that crosses longitude 0 crosses the sheet's seam. Two chunks either side
// of the seam that gather one segment hold it to the bit, a whole chunk apart, and two boxes that
// share a segment get the same sums for it.
namespace worldgen {

namespace {

constexpr double kMainSheetWidth = 55296.0 * kChunkMeters; // Earth radius, section 2.1
constexpr double kSmallSheetWidth = 256.0 * kChunkMeters;  // the small wrapping sheet the world tests use

bool sameSegment(const RiverNetwork2D::Segment& a, const RiverNetwork2D::Segment& b) {
    return a.s0 == b.s0 && a.s1 == b.s1 && a.halfWidth0 == b.halfWidth0 && a.halfWidth1 == b.halfWidth1;
}

} // namespace

TEST(RiverNetwork2DMainSheet, ChunksAstrideTheSeamHoldASharedSegmentToTheBit) {
    auto world = makeLandWorld();
    buildRiver(*world, 0.4, -20.0, 0.4, 20.0);
    for (const double width : {kSmallSheetWidth, kMainSheetWidth}) {
        const SheetMapping   mapping = SheetMapping::mainSheet(world->derived.planetRadiusMeters, width);
        const RiverNetwork2D net(world, mapping);
        // The chunk row the river crosses the seam in.
        const double                         riverY = mapping.toSheet({0.4, 0.0}).y;
        std::vector<RiverNetwork2D::Segment> probe;
        net.gatherSegments(-1.0, riverY - 300000.0, 1.0, riverY + 300000.0, probe);
        const auto crossing = std::find_if(probe.begin(), probe.end(), [](const RiverNetwork2D::Segment& s) {
            return std::min(s.x0, s.x1) <= 0.0 && std::max(s.x0, s.x1) >= 0.0 && s.x0 != s.x1;
        });
        ASSERT_NE(crossing, probe.end()) << width;
        const double seamY = crossing->y0 + (crossing->y1 - crossing->y0) * (0.0 - crossing->x0) / (crossing->x1 - crossing->x0);
        const auto   row = static_cast<int64_t>(std::floor(seamY / static_cast<double>(kChunkMeters)));
        // The last chunk west of the seam and the first east of it, each gathering its square plus a margin.
        const GatherFrame westChunk{static_cast<int64_t>(width) - kChunkMeters, row * kChunkMeters};
        const GatherFrame eastChunk{0, row * kChunkMeters};
        std::vector<RiverNetwork2D::Segment> west;
        std::vector<RiverNetwork2D::Segment> east;
        net.gatherSegments(-490.0, -490.0, 1002.0, 1002.0, west, westChunk);
        net.gatherSegments(-490.0, -490.0, 1002.0, 1002.0, east, eastChunk);
        size_t shared = 0;
        for (const RiverNetwork2D::Segment& a : west) {
            for (const RiverNetwork2D::Segment& b : east) {
                if (!sameSegment(a, b)) {
                    continue;
                }
                ++shared;
                EXPECT_EQ(a.x0, b.x0 + static_cast<double>(kChunkMeters)) << width;
                EXPECT_EQ(a.x1, b.x1 + static_cast<double>(kChunkMeters)) << width;
                EXPECT_EQ(a.y0, b.y0) << width;
                EXPECT_EQ(a.y1, b.y1) << width;
            }
        }
        EXPECT_GT(shared, 0U) << width;
    }
}

TEST(RiverNetwork2DMainSheet, OverlappingBoxesShareTheirSums) {
    auto world = makeLandWorld();
    buildRiver(*world, 0.4, -20.0, 0.4, 20.0);
    const SheetMapping   mapping = SheetMapping::mainSheet(world->derived.planetRadiusMeters, kMainSheetWidth);
    const RiverNetwork2D net(world, mapping);
    const double         riverY = mapping.toSheet({0.4, 0.0}).y;

    std::vector<RiverNetwork2D::Segment> first;
    std::vector<RiverNetwork2D::Segment> second;
    net.gatherSegments(-3000.0, riverY - 60000.0, 1000.0, riverY + 60000.0, first);
    net.gatherSegments(-1000.0, riverY - 60000.0, 3000.0, riverY + 60000.0, second);
    size_t shared = 0;
    for (const RiverNetwork2D::Segment& a : first) {
        for (const RiverNetwork2D::Segment& b : second) {
            if (!sameSegment(a, b) || std::abs(a.x0 - b.x0) > 1.0 || std::abs(a.y0 - b.y0) > 1.0) {
                continue;
            }
            ++shared;
            EXPECT_EQ(a.x0, b.x0);
            EXPECT_EQ(a.y0, b.y0);
            EXPECT_EQ(a.x1, b.x1);
            EXPECT_EQ(a.y1, b.y1);
        }
    }
    EXPECT_GT(shared, 0U);
}

} // namespace worldgen
