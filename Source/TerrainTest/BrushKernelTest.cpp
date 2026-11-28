#include <TerrainTest/TerrainTestPCH.h>

PL_CREATE_SIMPLE_TEST_GROUP(TerrainEditing);

namespace
{
  constexpr float s_fSpacing = 1.0f;

  /// A tile of 64 cells with gentle slopes and bumps, so every operation has something to change.
  plTerrainTileData MakeRollingTile(plVec2 vOrigin = plVec2::MakeZero())
  {
    plTerrainTileData tile;
    tile.Reset(64);
    for (plUInt32 y = 0; y <= 64; ++y)
    {
      for (plUInt32 x = 0; x <= 64; ++x)
      {
        const float wx = vOrigin.x + x * s_fSpacing;
        const float wy = vOrigin.y + y * s_fSpacing;
        tile.SetHeight(x, y, 10.0f + plMath::Sin(plAngle::MakeFromRadian(wx * 0.7f)) * 2.0f + plMath::Cos(plAngle::MakeFromRadian(wy * 1.3f)) * 1.5f);
      }
    }
    return tile;
  }

  float Mean(const plTerrainTileData& tile, plUInt32 x0, plUInt32 y0, plUInt32 x1, plUInt32 y1)
  {
    double fSum = 0.0;
    plUInt32 n = 0;
    for (plUInt32 y = y0; y <= y1; ++y)
      for (plUInt32 x = x0; x <= x1; ++x, ++n)
        fSum += tile.GetHeight(x, y);
    return static_cast<float>(fSum / n);
  }

  float Variance(const plTerrainTileData& tile, plUInt32 x0, plUInt32 y0, plUInt32 x1, plUInt32 y1)
  {
    const float fMean = Mean(tile, x0, y0, x1, y1);
    double fSum = 0.0;
    plUInt32 n = 0;
    for (plUInt32 y = y0; y <= y1; ++y)
      for (plUInt32 x = x0; x <= x1; ++x, ++n)
        fSum += plMath::Square(tile.GetHeight(x, y) - fMean);
    return static_cast<float>(fSum / n);
  }

  plUInt32 WeightSum(plUInt64 uiPacked)
  {
    plUInt8 indices[3], weights[3];
    plTerrainTileData::UnpackLayers(uiPacked, indices, weights);
    return plUInt32(weights[0]) + weights[1] + weights[2];
  }

  float LayerWeight(plUInt64 uiPacked, plUInt8 uiLayer)
  {
    plUInt8 indices[3], weights[3];
    plTerrainTileData::UnpackLayers(uiPacked, indices, weights);
    plUInt32 uiSum = 0;
    for (plUInt32 i = 0; i < 3; ++i)
      if (indices[i] == uiLayer)
        uiSum += weights[i];
    return uiSum / 255.0f;
  }
} // namespace

PL_CREATE_SIMPLE_TEST(TerrainEditing, BrushWeight)
{
  PL_TEST_FLOAT(plTerrainBrushWeight(0.0f, 10.0f, 0.5f), 1.0f, 0.0f);
  PL_TEST_FLOAT(plTerrainBrushWeight(5.0f, 10.0f, 0.5f), 1.0f, 0.0f);
  PL_TEST_FLOAT(plTerrainBrushWeight(7.5f, 10.0f, 0.5f), 0.5f, 0.0001f);
  PL_TEST_FLOAT(plTerrainBrushWeight(10.0f, 10.0f, 0.5f), 0.0f, 0.0f);
  PL_TEST_FLOAT(plTerrainBrushWeight(9.99f, 10.0f, 0.0f), 1.0f, 0.0f);

  // falls monotonically through the ring
  float fPrev = 1.0f;
  for (float d = 0.0f; d <= 10.0f; d += 0.25f)
  {
    const float w = plTerrainBrushWeight(d, 10.0f, 1.0f);
    PL_TEST_BOOL(w <= fPrev);
    fPrev = w;
  }
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, RaiseLower)
{
  plTerrainTileData tile;
  tile.Reset(64);

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Raise;
  stamp.m_vCenter = plVec2(32.0f, 32.0f);
  stamp.m_fRadius = 8.0f;
  stamp.m_fSoftness = 0.5f;
  stamp.m_fStrength = 1.0f;
  stamp.m_fAmount = 2.0f;

  const plTerrainDirtyRect rect = plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);

  PL_TEST_BOOL(!rect.IsEmpty());
  PL_TEST_FLOAT(tile.GetHeight(32, 32), 2.0f, 0.0001f);
  PL_TEST_FLOAT(tile.GetHeight(0, 0), 0.0f, 0.0f);

  // symmetric around the centre
  PL_TEST_FLOAT(tile.GetHeight(26, 32), tile.GetHeight(38, 32), 0.0001f);
  PL_TEST_FLOAT(tile.GetHeight(32, 27), tile.GetHeight(32, 37), 0.0001f);
  PL_TEST_FLOAT(tile.GetHeight(29, 29), tile.GetHeight(35, 35), 0.0001f);

  // nothing beyond the radius
  PL_TEST_FLOAT(tile.GetHeight(41, 32), 0.0f, 0.0f);
  PL_TEST_BOOL(rect.m_uiMinX >= 24 && rect.m_uiMaxX <= 40);

  stamp.m_Op = plTerrainBrushOp::Lower;
  plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);

  for (float h : tile.GetHeights())
    PL_TEST_FLOAT(h, 0.0f, 0.0001f);
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, Smooth)
{
  plTerrainTileData tile = MakeRollingTile();

  const float fVarianceBefore = Variance(tile, 20, 20, 44, 44);
  const float fMeanBefore = Mean(tile, 20, 20, 44, 44);

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Smooth;
  stamp.m_vCenter = plVec2(32.0f, 32.0f);
  stamp.m_fRadius = 20.0f;
  stamp.m_fSoftness = 0.0f;
  stamp.m_fStrength = 1.0f;

  for (plUInt32 i = 0; i < 4; ++i)
    plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);

  PL_TEST_BOOL(Variance(tile, 20, 20, 44, 44) < fVarianceBefore * 0.5f);
  PL_TEST_FLOAT(Mean(tile, 20, 20, 44, 44), fMeanBefore, 0.25f);

  // a flat tile stays flat
  plTerrainTileData flat;
  flat.Reset(64);
  for (float& h : flat.GetHeights())
    h = 3.0f;
  const plTerrainDirtyRect rect = plTerrainApplyStamp(flat, plVec2::MakeZero(), s_fSpacing, stamp);
  PL_TEST_BOOL(rect.IsEmpty());
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, SmoothAcrossEdge)
{
  // Two tiles side by side; smoothing over their shared edge with lookups into the other tile gives the same edge.
  plTerrainTileData left = MakeRollingTile(plVec2(0.0f, 0.0f));
  plTerrainTileData right = MakeRollingTile(plVec2(64.0f, 0.0f));

  for (plUInt32 y = 0; y <= 64; ++y)
    PL_TEST_FLOAT(left.GetHeight(64, y), right.GetHeight(0, y), 0.0001f);

  const plTerrainTileData leftBefore = left;
  const plTerrainTileData rightBefore = right;

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Smooth;
  stamp.m_vCenter = plVec2(64.0f, 32.0f);
  stamp.m_fRadius = 10.0f;
  stamp.m_fStrength = 0.8f;

  auto lookupInRight = [&](plInt32 x, plInt32 y, float& out_fHeight) -> bool {
    if (x <= 64 || y < 0 || y > 64)
      return false;
    out_fHeight = rightBefore.GetHeight(x - 64, y);
    return true;
  };
  auto lookupInLeft = [&](plInt32 x, plInt32 y, float& out_fHeight) -> bool {
    if (x >= 0 || y < 0 || y > 64)
      return false;
    out_fHeight = leftBefore.GetHeight(x + 64, y);
    return true;
  };

  plTerrainApplyStamp(left, plVec2(0.0f, 0.0f), s_fSpacing, stamp, lookupInRight);
  plTerrainApplyStamp(right, plVec2(64.0f, 0.0f), s_fSpacing, stamp, lookupInLeft);

  for (plUInt32 y = 0; y <= 64; ++y)
    PL_TEST_FLOAT(left.GetHeight(64, y), right.GetHeight(0, y), 0.0001f);
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, Flatten)
{
  plTerrainTileData tile = MakeRollingTile();

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Flatten;
  stamp.m_vCenter = plVec2(32.0f, 32.0f);
  stamp.m_fRadius = 10.0f;
  stamp.m_fSoftness = 0.3f;
  stamp.m_fStrength = 0.5f;
  stamp.m_fTargetHeight = 7.0f;

  for (plUInt32 i = 0; i < 40; ++i)
    plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);

  // the hard core converges on the target
  for (plUInt32 y = 29; y <= 35; ++y)
    for (plUInt32 x = 29; x <= 35; ++x)
      PL_TEST_FLOAT(tile.GetHeight(x, y), 7.0f, 0.001f);

  // outside untouched
  PL_TEST_FLOAT(tile.GetHeight(5, 5), MakeRollingTile().GetHeight(5, 5), 0.0f);
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, Noise)
{
  // continuous: neighbouring samples a tenth of a metre apart differ little
  for (float x = 0.0f; x < 20.0f; x += 0.1f)
  {
    const float a = plTerrainNoise2D(plVec2(x, 3.3f));
    const float b = plTerrainNoise2D(plVec2(x + 0.1f, 3.3f));
    PL_TEST_BOOL(a >= -1.0f && a <= 1.0f);
    PL_TEST_BOOL(plMath::Abs(a - b) < 0.35f);
  }

  // world space: the same world position gets the same noise from two tiles that share it
  plTerrainTileData left, right;
  left.Reset(64);
  right.Reset(64);

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Noise;
  stamp.m_vCenter = plVec2(64.0f, 20.0f);
  stamp.m_fRadius = 12.0f;
  stamp.m_fStrength = 1.0f;
  stamp.m_fAmount = 3.0f;
  stamp.m_fNoiseScale = 4.0f;

  plTerrainApplyStamp(left, plVec2(0.0f, 0.0f), s_fSpacing, stamp);
  plTerrainApplyStamp(right, plVec2(64.0f, 0.0f), s_fSpacing, stamp);

  bool bAnyChange = false;
  for (plUInt32 y = 0; y <= 64; ++y)
  {
    PL_TEST_FLOAT(left.GetHeight(64, y), right.GetHeight(0, y), 0.0001f);
    bAnyChange |= left.GetHeight(64, y) != 0.0f;
  }
  PL_TEST_BOOL(bAnyChange);
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, PaintLayers)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Weights stay at full and keep the three strongest")
  {
    const plUInt8 indices[3] = {0, 0, 0};
    const plUInt8 weights[3] = {255, 0, 0};
    plUInt64 uiPacked = plTerrainTileData::PackLayers(indices, weights);

    uiPacked = plTerrainAddLayer(uiPacked, 4, 0.3f);
    PL_TEST_INT(WeightSum(uiPacked), 255);
    PL_TEST_FLOAT(LayerWeight(uiPacked, 4), 0.3f, 0.01f);
    PL_TEST_FLOAT(LayerWeight(uiPacked, 0), 0.7f, 0.01f);

    uiPacked = plTerrainAddLayer(uiPacked, 7, 0.2f);
    PL_TEST_INT(WeightSum(uiPacked), 255);
    PL_TEST_FLOAT(LayerWeight(uiPacked, 7), 0.2f, 0.01f);

    // a fourth layer replaces the weakest one
    uiPacked = plTerrainAddLayer(uiPacked, 9, 0.5f);
    PL_TEST_INT(WeightSum(uiPacked), 255);
    PL_TEST_FLOAT(LayerWeight(uiPacked, 9), 0.5f, 0.01f);
    PL_TEST_FLOAT(LayerWeight(uiPacked, 7), 0.0f, 0.0f);
    PL_TEST_BOOL(LayerWeight(uiPacked, 0) > LayerWeight(uiPacked, 4));

    // painting a layer fully takes the others out
    for (plUInt32 i = 0; i < 5; ++i)
      uiPacked = plTerrainAddLayer(uiPacked, 9, 0.5f);
    PL_TEST_FLOAT(LayerWeight(uiPacked, 9), 1.0f, 0.0f);
    PL_TEST_BOOL(!plTerrainTileData::IsHole(uiPacked));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Paint and Erase on a tile")
  {
    plTerrainTileData tile;
    tile.Reset(64);
    PL_TEST_BOOL(!tile.HasLayers());

    plTerrainBrushStamp stamp;
    stamp.m_Op = plTerrainBrushOp::Paint;
    stamp.m_vCenter = plVec2(10.0f, 10.0f);
    stamp.m_fRadius = 6.0f;
    stamp.m_fStrength = 1.0f;
    stamp.m_uiLayer = 3;
    stamp.m_uiBaseLayer = 1;

    plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);
    PL_TEST_BOOL(tile.HasLayers());
    PL_TEST_FLOAT(LayerWeight(tile.GetLayers(10, 10), 3), 1.0f, 0.0f);
    PL_TEST_FLOAT(LayerWeight(tile.GetLayers(40, 40), 1), 1.0f, 0.0f); // the base layer everywhere else

    for (plUInt64 uiPacked : tile.GetLayers())
      PL_TEST_INT(WeightSum(uiPacked), 255);

    stamp.m_Op = plTerrainBrushOp::Erase;
    plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);
    PL_TEST_FLOAT(LayerWeight(tile.GetLayers(10, 10), 1), 1.0f, 0.0f);
  }
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, Holes)
{
  const plUInt8 indices[3] = {2, 5, 6};
  const plUInt8 weights[3] = {50, 150, 55};
  const plUInt64 uiPacked = plTerrainTileData::PackLayers(indices, weights);

  const plUInt64 uiHole = plTerrainMakeHole(uiPacked);
  PL_TEST_BOOL(plTerrainTileData::IsHole(uiHole));
  PL_TEST_INT(plTerrainMakeHole(uiHole), uiHole);

  // painting leaves a hole alone
  PL_TEST_INT(plTerrainAddLayer(uiHole, 1, 1.0f), uiHole);

  // filling brings back the two strongest layers at full weight
  const plUInt64 uiFilled = plTerrainFillHole(uiHole, 0);
  PL_TEST_BOOL(!plTerrainTileData::IsHole(uiFilled));
  PL_TEST_INT(WeightSum(uiFilled), 255);
  PL_TEST_BOOL(LayerWeight(uiFilled, 5) > LayerWeight(uiFilled, 6));
  PL_TEST_FLOAT(LayerWeight(uiFilled, 5) + LayerWeight(uiFilled, 6), 1.0f, 0.0f);

  // on a tile: the hard core becomes a hole, then closes again
  plTerrainTileData tile;
  tile.Reset(32);

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Hole;
  stamp.m_vCenter = plVec2(16.0f, 16.0f);
  stamp.m_fRadius = 4.0f;
  stamp.m_fSoftness = 0.5f;
  stamp.m_uiBaseLayer = 2;

  plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);
  PL_TEST_BOOL(tile.IsHole(16, 16));
  PL_TEST_BOOL(tile.IsHole(18, 16));
  PL_TEST_BOOL(!tile.IsHole(20, 16));
  PL_TEST_BOOL(!tile.IsHole(0, 0));

  stamp.m_Op = plTerrainBrushOp::FillHole;
  plTerrainApplyStamp(tile, plVec2::MakeZero(), s_fSpacing, stamp);
  for (plUInt32 y = 0; y <= 32; ++y)
    for (plUInt32 x = 0; x <= 32; ++x)
      PL_TEST_BOOL(!tile.IsHole(x, y));
  PL_TEST_FLOAT(LayerWeight(tile.GetLayers(16, 16), 2), 1.0f, 0.0f);
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, LockedLayers)
{
  // grass 60 %, rock 40 %; rock is locked
  const plUInt8 indices[3] = {1, 2, 0};
  const plUInt8 weights[3] = {153, 102, 0};
  const plUInt64 uiBefore = plTerrainTileData::PackLayers(indices, weights);
  constexpr plUInt32 uiRock = 1u << 2;

  PL_TEST_BLOCK(plTestBlock::Enabled, "Painting takes only from unlocked layers")
  {
    const plUInt64 uiKept = plTerrainAddLayer(uiBefore, 3, 0.5f, uiRock);
    PL_TEST_FLOAT(LayerWeight(uiKept, 2), 0.4f, 0.005f);
    PL_TEST_FLOAT(LayerWeight(uiKept, 3), 0.5f, 0.01f);
    PL_TEST_FLOAT(LayerWeight(uiKept, 1), 0.1f, 0.01f);
    PL_TEST_INT(WeightSum(uiKept), 255);

    // nothing locked: the rock gives way too
    const plUInt64 uiFree = plTerrainAddLayer(uiBefore, 3, 0.5f);
    PL_TEST_FLOAT(LayerWeight(uiFree, 2), 0.2f, 0.01f);
    PL_TEST_FLOAT(LayerWeight(uiFree, 1), 0.3f, 0.01f);

    // a full dab fills all that the lock leaves
    const plUInt64 uiFull = plTerrainAddLayer(uiBefore, 3, 1.0f, uiRock);
    PL_TEST_FLOAT(LayerWeight(uiFull, 2), 0.4f, 0.005f);
    PL_TEST_FLOAT(LayerWeight(uiFull, 3), 0.6f, 0.005f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "A locked layer keeps its slot")
  {
    // three layers on the vertex; without the lock the fourth would take the rock's slot, the weakest
    const plUInt8 full[3] = {1, 2, 4};
    const plUInt8 fullWeights[3] = {155, 40, 60};
    const plUInt64 uiFull = plTerrainTileData::PackLayers(full, fullWeights);
    PL_TEST_FLOAT(LayerWeight(plTerrainAddLayer(uiFull, 3, 0.5f), 2), 0.0f, 0.0f);

    const plUInt64 uiKept = plTerrainAddLayer(uiFull, 3, 0.5f, uiRock);
    PL_TEST_FLOAT(LayerWeight(uiKept, 2), 40.0f / 255.0f, 0.0001f);
    PL_TEST_BOOL(LayerWeight(uiKept, 3) > 0.4f);
    PL_TEST_FLOAT(LayerWeight(uiKept, 4), 0.0f, 0.0f); // the weakest unlocked one gave its slot
    PL_TEST_INT(WeightSum(uiKept), 255);

    // every slot locked: nothing changes
    PL_TEST_INT(plTerrainAddLayer(uiFull, 3, 0.5f, (1u << 1) | (1u << 2) | (1u << 4)), uiFull);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "A stroke over a locked layer")
  {
    plTerrainTileData tile;
    tile.Reset(32);
    tile.EnsureLayers(0);
    for (plUInt32 y = 0; y <= 32; ++y)
      for (plUInt32 x = 0; x <= 32; ++x)
        tile.SetLayers(x, y, uiBefore);

    plTerrainBrushStamp stamp;
    stamp.m_Op = plTerrainBrushOp::Paint;
    stamp.m_vCenter = plVec2(16.0f, 16.0f);
    stamp.m_fRadius = 8.0f;
    stamp.m_fStrength = 1.0f;
    stamp.m_uiLayer = 3;
    stamp.m_uiLockedLayers = uiRock;
    for (plUInt32 k = 0; k < 4; ++k)
      plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);

    PL_TEST_FLOAT(LayerWeight(tile.GetLayers(16, 16), 2), 0.4f, 0.005f);
    PL_TEST_FLOAT(LayerWeight(tile.GetLayers(16, 16), 3), 0.6f, 0.005f);

    // Erase paints the base back and keeps the lock too
    stamp.m_Op = plTerrainBrushOp::Erase;
    stamp.m_uiBaseLayer = 1;
    for (plUInt32 k = 0; k < 4; ++k)
      plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);
    PL_TEST_FLOAT(LayerWeight(tile.GetLayers(16, 16), 2), 0.4f, 0.005f);
    PL_TEST_FLOAT(LayerWeight(tile.GetLayers(16, 16), 1), 0.6f, 0.005f);
  }
}

PL_CREATE_SIMPLE_TEST(TerrainEditing, ReplaceLayer)
{
  // grass 60 %, rock 40 %: deleting rock gives its weight to the base layer 0
  const plUInt8 indices[3] = {1, 2, 0};
  const plUInt8 weights[3] = {153, 102, 0};
  const plUInt64 uiPacked = plTerrainTileData::PackLayers(indices, weights);

  const plUInt64 uiNoRock = plTerrainReplaceLayer(uiPacked, 2, 0);
  PL_TEST_FLOAT(LayerWeight(uiNoRock, 2), 0.0f, 0.0f);
  PL_TEST_FLOAT(LayerWeight(uiNoRock, 0), 0.4f, 0.005f);
  PL_TEST_FLOAT(LayerWeight(uiNoRock, 1), 0.6f, 0.005f);
  PL_TEST_INT(WeightSum(uiNoRock), 255);

  // into a layer that is already there: the weights merge
  const plUInt64 uiMerged = plTerrainReplaceLayer(uiPacked, 2, 1);
  PL_TEST_FLOAT(LayerWeight(uiMerged, 1), 1.0f, 0.0f);
  PL_TEST_INT(WeightSum(uiMerged), 255);

  // a layer that is not there, and holes, are left alone
  PL_TEST_INT(plTerrainReplaceLayer(uiPacked, 5, 0), uiPacked);
  const plUInt64 uiHole = plTerrainMakeHole(uiPacked);
  PL_TEST_INT(plTerrainReplaceLayer(uiHole, 1, 0), uiHole);
}
