#include <TerrainPlugin/TerrainPluginPCH.h>

#include <TerrainPlugin/Editing/TerrainBrushKernels.h>

// clang-format off
PL_BEGIN_STATIC_REFLECTED_ENUM(plTerrainBrushOp, 1)
  PL_ENUM_CONSTANT(plTerrainBrushOp::Raise),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Lower),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Smooth),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Flatten),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Noise),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Paint),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Erase),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Hole),
  PL_ENUM_CONSTANT(plTerrainBrushOp::FillHole),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Pattern),
  PL_ENUM_CONSTANT(plTerrainBrushOp::Erode),
PL_END_STATIC_REFLECTED_ENUM;
// clang-format on

namespace
{
  float Frac(float f) { return f - plMath::Floor(f); }

  // TerrainHash2D, ValueNoise2D and FBM2D of TerrainNoise.h, so hand-painted noise matches the brush components'.
  float Hash2D(plVec2 p) { return Frac(plMath::Sin(plAngle::MakeFromRadian(p.Dot(plVec2(127.1f, 311.7f)))) * 43758.5453f); }

  float ValueNoise2D(plVec2 p)
  {
    const plVec2 i(plMath::Floor(p.x), plMath::Floor(p.y));
    const plVec2 f = p - i;
    const plVec2 u(f.x * f.x * (3.0f - 2.0f * f.x), f.y * f.y * (3.0f - 2.0f * f.y));

    const float a = Hash2D(i);
    const float b = Hash2D(i + plVec2(1.0f, 0.0f));
    const float c = Hash2D(i + plVec2(0.0f, 1.0f));
    const float d = Hash2D(i + plVec2(1.0f, 1.0f));

    return plMath::Lerp(plMath::Lerp(a, b, u.x), plMath::Lerp(c, d, u.x), u.y);
  }

  struct Slots
  {
    plUInt8 m_Index[3];
    plUInt8 m_Weight[3];
  };

  Slots Unpack(plUInt64 uiPacked)
  {
    Slots s;
    plTerrainTileData::UnpackLayers(uiPacked, s.m_Index, s.m_Weight);
    return s;
  }

  plUInt64 Pack(const Slots& s) { return plTerrainTileData::PackLayers(s.m_Index, s.m_Weight); }

  /// A layer's share of packed layers, 0 to 1.
  float PackedLayerShare(plUInt64 uiPacked, plUInt8 uiLayer)
  {
    const Slots s = Unpack(uiPacked);
    plUInt32 uiWeight = 0, uiTotal = 0;
    for (plUInt32 i = 0; i < 3; ++i)
    {
      uiTotal += s.m_Weight[i];
      if (s.m_Index[i] == uiLayer)
        uiWeight += s.m_Weight[i];
    }
    return uiTotal > 0 ? static_cast<float>(uiWeight) / uiTotal : 0.0f;
  }

  /// Sorts the slots by weight, strongest first.
  void SortSlots(Slots& s)
  {
    for (plUInt32 i = 0; i < 3; ++i)
      for (plUInt32 j = i + 1; j < 3; ++j)
        if (s.m_Weight[j] > s.m_Weight[i])
        {
          plMath::Swap(s.m_Weight[i], s.m_Weight[j]);
          plMath::Swap(s.m_Index[i], s.m_Index[j]);
        }
  }
} // namespace

float plTerrainBrushWeight(float fDistance, float fRadius, float fSoftness)
{
  if (fRadius <= 0.0f || fDistance >= fRadius)
    return 0.0f;

  const float fInner = fRadius * (1.0f - plMath::Clamp(fSoftness, 0.0f, 1.0f));
  if (fDistance <= fInner)
    return 1.0f;

  const float t = (fRadius - fDistance) / (fRadius - fInner);
  return t * t * (3.0f - 2.0f * t);
}

float plTerrainNoise2D(plVec2 vPosition)
{
  const float n = ValueNoise2D(vPosition) * 0.6667f + ValueNoise2D(vPosition * 2.03f) * 0.3333f;
  return n * 2.0f - 1.0f;
}

void plTerrainDirtyRect::Add(plUInt32 uiX, plUInt32 uiY)
{
  m_uiMinX = plMath::Min(m_uiMinX, uiX);
  m_uiMinY = plMath::Min(m_uiMinY, uiY);
  m_uiMaxX = plMath::Max(m_uiMaxX, uiX);
  m_uiMaxY = plMath::Max(m_uiMaxY, uiY);
}

void plTerrainDirtyRect::Add(const plTerrainDirtyRect& other)
{
  if (other.IsEmpty())
    return;

  Add(other.m_uiMinX, other.m_uiMinY);
  Add(other.m_uiMaxX, other.m_uiMaxY);
}

plUInt64 plTerrainAddLayer(plUInt64 uiPacked, plUInt8 uiLayer, float fAmount, plUInt32 uiLockedLayers)
{
  if (plTerrainTileData::IsHole(uiPacked) || fAmount <= 0.0f)
    return uiPacked;

  Slots s = Unpack(uiPacked);

  bool bLocked[3] = {false, false, false};
  for (plUInt32 i = 0; i < 3; ++i)
  {
    const plUInt8 uiIndex = s.m_Index[i];
    bLocked[i] = s.m_Weight[i] > 0 && uiIndex != uiLayer && uiIndex < 32 && (uiLockedLayers & (1u << uiIndex)) != 0;
  }

  // the slot that holds the layer, else the weakest unlocked one is given to it
  plUInt32 k = 3;
  for (plUInt32 i = 0; i < 3; ++i)
    if (s.m_Index[i] == uiLayer && s.m_Weight[i] > 0)
      k = i;

  if (k == 3)
  {
    for (plUInt32 i = 0; i < 3; ++i)
      if (!bLocked[i] && (k == 3 || s.m_Weight[i] < s.m_Weight[k]))
        k = i;

    if (k == 3)
      return uiPacked; // every slot holds a locked layer

    s.m_Index[k] = uiLayer;
    s.m_Weight[k] = 0;
  }

  float w[3];
  float fLocked = 0.0f;
  for (plUInt32 i = 0; i < 3; ++i)
  {
    w[i] = s.m_Weight[i] / 255.0f;
    if (bLocked[i])
      fLocked += w[i];
  }

  const float fFree = plMath::Max(0.0f, 1.0f - fLocked);
  w[k] = plMath::Min(fFree, w[k] + fAmount);

  // the other unlocked layers share what is left, in their current proportion
  float fRest = 0.0f;
  for (plUInt32 i = 0; i < 3; ++i)
    if (i != k && !bLocked[i])
      fRest += w[i];

  const float fLeft = fFree - w[k];
  for (plUInt32 i = 0; i < 3; ++i)
  {
    if (i != k && !bLocked[i])
      w[i] = fRest > 0.0f ? w[i] * fLeft / fRest : 0.0f;
  }

  // nothing else unlocked to share with: the layer takes all that is free
  if (fRest <= 0.0f)
    w[k] = fFree;

  plUInt32 uiSum = 0;
  for (plUInt32 i = 0; i < 3; ++i)
  {
    // locked layers keep their exact weight
    if (!bLocked[i])
      s.m_Weight[i] = static_cast<plUInt8>(plMath::Clamp(w[i] * 255.0f + 0.5f, 0.0f, 255.0f));
    uiSum += s.m_Weight[i];
  }

  // rounding goes to the painted layer, so the total stays at 255
  s.m_Weight[k] = static_cast<plUInt8>(plMath::Clamp<plInt32>(static_cast<plInt32>(s.m_Weight[k]) + 255 - static_cast<plInt32>(uiSum), 0, 255));

  // unused slots do not keep a stale index
  for (plUInt32 i = 0; i < 3; ++i)
    if (s.m_Weight[i] == 0)
      s.m_Index[i] = s.m_Index[k];

  return Pack(s);
}

plUInt64 plTerrainMakeHole(plUInt64 uiPacked)
{
  if (plTerrainTileData::IsHole(uiPacked))
    return uiPacked;

  Slots s = Unpack(uiPacked);
  SortSlots(s);

  Slots hole;
  hole.m_Index[0] = plTerrainTileData::s_uiHoleLayer;
  hole.m_Weight[0] = 0;
  hole.m_Index[1] = s.m_Index[0];
  hole.m_Weight[1] = s.m_Weight[0];
  hole.m_Index[2] = s.m_Index[1];
  hole.m_Weight[2] = s.m_Weight[1];
  return Pack(hole);
}

plUInt64 plTerrainReplaceLayer(plUInt64 uiPacked, plUInt8 uiFrom, plUInt8 uiTo)
{
  if (plTerrainTileData::IsHole(uiPacked) || uiFrom == uiTo)
    return uiPacked;

  Slots s = Unpack(uiPacked);

  plUInt32 uiToSlot = 3;
  for (plUInt32 i = 0; i < 3; ++i)
    if (s.m_Index[i] == uiTo && s.m_Weight[i] > 0)
      uiToSlot = i;

  bool bChanged = false;
  for (plUInt32 i = 0; i < 3; ++i)
  {
    if (s.m_Index[i] != uiFrom || s.m_Weight[i] == 0)
      continue;

    bChanged = true;
    if (uiToSlot != 3)
    {
      // the slot of uiTo takes the weight; this one empties
      s.m_Weight[uiToSlot] = static_cast<plUInt8>(plMath::Min<plUInt32>(255u, plUInt32(s.m_Weight[uiToSlot]) + s.m_Weight[i]));
      s.m_Weight[i] = 0;
    }
    else
    {
      s.m_Index[i] = uiTo;
      uiToSlot = i;
    }
  }

  if (!bChanged)
    return uiPacked;

  // unused slots do not keep a stale index
  for (plUInt32 i = 0; i < 3; ++i)
    if (s.m_Weight[i] == 0)
      s.m_Index[i] = s.m_Index[uiToSlot];

  return Pack(s);
}

plUInt64 plTerrainFillHole(plUInt64 uiPacked, plUInt8 uiBaseLayer)
{
  if (!plTerrainTileData::IsHole(uiPacked))
    return uiPacked;

  const Slots hole = Unpack(uiPacked);

  Slots s;
  s.m_Index[0] = hole.m_Index[1];
  s.m_Weight[0] = hole.m_Weight[1];
  s.m_Index[1] = hole.m_Index[2];
  s.m_Weight[1] = hole.m_Weight[2];
  s.m_Index[2] = s.m_Index[0];
  s.m_Weight[2] = 0;

  const plUInt32 uiSum = plUInt32(s.m_Weight[0]) + s.m_Weight[1];
  if (uiSum == 0)
  {
    const plUInt8 indices[3] = {uiBaseLayer, uiBaseLayer, uiBaseLayer};
    const plUInt8 weights[3] = {255, 0, 0};
    return plTerrainTileData::PackLayers(indices, weights);
  }

  // the third layer was dropped by the hole; the two kept ones take its weight
  s.m_Weight[0] = static_cast<plUInt8>(255 - (s.m_Weight[1] * 255u + uiSum / 2) / uiSum);
  s.m_Weight[1] = static_cast<plUInt8>(255 - s.m_Weight[0]);
  return Pack(s);
}

plTerrainDirtyRect plTerrainApplyStamp(plTerrainTileData& ref_tile, plVec2 vTileOrigin, float fGridSpacing, const plTerrainBrushStamp& stamp, const plTerrainHeightLookup& smoothLookup, const plTerrainTileData* pStrokeBase)
{
  plTerrainDirtyRect dirty;

  if (ref_tile.IsEmpty() || fGridSpacing <= 0.0f || stamp.m_fRadius <= 0.0f)
    return dirty;

  const plInt32 iLast = static_cast<plInt32>(ref_tile.GetCellsPerSide());
  const plVec2 vLocal = (stamp.m_vCenter - vTileOrigin) / fGridSpacing;
  const float fRadiusCells = stamp.m_fRadius / fGridSpacing;

  const plInt32 x0 = plMath::Max(0, static_cast<plInt32>(plMath::Floor(vLocal.x - fRadiusCells)));
  const plInt32 y0 = plMath::Max(0, static_cast<plInt32>(plMath::Floor(vLocal.y - fRadiusCells)));
  const plInt32 x1 = plMath::Min(iLast, static_cast<plInt32>(plMath::Ceil(vLocal.x + fRadiusCells)));
  const plInt32 y1 = plMath::Min(iLast, static_cast<plInt32>(plMath::Ceil(vLocal.y + fRadiusCells)));

  if (x0 > x1 || y0 > y1)
    return dirty;

  const plTerrainBrushOp::Enum op = stamp.m_Op;
  const bool bLayers = (op == plTerrainBrushOp::Paint || op == plTerrainBrushOp::Erase || op == plTerrainBrushOp::Hole || op == plTerrainBrushOp::FillHole);

  if (bLayers)
  {
    if (op == plTerrainBrushOp::FillHole && !ref_tile.HasLayers())
      return dirty; // a tile without layers has no holes

    ref_tile.EnsureLayers(stamp.m_uiBaseLayer);
  }

  // Smooth reads the heights from before the dab, one vertex beyond the rectangle, across the tile edge if it can
  const plInt32 iCopyW = x1 - x0 + 3;
  plDynamicArray<float> before;
  if (op == plTerrainBrushOp::Smooth)
  {
    before.SetCountUninitialized(iCopyW * (y1 - y0 + 3));
    for (plInt32 y = y0 - 1; y <= y1 + 1; ++y)
    {
      for (plInt32 x = x0 - 1; x <= x1 + 1; ++x)
      {
        float h;
        const bool bInside = x >= 0 && y >= 0 && x <= iLast && y <= iLast;
        if (bInside)
          h = ref_tile.GetHeight(x, y);
        else if (!smoothLookup.IsValid() || !smoothLookup(x, y, h))
          h = ref_tile.GetHeight(plMath::Clamp(x, 0, iLast), plMath::Clamp(y, 0, iLast));

        before[(y - y0 + 1) * iCopyW + (x - x0 + 1)] = h;
      }
    }
  }

  const float fStrength = plMath::Clamp(stamp.m_fStrength, 0.0f, 1.0f);

  // Paint and Erase fall off over at least two vertices, however hard the brush: a layer weight that jumps from full to
  // nothing between neighbouring vertices renders as a stepped edge along the grid
  float fSoftness = stamp.m_fSoftness;
  if ((op == plTerrainBrushOp::Paint || op == plTerrainBrushOp::Erase) && stamp.m_fRadius > 0.0f)
    fSoftness = plMath::Max(fSoftness, plMath::Min(1.0f, 2.0f * fGridSpacing / stamp.m_fRadius));

  for (plInt32 y = y0; y <= y1; ++y)
  {
    for (plInt32 x = x0; x <= x1; ++x)
    {
      const plVec2 vWorld = vTileOrigin + plVec2(static_cast<float>(x), static_cast<float>(y)) * fGridSpacing;
      const float w = plTerrainBrushWeight((vWorld - stamp.m_vCenter).GetLength(), stamp.m_fRadius, fSoftness);
      if (w <= 0.0f)
        continue;

      // a pattern on Paint and Erase paints through it
      const bool bMasked = stamp.m_pPattern != nullptr && (op == plTerrainBrushOp::Paint || op == plTerrainBrushOp::Erase);
      const float fMask = bMasked ? stamp.m_PatternMapping.Evaluate(*stamp.m_pPattern, vWorld, stamp.m_vCenter, stamp.m_fRadius) : 1.0f;
      float fEffect = fStrength * w * fMask;
      if (bMasked && fEffect <= 0.0f)
        continue;

      // and holds within a stroke, as Pattern does: the layer goes toward its weight at the stroke's start plus the
      // pattern's share of the rest, never past it, so the pattern stays visible however long the stroke rubs
      if (bMasked && pStrokeBase != nullptr && pStrokeBase->GetCellsPerSide() == ref_tile.GetCellsPerSide() && pStrokeBase->HasLayers() && ref_tile.HasLayers())
      {
        const plUInt8 uiPainted = op == plTerrainBrushOp::Paint ? stamp.m_uiLayer : stamp.m_uiBaseLayer;
        const float fBase = PackedLayerShare(pStrokeBase->GetLayers(x, y), uiPainted);
        const float fNow = PackedLayerShare(ref_tile.GetLayers(x, y), uiPainted);
        const float fTarget = fBase + (1.0f - fBase) * fMask;
        if (fNow >= fTarget - 0.002f)
          continue;
        fEffect = (fTarget - fNow) * plMath::Min(1.0f, fStrength * w);
      }

      if (bLayers)
      {
        const plUInt64 uiOld = ref_tile.GetLayers(x, y);
        plUInt64 uiNew = uiOld;

        switch (op)
        {
          case plTerrainBrushOp::Paint:
            uiNew = plTerrainAddLayer(uiOld, stamp.m_uiLayer, fEffect, stamp.m_uiLockedLayers);
            break;
          case plTerrainBrushOp::Erase:
            uiNew = plTerrainAddLayer(uiOld, stamp.m_uiBaseLayer, fEffect, stamp.m_uiLockedLayers);
            break;
          case plTerrainBrushOp::Hole:
            if (w >= 0.5f)
              uiNew = plTerrainMakeHole(uiOld);
            break;
          case plTerrainBrushOp::FillHole:
            uiNew = plTerrainFillHole(uiOld, stamp.m_uiBaseLayer);
            break;
          default:
            break;
        }

        if (uiNew != uiOld)
        {
          ref_tile.SetLayers(x, y, uiNew);
          dirty.Add(x, y);
        }

        continue;
      }

      const float fOld = ref_tile.GetHeight(x, y);
      float fNew = fOld;

      switch (op)
      {
        case plTerrainBrushOp::Raise:
          fNew = fOld + stamp.m_fAmount * fEffect;
          break;

        case plTerrainBrushOp::Lower:
          fNew = fOld - stamp.m_fAmount * fEffect;
          break;

        case plTerrainBrushOp::Smooth:
        {
          // 3x3 binomial filter (1 2 1) of the heights before the dab
          const plInt32 cx = x - x0 + 1;
          const plInt32 cy = y - y0 + 1;
          float fSum = 0.0f;
          for (plInt32 dy = -1; dy <= 1; ++dy)
            for (plInt32 dx = -1; dx <= 1; ++dx)
              fSum += before[(cy + dy) * iCopyW + (cx + dx)] * static_cast<float>((2 - plMath::Abs(dx)) * (2 - plMath::Abs(dy)));

          fNew = fOld + (fSum / 16.0f - fOld) * plMath::Min(1.0f, fEffect);
          break;
        }

        case plTerrainBrushOp::Flatten:
          fNew = fOld + (stamp.m_fTargetHeight - fOld) * plMath::Min(1.0f, fEffect);
          break;

        case plTerrainBrushOp::Noise:
          fNew = fOld + plTerrainNoise2D(vWorld / plMath::Max(stamp.m_fNoiseScale, 0.01f)) * stamp.m_fAmount * fEffect;
          break;

        case plTerrainBrushOp::Pattern:
        {
          if (stamp.m_pPattern == nullptr)
            break;

          // toward the height at the stroke's start plus the pattern, and only that way: later dabs of a stroke add to
          // what earlier ones raised instead of pulling it back, and rubbing over a spot does not pile it up
          const float fBase = (pStrokeBase != nullptr && pStrokeBase->GetCellsPerSide() == ref_tile.GetCellsPerSide()) ? pStrokeBase->GetHeight(x, y) : fOld;
          const float fPattern = stamp.m_PatternMapping.Evaluate(*stamp.m_pPattern, vWorld, stamp.m_vCenter, stamp.m_fRadius);
          const float fTarget = fBase + (stamp.m_bInvert ? -fPattern : fPattern) * stamp.m_fAmount;
          const bool bToward = stamp.m_bInvert ? fTarget < fOld : fTarget > fOld;
          if (bToward)
            fNew = fOld + (fTarget - fOld) * plMath::Min(1.0f, fEffect);
          break;
        }

        default:
          break;
      }

      if (fNew != fOld)
      {
        ref_tile.SetHeight(x, y, fNew);
        dirty.Add(x, y);
      }
    }
  }

  return dirty;
}

void plTerrainAddLayerCoverage(const plTerrainTileData& tile, plUInt8 uiDefaultLayer, plArrayPtr<double> inout_coverage)
{
  PL_ASSERT_DEV(inout_coverage.GetCount() >= 256, "Layer coverage needs one entry per layer index");

  if (!tile.HasLayers())
  {
    inout_coverage[uiDefaultLayer] += static_cast<double>(tile.GetHeights().GetCount());
    return;
  }

  for (plUInt64 uiPacked : tile.GetLayers())
  {
    if (plTerrainTileData::IsHole(uiPacked))
    {
      inout_coverage[plTerrainTileData::s_uiHoleLayer] += 1.0;
      continue;
    }

    plUInt8 indices[3], weights[3];
    plTerrainTileData::UnpackLayers(uiPacked, indices, weights);
    for (plUInt32 i = 0; i < 3; ++i)
      inout_coverage[indices[i]] += weights[i] / 255.0;
  }
}
