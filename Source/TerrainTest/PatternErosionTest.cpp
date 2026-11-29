#include <TerrainTest/TerrainTestPCH.h>

#include <TerrainPlugin/Editing/TerrainPattern.h>
#include <TerrainPlugin/Editing/TerrainTileSet.h>

PL_CREATE_SIMPLE_TEST_GROUP(TerrainPatternErosion);

namespace
{
  plTerrainTileData MakeFlat(plUInt32 uiCells, float fHeight = 0.0f)
  {
    plTerrainTileData tile;
    tile.Reset(uiCells);
    for (plUInt32 y = 0; y <= uiCells; ++y)
      for (plUInt32 x = 0; x <= uiCells; ++x)
        tile.SetHeight(x, y, fHeight);
    return tile;
  }

  plTerrainBrushStamp MakePatternStamp(const plTerrainPattern& pattern, plVec2 vCenter, float fRadius)
  {
    plTerrainBrushStamp stamp;
    stamp.m_Op = plTerrainBrushOp::Pattern;
    stamp.m_vCenter = vCenter;
    stamp.m_fRadius = fRadius;
    stamp.m_fSoftness = 0.0f;
    stamp.m_fStrength = 1.0f;
    stamp.m_fAmount = 2.0f;
    stamp.m_pPattern = &pattern;
    return stamp;
  }

  plUInt32 PatternLayerWeight(plUInt64 uiPacked, plUInt8 uiLayer)
  {
    plUInt8 indices[3], weights[3];
    plTerrainTileData::UnpackLayers(uiPacked, indices, weights);
    plUInt32 w = 0;
    for (plUInt32 i = 0; i < 3; ++i)
      w += indices[i] == uiLayer ? weights[i] : 0;
    return w;
  }
} // namespace

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, PatternShapes)
{
  for (plUInt32 s = plTerrainPatternShape::Cells; s < plTerrainPatternShape::Image; ++s)
  {
    plTerrainPattern a, b;
    a.MakeBuiltIn(static_cast<plTerrainPatternShape::Enum>(s), 64);
    b.MakeBuiltIn(static_cast<plTerrainPatternShape::Enum>(s), 64);

    float fMin = 1.0f, fMax = 0.0f;
    for (plUInt32 i = 0; i < 97; ++i)
    {
      const plVec2 vUv(i * 0.013f, i * 0.029f);
      const float f = a.Sample(vUv);
      PL_TEST_FLOAT(f, b.Sample(vUv), 0.0f);             // the same every time
      PL_TEST_FLOAT(f, a.Sample(vUv + plVec2(1.0f, -2.0f)), 0.0001f); // repeats
      fMin = plMath::Min(fMin, f);
      fMax = plMath::Max(fMax, f);
    }
    PL_TEST_BOOL_MSG(fMin >= 0.0f && fMax <= 1.0f && fMax - fMin > 0.3f, "shape %u spans %.2f to %.2f", s, fMin, fMax);
  }

  // an image pattern samples its own values at texel centres
  const float values[4] = {0.0f, 1.0f, 0.25f, 0.75f};
  plTerrainPattern image;
  image.SetImage(2, 2, values);
  PL_TEST_FLOAT(image.Sample(plVec2(0.25f, 0.25f)), 0.0f, 0.0001f);
  PL_TEST_FLOAT(image.Sample(plVec2(0.75f, 0.25f)), 1.0f, 0.0001f);
  PL_TEST_FLOAT(image.Sample(plVec2(0.25f, 0.75f)), 0.25f, 0.0001f);
}

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, PatternHeightDelta)
{
  plTerrainPattern pattern;
  pattern.MakeBuiltIn(plTerrainPatternShape::Ridges, 128);

  const plVec2 vCenter(32.0f, 32.0f);
  constexpr float fRadius = 12.0f;
  plTerrainBrushStamp stamp = MakePatternStamp(pattern, vCenter, fRadius);

  PL_TEST_BLOCK(plTestBlock::Enabled, "Raise by pattern x Amount")
  {
    plTerrainTileData tile = MakeFlat(64);
    plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);

    float fMax = 0.0f;
    for (plUInt32 y = 0; y <= 64; ++y)
    {
      for (plUInt32 x = 0; x <= 64; ++x)
      {
        const plVec2 vWorld(static_cast<float>(x), static_cast<float>(y));
        const float fExpected = (vWorld - vCenter).GetLength() < fRadius ? stamp.m_PatternMapping.Evaluate(pattern, vWorld, vCenter, fRadius) * stamp.m_fAmount : 0.0f;
        PL_TEST_FLOAT(tile.GetHeight(x, y), fExpected, 0.02f);
        fMax = plMath::Max(fMax, tile.GetHeight(x, y));
      }
    }
    PL_TEST_FLOAT(fMax, stamp.m_fAmount, 0.05f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Invert cuts it in")
  {
    plTerrainTileData tile = MakeFlat(64, 5.0f);
    stamp.m_bInvert = true;
    plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);
    stamp.m_bInvert = false;

    float fMin = 5.0f;
    for (float h : tile.GetHeights())
    {
      PL_TEST_BOOL(h <= 5.0f);
      fMin = plMath::Min(fMin, h);
    }
    PL_TEST_FLOAT(fMin, 5.0f - stamp.m_fAmount, 0.05f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Rotation turns the stamp")
  {
    plTerrainTileData straight = MakeFlat(64);
    plTerrainTileData turned = MakeFlat(64);
    plTerrainApplyStamp(straight, plVec2::MakeZero(), 1.0f, stamp);

    plTerrainBrushStamp rotated = stamp;
    rotated.m_PatternMapping.m_Rotation = plAngle::MakeFromDegree(90.0f);
    plTerrainApplyStamp(turned, plVec2::MakeZero(), 1.0f, rotated);

    // turned by 90 degrees: the point at offset (dx, dy) shows what the straight stamp has at (dy, -dx)
    for (plInt32 dy = -10; dy <= 10; ++dy)
      for (plInt32 dx = -10; dx <= 10; ++dx)
        PL_TEST_FLOAT(turned.GetHeight(32 + dx, 32 + dy), straight.GetHeight(32 + dy, 32 - dx), 0.02f);
  }
}

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, PatternHoldsWithinStroke)
{
  plTerrainPattern pattern;
  pattern.MakeBuiltIn(plTerrainPatternShape::Dots, 128);

  plTerrainBrushStamp stamp = MakePatternStamp(pattern, plVec2(32.0f, 32.0f), 12.0f);
  stamp.m_fStrength = 0.5f;

  plTerrainTileData held = MakeFlat(64);
  const plTerrainTileData base = held;
  plTerrainTileData piled = MakeFlat(64);
  for (plUInt32 k = 0; k < 20; ++k)
  {
    plTerrainApplyStamp(held, plVec2::MakeZero(), 1.0f, stamp, {}, &base);
    plTerrainApplyStamp(piled, plVec2::MakeZero(), 1.0f, stamp);
  }

  // with the stroke's start to hold to, the ground stops at pattern x Amount; without, every dab adds more
  float fTop = 0.0f, fPiled = 0.0f;
  for (plUInt32 y = 0; y <= 64; ++y)
  {
    for (plUInt32 x = 0; x <= 64; ++x)
    {
      const plVec2 vWorld(static_cast<float>(x), static_cast<float>(y));
      const float fTarget = (vWorld - stamp.m_vCenter).GetLength() < stamp.m_fRadius ? stamp.m_PatternMapping.Evaluate(pattern, vWorld, stamp.m_vCenter, stamp.m_fRadius) * stamp.m_fAmount : 0.0f;
      PL_TEST_FLOAT(held.GetHeight(x, y), fTarget, 0.01f);
      fTop = plMath::Max(fTop, fTarget);
      fPiled = plMath::Max(fPiled, piled.GetHeight(x, y));
    }
  }
  PL_TEST_BOOL_MSG(fPiled > 3.0f * fTop, "without the stroke's start: %.2f m, pattern top %.2f m", fPiled, fTop);

  // the next stroke starts from what the last one left, so strokes stack
  const plTerrainTileData second = held;
  for (plUInt32 k = 0; k < 20; ++k)
    plTerrainApplyStamp(held, plVec2::MakeZero(), 1.0f, stamp, {}, &second);
  for (plUInt32 i = 0; i < held.GetHeights().GetCount(); ++i)
    PL_TEST_FLOAT(held.GetHeights()[i], 2.0f * second.GetHeights()[i], 0.02f);
}

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, PatternTilesAcrossTiles)
{
  plTerrainPattern pattern;
  pattern.MakeBuiltIn(plTerrainPatternShape::Cells, 128);

  plTerrainTileData left = MakeFlat(32);
  plTerrainTileData right = MakeFlat(32);
  plTerrainTileSet set;
  plTerrainTileSet::Tile tile;
  tile.m_pData = &left;
  set.AddTile(tile);
  tile.m_pData = &right;
  tile.m_vOrigin = plVec3(32.0f, 0.0f, 0.0f);
  set.AddTile(tile);

  plTerrainBrushStamp stamp = MakePatternStamp(pattern, plVec2(32.0f, 16.0f), 14.0f);
  stamp.m_PatternMapping.m_bTile = true;
  stamp.m_PatternMapping.m_fScale = 8.0f;

  plDynamicArray<plTerrainDirtyRect> dirty;
  PL_TEST_BOOL(set.ApplyStamp(stamp, dirty));

  // the shared edge is the same in both tiles
  for (plUInt32 y = 0; y <= 32; ++y)
    PL_TEST_FLOAT(left.GetHeight(32, y), right.GetHeight(0, y), 0.0f);

  // and the pattern repeats every 8 m, wherever the vertices are
  float fRange = 0.0f;
  for (plUInt32 y = 10; y <= 22; ++y)
  {
    for (plUInt32 x = 24; x <= 28; ++x)
    {
      // world x + 8 is vertex x + 8 - 32 of the right tile
      PL_TEST_FLOAT(left.GetHeight(x, y), right.GetHeight(x - 24, y), 0.01f);
      fRange = plMath::Max(fRange, left.GetHeight(x, y));
    }
  }
  PL_TEST_BOOL(fRange > 0.5f);
}

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, PatternMasksPaint)
{
  plTerrainPattern pattern;
  pattern.MakeBuiltIn(plTerrainPatternShape::Dots, 128);

  plTerrainTileData tile;
  tile.Reset(64);

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Paint;
  stamp.m_vCenter = plVec2(32.0f, 32.0f);
  stamp.m_fRadius = 16.0f;
  stamp.m_fSoftness = 0.0f;
  stamp.m_fStrength = 1.0f;
  stamp.m_uiLayer = 2;
  stamp.m_pPattern = &pattern;
  plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);

  plUInt32 uiPainted = 0, uiBare = 0;
  for (plUInt32 y = 20; y <= 44; ++y)
  {
    for (plUInt32 x = 20; x <= 44; ++x)
    {
      const plVec2 vWorld(static_cast<float>(x), static_cast<float>(y));
      const float fMask = stamp.m_PatternMapping.Evaluate(pattern, vWorld, stamp.m_vCenter, stamp.m_fRadius);
      const plUInt32 uiWeight = PatternLayerWeight(tile.GetLayers(x, y), 2);

      // inside the brush's hard core (Paint keeps two vertices of falloff at its edge) the layer gets the mask's weight
      if ((vWorld - stamp.m_vCenter).GetLength() < stamp.m_fRadius - 2.5f)
      {
        PL_TEST_FLOAT(uiWeight / 255.0f, fMask, 0.01f);
        uiPainted += fMask > 0.5f ? 1 : 0;
        uiBare += fMask <= 0.0f ? 1 : 0;
      }

      plUInt8 indices[3], weights[3];
      plTerrainTileData::UnpackLayers(tile.GetLayers(x, y), indices, weights);
      PL_TEST_INT(plUInt32(weights[0]) + weights[1] + weights[2], 255);
    }
  }
  PL_TEST_BOOL(uiPainted > 0 && uiBare > 0);
}

namespace
{
  /// A cone 10 m high in the middle of a region, on flat ground.
  plTerrainHeightRegion MakeCone(plUInt32 uiSize, bool bWeighted)
  {
    plTerrainHeightRegion region;
    region.Reset(uiSize, uiSize, 1.0f, plVec2::MakeZero());
    const float fMid = (uiSize - 1) * 0.5f;
    for (plUInt32 y = 0; y < uiSize; ++y)
    {
      for (plUInt32 x = 0; x < uiSize; ++x)
      {
        const float d = plVec2(x - fMid, y - fMid).GetLength();
        region.Height(x, y) = plMath::Max(0.0f, 10.0f - d * 0.9f);
        region.m_Weights[y * uiSize + x] = bWeighted ? plTerrainBrushWeight(d, fMid, 0.3f) : 1.0f;
      }
    }
    return region;
  }

  float RegionMaxSlope(const plTerrainHeightRegion& region)
  {
    float fMax = 0.0f;
    for (plUInt32 y = 0; y < region.m_uiHeight; ++y)
    {
      for (plUInt32 x = 0; x + 1 < region.m_uiWidth; ++x)
        fMax = plMath::Max(fMax, plMath::Abs(region.Height(x + 1, y) - region.Height(x, y)));
    }
    for (plUInt32 y = 0; y + 1 < region.m_uiHeight; ++y)
    {
      for (plUInt32 x = 0; x < region.m_uiWidth; ++x)
        fMax = plMath::Max(fMax, plMath::Abs(region.Height(x, y + 1) - region.Height(x, y)));
    }
    return fMax / region.m_fSpacing;
  }

  float MeanInRing(const plTerrainHeightRegion& region, float fInner, float fOuter)
  {
    const float fMid = (region.m_uiWidth - 1) * 0.5f;
    double fSum = 0.0;
    plUInt32 n = 0;
    for (plUInt32 y = 0; y < region.m_uiHeight; ++y)
    {
      for (plUInt32 x = 0; x < region.m_uiWidth; ++x)
      {
        const float d = plVec2(x - fMid, y - fMid).GetLength();
        if (d >= fInner && d < fOuter)
        {
          fSum += region.Height(x, y);
          ++n;
        }
      }
    }
    return n > 0 ? static_cast<float>(fSum / n) : 0.0f;
  }
} // namespace

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, ThermalErosion)
{
  plTerrainErosionSettings settings;
  settings.m_Type = plTerrainErosionType::Thermal;
  settings.m_Talus = plAngle::MakeFromDegree(35.0f);

  PL_TEST_BLOCK(plTestBlock::Enabled, "Conserves mass and leaves no slope above the talus angle")
  {
    plTerrainHeightRegion region = MakeCone(33, false);
    const double fMass = region.ComputeMass();
    PL_TEST_BOOL(RegionMaxSlope(region) > 0.85f);

    settings.m_uiIterations = 600;
    plTerrainErodeThermal(region, settings);

    PL_TEST_DOUBLE(region.ComputeMass(), fMass, fMass * 1e-5);
    const float fTalus = plMath::Tan(settings.m_Talus);
    PL_TEST_BOOL_MSG(RegionMaxSlope(region) <= fTalus * 1.05f, "steepest slope %.3f, talus %.3f", RegionMaxSlope(region), fTalus);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Nothing changes outside the brush")
  {
    plTerrainHeightRegion region = MakeCone(33, true);
    const plTerrainHeightRegion before = region;
    settings.m_uiIterations = 50;
    plTerrainErodeThermal(region, settings);

    bool bChanged = false;
    for (plUInt32 i = 0; i < region.m_Heights.GetCount(); ++i)
    {
      if (region.m_Weights[i] <= 0.0f)
        PL_TEST_FLOAT(region.m_Heights[i], before.m_Heights[i], 0.0f);
      else
        bChanged |= region.m_Heights[i] != before.m_Heights[i];
    }
    PL_TEST_BOOL(bChanged);
  }
}

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, HydraulicErosion)
{
  plTerrainErosionSettings settings;
  settings.m_Type = plTerrainErosionType::Hydraulic;
  settings.m_uiIterations = 32;
  settings.m_fDeposition = 0.3f;
  settings.m_uiSeed = 7;

  plTerrainHeightRegion a = MakeCone(65, true);
  const plTerrainHeightRegion before = a;
  plTerrainHeightRegion b = a;
  plTerrainHeightRegion other = a;

  plTerrainErodeHydraulic(a, settings);
  plTerrainErodeHydraulic(b, settings);
  settings.m_uiSeed = 8;
  plTerrainErodeHydraulic(other, settings);

  // the same seed gives the same bytes, another seed other droplets
  bool bSame = true, bOther = false;
  for (plUInt32 i = 0; i < a.m_Heights.GetCount(); ++i)
  {
    bSame &= a.m_Heights[i] == b.m_Heights[i];
    bOther |= a.m_Heights[i] != other.m_Heights[i];
  }
  PL_TEST_BOOL(bSame);
  PL_TEST_BOOL(bOther);

  // material moves, none is made or lost
  const double fMass = before.ComputeMass();
  PL_TEST_BOOL_MSG(plMath::Abs(a.ComputeMass() - fMass) <= fMass * 0.005, "mass %.3f, was %.3f", a.ComputeMass(), fMass);

  // the cone wears down near its peak and its foot fills up
  PL_TEST_BOOL_MSG(MeanInRing(a, 0.0f, 4.0f) < MeanInRing(before, 0.0f, 4.0f), "peak %.3f, was %.3f", MeanInRing(a, 0.0f, 4.0f), MeanInRing(before, 0.0f, 4.0f));
  PL_TEST_BOOL_MSG(MeanInRing(a, 10.0f, 16.0f) > MeanInRing(before, 10.0f, 16.0f), "foot %.3f, was %.3f", MeanInRing(a, 10.0f, 16.0f), MeanInRing(before, 10.0f, 16.0f));

  // nothing changes where the brush does not reach
  for (plUInt32 i = 0; i < a.m_Heights.GetCount(); ++i)
  {
    if (a.m_Weights[i] <= 0.0f)
      PL_TEST_FLOAT(a.m_Heights[i], before.m_Heights[i], 0.0f);
  }
}

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, ErodeAcrossTiles)
{
  // four tiles meeting at (16, 16), a cone over the corner
  plTerrainTileData tiles[4];
  plTerrainTileSet set;
  for (plUInt32 t = 0; t < 4; ++t)
  {
    const plVec2 vOrigin(static_cast<float>((t % 2) * 16), static_cast<float>((t / 2) * 16));
    tiles[t].Reset(16);
    for (plUInt32 y = 0; y <= 16; ++y)
    {
      for (plUInt32 x = 0; x <= 16; ++x)
      {
        const float d = (vOrigin + plVec2(static_cast<float>(x), static_cast<float>(y)) - plVec2(16.0f, 16.0f)).GetLength();
        tiles[t].SetHeight(x, y, plMath::Max(0.0f, 8.0f - d * 0.9f));
      }
    }

    plTerrainTileSet::Tile tile;
    tile.m_pData = &tiles[t];
    tile.m_vOrigin = plVec3(vOrigin.x, vOrigin.y, 0.0f);
    set.AddTile(tile);
  }

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Erode;
  stamp.m_vCenter = plVec2(16.0f, 16.0f);
  stamp.m_fRadius = 12.0f;
  stamp.m_fSoftness = 0.4f;
  stamp.m_fStrength = 1.0f;
  stamp.m_Erosion.m_uiIterations = 16;
  stamp.m_Erosion.m_uiSeed = 3;
  stamp.m_uiDepositLayer = 4;

  plTerrainTileData before[4];
  for (plUInt32 t = 0; t < 4; ++t)
    before[t] = tiles[t];

  plDynamicArray<plTerrainDirtyRect> dirty;
  PL_TEST_BOOL(set.ApplyStamp(stamp, dirty));

  // the shared edges are the same in every tile that has them
  for (plUInt32 i = 0; i <= 16; ++i)
  {
    PL_TEST_FLOAT(tiles[0].GetHeight(16, i), tiles[1].GetHeight(0, i), 0.0f);
    PL_TEST_FLOAT(tiles[2].GetHeight(16, i), tiles[3].GetHeight(0, i), 0.0f);
    PL_TEST_FLOAT(tiles[0].GetHeight(i, 16), tiles[2].GetHeight(i, 0), 0.0f);
    PL_TEST_FLOAT(tiles[1].GetHeight(i, 16), tiles[3].GetHeight(i, 0), 0.0f);
  }

  // the deposit layer is painted only where the ground rose
  plUInt32 uiDeposits = 0;
  for (plUInt32 t = 0; t < 4; ++t)
  {
    for (plUInt32 y = 0; y <= 16; ++y)
    {
      for (plUInt32 x = 0; x <= 16; ++x)
      {
        const plUInt32 uiWeight = tiles[t].HasLayers() ? PatternLayerWeight(tiles[t].GetLayers(x, y), 4) : 0;
        if (uiWeight > 0)
        {
          PL_TEST_BOOL(tiles[t].GetHeight(x, y) > before[t].GetHeight(x, y));
          ++uiDeposits;
        }
      }
    }
  }
  PL_TEST_BOOL(uiDeposits > 0);

  // the same dab on the same ground gives the same bytes
  plTerrainTileData again[4];
  plTerrainTileSet set2;
  for (plUInt32 t = 0; t < 4; ++t)
  {
    again[t] = before[t];
    plTerrainTileSet::Tile tile = set.GetTile(t);
    tile.m_pData = &again[t];
    set2.AddTile(tile);
  }
  set2.ApplyStamp(stamp, dirty);
  for (plUInt32 t = 0; t < 4; ++t)
    PL_TEST_INT(again[t].ComputeHash(), tiles[t].ComputeHash());
}

PL_CREATE_SIMPLE_TEST(TerrainPatternErosion, PatternPaintHoldsWithinStroke)
{
  // many dabs at one spot paint the layer up to the pattern and no further, so the pattern stays readable
  plTerrainPattern pattern;
  pattern.MakeBuiltIn(plTerrainPatternShape::Cells, 128);

  plTerrainTileData held;
  held.Reset(64);
  held.EnsureLayers(0);
  plTerrainTileData piled = held;
  const plTerrainTileData base = held;

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Paint;
  stamp.m_vCenter = plVec2(32.0f, 32.0f);
  stamp.m_fRadius = 16.0f;
  stamp.m_fSoftness = 0.0f;
  stamp.m_fStrength = 0.5f;
  stamp.m_uiLayer = 2;
  stamp.m_pPattern = &pattern;

  for (plUInt32 k = 0; k < 30; ++k)
  {
    plTerrainApplyStamp(held, plVec2::MakeZero(), 1.0f, stamp, {}, &base);
    plTerrainApplyStamp(piled, plVec2::MakeZero(), 1.0f, stamp);
  }

  plUInt32 uiChecked = 0, uiPiledOver = 0;
  for (plUInt32 y = 20; y <= 44; ++y)
  {
    for (plUInt32 x = 20; x <= 44; ++x)
    {
      const plVec2 vWorld(static_cast<float>(x), static_cast<float>(y));
      if ((vWorld - stamp.m_vCenter).GetLength() >= stamp.m_fRadius - 2.5f)
        continue;

      const float fMask = stamp.m_PatternMapping.Evaluate(pattern, vWorld, stamp.m_vCenter, stamp.m_fRadius);
      PL_TEST_FLOAT(PatternLayerWeight(held.GetLayers(x, y), 2) / 255.0f, fMask, 0.02f);
      uiPiledOver += PatternLayerWeight(piled.GetLayers(x, y), 2) / 255.0f > fMask + 0.2f ? 1 : 0;
      ++uiChecked;
    }
  }

  // without the stroke's start the soft parts of the pattern fill up
  PL_TEST_BOOL(uiChecked > 100);
  PL_TEST_BOOL_MSG(uiPiledOver > uiChecked / 10, "%u of %u vertices piled over the pattern", uiPiledOver, uiChecked);
}
