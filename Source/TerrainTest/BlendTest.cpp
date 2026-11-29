#include <TerrainTest/TerrainTestPCH.h>

#include <TerrainPlugin/Editing/TerrainMaskBlend.h>

PL_CREATE_SIMPLE_TEST_GROUP(TerrainBlend);

namespace
{
  /// Paths through a cell are sampled this finely, then four times finer. A steep but continuous edge has the same
  /// steepest slope at both; a hard step reads four times steeper at the finer one.
  constexpr plUInt32 s_uiFineSteps = 2048;
  constexpr float s_fMaxSlope = 40.0f;

  /// The steepest change of any of the four layer weights along a path, per unit of the path's parameter. The path is
  /// called as path(fT, out_pWeights) with fT from 0 to 1 and fills the weights of four layers.
  template <typename PathWeights>
  float MaxSlope(const PathWeights& path, plUInt32 uiSteps)
  {
    float prev[4], cur[4];
    path(0.0f, prev);
    float fMaxSlope = 0.0f;
    for (plUInt32 i = 1; i <= uiSteps; ++i)
    {
      path(static_cast<float>(i) / uiSteps, cur);
      for (plUInt32 l = 0; l < 4; ++l)
      {
        fMaxSlope = plMath::Max(fMaxSlope, plMath::Abs(cur[l] - prev[l]) * uiSteps);
        prev[l] = cur[l];
      }
    }
    return fMaxSlope;
  }

  /// Whether a path's weights are continuous: bounded slope that does not grow when sampled more finely.
  template <typename PathWeights>
  bool IsContinuous(const PathWeights& path, float& out_fSlope, float& out_fFinerSlope)
  {
    out_fSlope = MaxSlope(path, s_uiFineSteps);
    out_fFinerSlope = MaxSlope(path, s_uiFineSteps * 4);
    return out_fSlope < s_fMaxSlope && out_fFinerSlope < out_fSlope * 1.25f + 1.0f;
  }

  plUInt64 Single(plUInt8 uiLayer)
  {
    const plUInt8 indices[3] = {uiLayer, 0, 0};
    const plUInt8 weights[3] = {255, 0, 0};
    return plTerrainTileData::PackLayers(indices, weights);
  }

  /// A row of vertices along X where layer 1 covers every vertex from uiFirst on and layer 0 the rest; a hard brush edge.
  plUInt64 RowVertex(plUInt32 x, plUInt32 uiFirst)
  {
    return Single(x >= uiFirst ? 1 : 0);
  }

  /// The weight of a layer in a packed vertex, 0 to 255.
  plUInt32 PackedWeight(plUInt64 uiPacked, plUInt8 uiLayer)
  {
    plUInt8 indices[3], weights[3];
    plTerrainTileData::UnpackLayers(uiPacked, indices, weights);
    plUInt32 w = 0;
    for (plUInt32 i = 0; i < 3; ++i)
      w += indices[i] == uiLayer ? weights[i] : 0;
    return w;
  }

  /// The weight of layer 1 at a point on that row, with the given per-layer relief.
  float RowWeight(float fX, plUInt32 uiFirst, plArrayPtr<const float> heights)
  {
    const plUInt32 x0 = static_cast<plUInt32>(plMath::Floor(fX));
    const plUInt64 corners[4] = {RowVertex(x0, uiFirst), RowVertex(x0 + 1, uiFirst), RowVertex(x0, uiFirst), RowVertex(x0 + 1, uiFirst)};
    return plTerrainBlendMask(corners, plVec2(fX - x0, 0.5f), heights).GetWeight(1);
  }
} // namespace

PL_CREATE_SIMPLE_TEST(TerrainBlend, NoCreaseAtVertices)
{
  // A layer painted from vertex 4 on. Linear interpolation gives its weight a corner at every vertex line, which shows
  // as a lattice of straight steps; the quintic curve is flat on both sides of a vertex, so the slope is continuous.
  constexpr float fEps = 1.0f / 512.0f;
  const float heights[2] = {0.0f, 0.0f};

  for (plUInt32 x = 3; x <= 5; ++x)
  {
    const float fVertex = static_cast<float>(x);
    const float fSlopeBefore = (RowWeight(fVertex - fEps, 4, heights) - RowWeight(fVertex - 2.0f * fEps, 4, heights)) / fEps;
    const float fSlopeAfter = (RowWeight(fVertex + 2.0f * fEps, 4, heights) - RowWeight(fVertex + fEps, 4, heights)) / fEps;
    PL_TEST_FLOAT(fSlopeBefore, 0.0f, 0.05f);
    PL_TEST_FLOAT(fSlopeAfter, 0.0f, 0.05f);
  }

  // and the edge has no step between vertices 3 and 4
  PL_TEST_FLOAT(RowWeight(3.0f, 4, heights), 0.0f, 0.001f);
  PL_TEST_FLOAT(RowWeight(4.0f, 4, heights), 1.0f, 0.001f);

  auto edge = [&](float fT, float* out_pWeights)
  {
    out_pWeights[0] = RowWeight(3.0f + fT, 4, heights);
    out_pWeights[1] = out_pWeights[2] = out_pWeights[3] = 0.0f;
  };
  float fSlope, fFinerSlope;
  PL_TEST_BOOL_MSG(IsContinuous(edge, fSlope, fFinerSlope), "steepest slope %.2f, finer %.2f per cell", fSlope, fFinerSlope);
}

PL_CREATE_SIMPLE_TEST(TerrainBlend, FourthLayerFades)
{
  // A cell whose four vertices each carry a different layer. The pixels between them see four layers but shade three.
  // Dropping the weakest one outright makes it vanish at full weight where it changes places with the third, a hard
  // edge across the cell; taking the fourth's weight off the others makes every layer fade in and out at zero.
  const plUInt64 corners[4] = {Single(1), Single(2), Single(3), Single(4)};
  const float heightsFlat[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
  const float heightsRelief[5] = {0.0f, 0.9f, 0.2f, 0.6f, 0.4f};
  const plArrayPtr<const float> reliefs[2] = {plArrayPtr<const float>(heightsFlat), plArrayPtr<const float>(heightsRelief)};

  // rows across the cell; the centre, where all four are equal, has no continuous answer with three layers shaded
  const float rows[4] = {0.3f, 0.4f, 0.6f, 0.7f};

  for (const plArrayPtr<const float>& heights : reliefs)
  {
    for (float fY : rows)
    {
      auto row = [&](float fT, float* out_pWeights)
      {
        const plTerrainMaskBlendResult res = plTerrainBlendMask(corners, plVec2(fT, fY), heights);
        for (plUInt8 uiLayer = 1; uiLayer <= 4; ++uiLayer)
          out_pWeights[uiLayer - 1] = res.GetWeight(uiLayer);

        PL_TEST_FLOAT(res.m_fWeights[0] + res.m_fWeights[1] + res.m_fWeights[2], 1.0f, 0.0001f);
      };

      float fSlope, fFinerSlope;
      PL_TEST_BOOL_MSG(IsContinuous(row, fSlope, fFinerSlope), "row %.1f: steepest slope %.2f, finer %.2f per cell", fY, fSlope, fFinerSlope);
    }
  }

  // the same check finds the step of the blend this replaced, which kept the three strongest and dropped the fourth
  auto dropFourth = [&](float fT, float* out_pWeights)
  {
    const float fx = fT, fy = 0.4f;
    float raw[4] = {(1.0f - fx) * (1.0f - fy), fx * (1.0f - fy), (1.0f - fx) * fy, fx * fy};
    plUInt32 uiWeakest = 0;
    for (plUInt32 l = 1; l < 4; ++l)
      uiWeakest = raw[l] < raw[uiWeakest] ? l : uiWeakest;
    raw[uiWeakest] = 0.0f;
    const float fSum = raw[0] + raw[1] + raw[2] + raw[3];
    for (plUInt32 l = 0; l < 4; ++l)
      out_pWeights[l] = raw[l] / fSum;
  };
  float fSlope, fFinerSlope;
  PL_TEST_BOOL_MSG(!IsContinuous(dropFourth, fSlope, fFinerSlope), "old blend: steepest slope %.2f, finer %.2f per cell", fSlope, fFinerSlope);
}

PL_CREATE_SIMPLE_TEST(TerrainBlend, HeightBlendFollowsRelief)
{
  // Two layers at half weight each: the one with more relief shows more, and equal relief splits evenly.
  const plUInt8 indices[3] = {1, 2, 0};
  const plUInt8 weights[3] = {128, 127, 0};
  const plUInt64 uiPacked = plTerrainTileData::PackLayers(indices, weights);
  const plUInt64 corners[4] = {uiPacked, uiPacked, uiPacked, uiPacked};

  const float even[3] = {0.0f, 0.5f, 0.5f};
  const plTerrainMaskBlendResult evenRes = plTerrainBlendMask(corners, plVec2(0.5f, 0.5f), even);
  PL_TEST_FLOAT(evenRes.GetWeight(1), 0.5f, 0.02f);
  PL_TEST_FLOAT(evenRes.GetWeight(2), 0.5f, 0.02f);

  const float stones[3] = {0.0f, 0.1f, 0.8f};
  const plTerrainMaskBlendResult stonesRes = plTerrainBlendMask(corners, plVec2(0.5f, 0.5f), stones);
  PL_TEST_FLOAT(stonesRes.GetWeight(2), 1.0f, 0.001f);
  PL_TEST_FLOAT(stonesRes.GetWeight(1), 0.0f, 0.001f);

  // a layer with no weight at a point stays hidden whatever its relief
  const plUInt64 bare[4] = {Single(1), Single(1), Single(1), Single(1)};
  const float tall[3] = {0.0f, 0.0f, 1.0f};
  PL_TEST_FLOAT(plTerrainBlendMask(bare, plVec2(0.5f, 0.5f), tall).GetWeight(1), 1.0f, 0.0001f);
}

PL_CREATE_SIMPLE_TEST(TerrainBlend, WarpKeepsTileEdges)
{
  // inside a tile the lookup moves off the vertex grid, by at most a third of a cell
  float fMaxMove = 0.0f;
  for (plUInt32 i = 0; i < 64; ++i)
  {
    const plVec2 vGrid(8.0f + i * 0.73f, 20.0f + i * 0.31f);
    const plVec2 vMoved = plTerrainBlendWarpGridPos(vGrid, vGrid * 0.5f, 64.0f);
    fMaxMove = plMath::Max(fMaxMove, plMath::Max(plMath::Abs(vMoved.x - vGrid.x), plMath::Abs(vMoved.y - vGrid.y)));
  }
  PL_TEST_BOOL(fMaxMove > 0.05f);
  PL_TEST_BOOL(fMaxMove <= 0.35f);

  // on a tile's border it does not move, so both tiles read the same edge vertices
  for (plUInt32 i = 0; i <= 64; ++i)
  {
    const float f = static_cast<float>(i);
    const plVec2 vWorld(f * 0.5f + 3.0f, 7.0f);
    PL_TEST_VEC2(plTerrainBlendWarpGridPos(plVec2(0.0f, f), vWorld, 64.0f), plVec2(0.0f, f), 0.0f);
    PL_TEST_VEC2(plTerrainBlendWarpGridPos(plVec2(64.0f, f), vWorld, 64.0f), plVec2(64.0f, f), 0.0f);
    PL_TEST_VEC2(plTerrainBlendWarpGridPos(plVec2(f, 0.0f), vWorld, 64.0f), plVec2(f, 0.0f), 0.0f);
    PL_TEST_VEC2(plTerrainBlendWarpGridPos(plVec2(f, 64.0f), vWorld, 64.0f), plVec2(f, 64.0f), 0.0f);
  }

  // the noise is continuous: no steps between nearby points
  float fMaxStep = 0.0f;
  float fPrev = plTerrainBlendNoise(plVec2(0.0f, 0.3f));
  for (plUInt32 i = 1; i <= 1024; ++i)
  {
    const float fNoise = plTerrainBlendNoise(plVec2(i / 128.0f, 0.3f));
    PL_TEST_BOOL(fNoise >= 0.0f && fNoise <= 1.0f);
    fMaxStep = plMath::Max(fMaxStep, plMath::Abs(fNoise - fPrev));
    fPrev = fNoise;
  }
  PL_TEST_BOOL(fMaxStep < 0.05f);
}

PL_CREATE_SIMPLE_TEST(TerrainBlend, PaintFalloffSpansTwoVertices)
{
  // a hard brush (softness 0) still fades a painted layer over at least two vertices
  plTerrainTileData tile;
  tile.Reset(64);

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Paint;
  stamp.m_vCenter = plVec2(32.5f, 32.0f);
  stamp.m_fRadius = 3.0f;
  stamp.m_fSoftness = 0.0f;
  stamp.m_fStrength = 1.0f;
  stamp.m_uiLayer = 2;
  stamp.m_uiBaseLayer = 0;
  plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);

  plUInt32 uiPartial = 0;
  for (plUInt32 x = 33; x <= 40; ++x)
  {
    const plUInt32 w = PackedWeight(tile.GetLayers(x, 32), 2);
    uiPartial += (w > 0 && w < 255) ? 1 : 0;
  }
  PL_TEST_INT(PackedWeight(tile.GetLayers(32, 32), 2), 255);
  PL_TEST_BOOL_MSG(uiPartial >= 2, "%u vertices in the falloff", uiPartial);

  // a soft brush keeps its own falloff
  plTerrainTileData soft;
  soft.Reset(64);
  stamp.m_fRadius = 20.0f;
  stamp.m_fSoftness = 0.5f;
  plTerrainApplyStamp(soft, plVec2::MakeZero(), 1.0f, stamp);
  PL_TEST_INT(PackedWeight(soft.GetLayers(40, 32), 2), 255); // 7.5 m out, inside the 10 m core
}
