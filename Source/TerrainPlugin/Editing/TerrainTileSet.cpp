#include <TerrainPlugin/TerrainPluginPCH.h>

#include <TerrainPlugin/Editing/TerrainTileSet.h>

namespace
{
  /// The heights of a rectangle of a tile before a Smooth dab, which tiles next to it read across their edge.
  struct Snapshot
  {
    plUInt32 m_uiTile = 0;
    plInt32 m_iMinX = 0;
    plInt32 m_iMinY = 0;
    plInt32 m_iMaxX = -1;
    plInt32 m_iMaxY = -1;
    plDynamicArray<float> m_Heights;
  };

  /// The vertex rectangle of a tile within a circle (clamped to the tile); false when the circle misses the tile.
  bool GetVertexRect(const plTerrainTileSet::Tile& tile, plVec2 vCenter, float fRadius, plInt32& out_iMinX, plInt32& out_iMinY, plInt32& out_iMaxX, plInt32& out_iMaxY)
  {
    const plInt32 iLast = static_cast<plInt32>(tile.m_pData->GetCellsPerSide());
    const plVec2 vLocal = (vCenter - tile.m_vOrigin.GetAsVec2()) / tile.m_fGridSpacing;
    const float fR = fRadius / tile.m_fGridSpacing;

    out_iMinX = plMath::Max(0, static_cast<plInt32>(plMath::Floor(vLocal.x - fR)));
    out_iMinY = plMath::Max(0, static_cast<plInt32>(plMath::Floor(vLocal.y - fR)));
    out_iMaxX = plMath::Min(iLast, static_cast<plInt32>(plMath::Ceil(vLocal.x + fR)));
    out_iMaxY = plMath::Min(iLast, static_cast<plInt32>(plMath::Ceil(vLocal.y + fR)));
    return out_iMinX <= out_iMaxX && out_iMinY <= out_iMaxY;
  }
} // namespace

plUInt32 plTerrainTileSet::AddTile(const Tile& tile)
{
  PL_ASSERT_DEV(tile.m_pData != nullptr && !tile.m_pData->IsEmpty(), "A terrain tile set needs tiles with data");
  PL_ASSERT_DEV(tile.m_fGridSpacing > 0.0f, "Invalid grid spacing");
  m_Tiles.PushBack(tile);
  return m_Tiles.GetCount() - 1;
}

plRectFloat plTerrainTileSet::GetTileArea(plUInt32 uiIndex) const
{
  const Tile& tile = m_Tiles[uiIndex];
  const float fSize = tile.m_pData->GetCellsPerSide() * tile.m_fGridSpacing;
  return plRectFloat(tile.m_vOrigin.x, tile.m_vOrigin.y, fSize, fSize);
}

void plTerrainTileSet::FindTiles(plVec2 vCenter, float fRadius, plDynamicArray<plUInt32>& out_tiles) const
{
  out_tiles.Clear();

  for (plUInt32 i = 0; i < m_Tiles.GetCount(); ++i)
  {
    const plRectFloat area = GetTileArea(i);
    if (vCenter.x + fRadius >= area.x && vCenter.x - fRadius <= area.Right() && vCenter.y + fRadius >= area.y && vCenter.y - fRadius <= area.Bottom())
      out_tiles.PushBack(i);
  }
}

bool plTerrainTileSet::GatherRegion(plVec2 vCenter, float fRadius, float fSoftness, float fStrength, plTerrainHeightRegion& out_region) const
{
  plHybridArray<plUInt32, 16> tiles;
  FindTiles(vCenter, fRadius, tiles);
  if (tiles.IsEmpty())
    return false;

  // the grid of the first tile; tiles of one terrain share it
  const Tile& reference = m_Tiles[tiles[0]];
  const float fSpacing = reference.m_fGridSpacing;
  const plVec2 vRefOrigin = reference.m_vOrigin.GetAsVec2();
  const plInt32 x0 = static_cast<plInt32>(plMath::Floor((vCenter.x - fRadius - vRefOrigin.x) / fSpacing));
  const plInt32 y0 = static_cast<plInt32>(plMath::Floor((vCenter.y - fRadius - vRefOrigin.y) / fSpacing));
  const plInt32 x1 = static_cast<plInt32>(plMath::Ceil((vCenter.x + fRadius - vRefOrigin.x) / fSpacing));
  const plInt32 y1 = static_cast<plInt32>(plMath::Ceil((vCenter.y + fRadius - vRefOrigin.y) / fSpacing));

  out_region.Reset(static_cast<plUInt32>(x1 - x0 + 1), static_cast<plUInt32>(y1 - y0 + 1), fSpacing, vRefOrigin + plVec2(static_cast<float>(x0), static_cast<float>(y0)) * fSpacing);

  float fCenterHeight = reference.m_vOrigin.z;
  SampleHeight(vCenter, fCenterHeight);

  for (plUInt32 y = 0; y < out_region.m_uiHeight; ++y)
  {
    for (plUInt32 x = 0; x < out_region.m_uiWidth; ++x)
    {
      const plVec2 vWorld = out_region.m_vOrigin + plVec2(static_cast<float>(x), static_cast<float>(y)) * fSpacing;

      bool bHeld = false, bEditable = true;
      float fHeight = fCenterHeight;
      for (plUInt32 uiTile : tiles)
      {
        const Tile& tile = m_Tiles[uiTile];
        const plVec2 vLocal = (vWorld - tile.m_vOrigin.GetAsVec2()) / tile.m_fGridSpacing;
        const plInt32 ix = static_cast<plInt32>(plMath::Round(vLocal.x));
        const plInt32 iy = static_cast<plInt32>(plMath::Round(vLocal.y));
        const plInt32 iLast = static_cast<plInt32>(tile.m_pData->GetCellsPerSide());
        if (plMath::Abs(vLocal.x - ix) > 0.01f || plMath::Abs(vLocal.y - iy) > 0.01f || ix < 0 || iy < 0 || ix > iLast || iy > iLast)
          continue;

        fHeight = tile.m_pData->GetHeight(ix, iy) + tile.m_vOrigin.z;
        bHeld = true;
        bEditable &= tile.m_bEditable;
      }

      // outside the terrain the height of the brush centre stands in, so droplets see no cliff there
      out_region.Height(x, y) = fHeight;
      out_region.m_Weights[y * out_region.m_uiWidth + x] = (bHeld && bEditable) ? plTerrainBrushWeight((vWorld - vCenter).GetLength(), fRadius, fSoftness) * fStrength : 0.0f;
    }
  }

  return true;
}

void plTerrainTileSet::ScatterRegion(const plTerrainHeightRegion& before, const plTerrainHeightRegion& after, plUInt8 uiDepositLayer, plUInt8 uiBaseLayer, plUInt32 uiLockedLayers, plDynamicArray<plTerrainDirtyRect>& out_dirty)
{
  out_dirty.Clear();
  out_dirty.SetCount(m_Tiles.GetCount());

  const plVec2 vRegionCenter = after.m_vOrigin + plVec2(static_cast<float>(after.m_uiWidth - 1), static_cast<float>(after.m_uiHeight - 1)) * (0.5f * after.m_fSpacing);
  plHybridArray<plUInt32, 16> tiles;
  FindTiles(vRegionCenter, 0.5f * plMath::Max(after.m_uiWidth, after.m_uiHeight) * after.m_fSpacing * 1.5f, tiles);

  for (plUInt32 uiTile : tiles)
  {
    Tile& tile = m_Tiles[uiTile];
    if (!tile.m_bEditable)
      continue;

    const plInt32 iLast = static_cast<plInt32>(tile.m_pData->GetCellsPerSide());
    for (plUInt32 y = 0; y < after.m_uiHeight; ++y)
    {
      for (plUInt32 x = 0; x < after.m_uiWidth; ++x)
      {
        const plUInt32 i = y * after.m_uiWidth + x;
        if (after.m_Weights[i] <= 0.0f || after.m_Heights[i] == before.m_Heights[i])
          continue;

        const plVec2 vWorld = after.m_vOrigin + plVec2(static_cast<float>(x), static_cast<float>(y)) * after.m_fSpacing;
        const plVec2 vLocal = (vWorld - tile.m_vOrigin.GetAsVec2()) / tile.m_fGridSpacing;
        const plInt32 ix = static_cast<plInt32>(plMath::Round(vLocal.x));
        const plInt32 iy = static_cast<plInt32>(plMath::Round(vLocal.y));
        if (plMath::Abs(vLocal.x - ix) > 0.01f || plMath::Abs(vLocal.y - iy) > 0.01f || ix < 0 || iy < 0 || ix > iLast || iy > iLast)
          continue;

        tile.m_pData->SetHeight(ix, iy, after.m_Heights[i] - tile.m_vOrigin.z);
        out_dirty[uiTile].Add(ix, iy);

        // sediment that settled paints the deposit layer
        const float fRise = after.m_Heights[i] - before.m_Heights[i];
        if (uiDepositLayer != 255 && fRise > 0.0f)
        {
          tile.m_pData->EnsureLayers(uiBaseLayer);
          const plUInt64 uiOld = tile.m_pData->GetLayers(ix, iy);
          tile.m_pData->SetLayers(ix, iy, plTerrainAddLayer(uiOld, uiDepositLayer, plMath::Min(1.0f, fRise / 0.25f), uiLockedLayers));
        }
      }
    }
  }
}

bool plTerrainTileSet::ApplyStamp(const plTerrainBrushStamp& stamp, plDynamicArray<plTerrainDirtyRect>& out_dirty)
{
  out_dirty.Clear();
  out_dirty.SetCount(m_Tiles.GetCount());

  // erosion moves material between vertices of different tiles, so it works on one region across them
  if (stamp.m_Op == plTerrainBrushOp::Erode)
  {
    plTerrainHeightRegion region;
    if (!GatherRegion(stamp.m_vCenter, stamp.m_fRadius, stamp.m_fSoftness, plMath::Clamp(stamp.m_fStrength, 0.0f, 1.0f), region))
      return false;

    const plTerrainHeightRegion before = region;
    plTerrainErode(region, stamp.m_Erosion);
    ScatterRegion(before, region, stamp.m_uiDepositLayer, stamp.m_uiBaseLayer, stamp.m_uiLockedLayers, out_dirty);

    for (const plTerrainDirtyRect& rect : out_dirty)
    {
      if (!rect.IsEmpty())
        return true;
    }
    return false;
  }

  plHybridArray<plUInt32, 16> tiles;
  FindTiles(stamp.m_vCenter, stamp.m_fRadius, tiles);
  if (tiles.IsEmpty())
    return false;

  // Smooth reads the heights next to a tile's edge from the tile there, as they were before the dab, so both copies of
  // the edge come out the same however the tiles are ordered
  plHybridArray<Snapshot, 16> snapshots;
  if (stamp.m_Op == plTerrainBrushOp::Smooth)
  {
    plHybridArray<plUInt32, 16> around;
    float fMaxSpacing = 0.0f;
    for (const Tile& tile : m_Tiles)
      fMaxSpacing = plMath::Max(fMaxSpacing, tile.m_fGridSpacing);
    FindTiles(stamp.m_vCenter, stamp.m_fRadius + 2.0f * fMaxSpacing, around);

    for (plUInt32 uiTile : around)
    {
      const Tile& tile = m_Tiles[uiTile];
      Snapshot& snapshot = snapshots.ExpandAndGetRef();
      snapshot.m_uiTile = uiTile;
      if (!GetVertexRect(tile, stamp.m_vCenter, stamp.m_fRadius + 2.0f * tile.m_fGridSpacing, snapshot.m_iMinX, snapshot.m_iMinY, snapshot.m_iMaxX, snapshot.m_iMaxY))
      {
        snapshots.PopBack();
        continue;
      }

      const plInt32 iW = snapshot.m_iMaxX - snapshot.m_iMinX + 1;
      snapshot.m_Heights.SetCountUninitialized(iW * (snapshot.m_iMaxY - snapshot.m_iMinY + 1));
      for (plInt32 y = snapshot.m_iMinY; y <= snapshot.m_iMaxY; ++y)
        for (plInt32 x = snapshot.m_iMinX; x <= snapshot.m_iMaxX; ++x)
          snapshot.m_Heights[(y - snapshot.m_iMinY) * iW + (x - snapshot.m_iMinX)] = tile.m_pData->GetHeight(x, y);
    }
  }

  bool bChanged = false;

  for (plUInt32 uiTile : tiles)
  {
    Tile& tile = m_Tiles[uiTile];
    if (!tile.m_bEditable)
      continue;

    auto lookup = [&](plInt32 iX, plInt32 iY, float& out_fHeight) -> bool
    {
      const plVec2 vWorld = tile.m_vOrigin.GetAsVec2() + plVec2(static_cast<float>(iX), static_cast<float>(iY)) * tile.m_fGridSpacing;

      for (const Snapshot& snapshot : snapshots)
      {
        if (snapshot.m_uiTile == uiTile)
          continue;

        const Tile& other = m_Tiles[snapshot.m_uiTile];
        const plVec2 vLocal = (vWorld - other.m_vOrigin.GetAsVec2()) / other.m_fGridSpacing;
        const plInt32 iOX = static_cast<plInt32>(plMath::Round(vLocal.x));
        const plInt32 iOY = static_cast<plInt32>(plMath::Round(vLocal.y));

        // only vertices that line up with the other tile's grid
        if (plMath::Abs(vLocal.x - iOX) > 0.01f || plMath::Abs(vLocal.y - iOY) > 0.01f)
          continue;
        if (iOX < snapshot.m_iMinX || iOX > snapshot.m_iMaxX || iOY < snapshot.m_iMinY || iOY > snapshot.m_iMaxY)
          continue;

        const plInt32 iW = snapshot.m_iMaxX - snapshot.m_iMinX + 1;
        out_fHeight = snapshot.m_Heights[(iOY - snapshot.m_iMinY) * iW + (iOX - snapshot.m_iMinX)] + other.m_vOrigin.z - tile.m_vOrigin.z;
        return true;
      }

      return false;
    };

    plTerrainBrushStamp local = stamp;
    local.m_fTargetHeight = stamp.m_fTargetHeight - tile.m_vOrigin.z;

    out_dirty[uiTile] = plTerrainApplyStamp(*tile.m_pData, tile.m_vOrigin.GetAsVec2(), tile.m_fGridSpacing, local, plTerrainHeightLookup(lookup), tile.m_pStrokeBase);
    bChanged |= !out_dirty[uiTile].IsEmpty();
  }

  return bChanged;
}

bool plTerrainTileSet::SampleHeight(plVec2 vPosition, float& out_fHeight, plUInt32* out_pTile) const
{
  for (plUInt32 i = 0; i < m_Tiles.GetCount(); ++i)
  {
    const Tile& tile = m_Tiles[i];
    const plTerrainTileData& data = *tile.m_pData;
    const float fLast = static_cast<float>(data.GetCellsPerSide());
    const plVec2 vLocal = (vPosition - tile.m_vOrigin.GetAsVec2()) / tile.m_fGridSpacing;

    if (vLocal.x < 0.0f || vLocal.y < 0.0f || vLocal.x > fLast || vLocal.y > fLast)
      continue;

    const plUInt32 uiX0 = plMath::Min(static_cast<plUInt32>(vLocal.x), data.GetCellsPerSide() - 1);
    const plUInt32 uiY0 = plMath::Min(static_cast<plUInt32>(vLocal.y), data.GetCellsPerSide() - 1);
    const float fX = vLocal.x - uiX0;
    const float fY = vLocal.y - uiY0;

    // a hole vertex takes every triangle around it away
    if (data.IsHole(uiX0, uiY0) || data.IsHole(uiX0 + 1, uiY0) || data.IsHole(uiX0, uiY0 + 1) || data.IsHole(uiX0 + 1, uiY0 + 1))
      return false;

    const float h00 = data.GetHeight(uiX0, uiY0);
    const float h10 = data.GetHeight(uiX0 + 1, uiY0);
    const float h01 = data.GetHeight(uiX0, uiY0 + 1);
    const float h11 = data.GetHeight(uiX0 + 1, uiY0 + 1);

    out_fHeight = tile.m_vOrigin.z + plMath::Lerp(plMath::Lerp(h00, h10, fX), plMath::Lerp(h01, h11, fX), fY);
    if (out_pTile != nullptr)
      *out_pTile = i;
    return true;
  }

  return false;
}

plVec3 plTerrainTileSet::SampleNormal(plVec2 vPosition) const
{
  plUInt32 uiTile = 0;
  float fCenter = 0.0f;
  if (!SampleHeight(vPosition, fCenter, &uiTile))
    return plVec3(0, 0, 1);

  const float d = m_Tiles[uiTile].m_fGridSpacing;
  auto height = [&](plVec2 v)
  {
    float h = fCenter;
    SampleHeight(v, h);
    return h;
  };

  const float fDx = height(vPosition + plVec2(d, 0)) - height(vPosition - plVec2(d, 0));
  const float fDy = height(vPosition + plVec2(0, d)) - height(vPosition - plVec2(0, d));
  plVec3 vNormal(-fDx, -fDy, 2.0f * d);
  vNormal.Normalize();
  return vNormal;
}

bool plTerrainTileSet::Raycast(const plVec3& vStart, const plVec3& vDirection, float fMaxDistance, plVec3& out_vPosition, plVec3& out_vNormal, plUInt32* out_pTile) const
{
  if (m_Tiles.IsEmpty())
    return false;

  plVec3 vDir = vDirection;
  if (vDir.NormalizeIfNotZero(plVec3::MakeZero()).Failed())
    return false;

  // the part of the ray over the tiles' area
  plRectFloat bounds = GetTileArea(0);
  float fMinSpacing = m_Tiles[0].m_fGridSpacing;
  for (plUInt32 i = 1; i < m_Tiles.GetCount(); ++i)
  {
    bounds.ExpandToInclude(GetTileArea(i));
    fMinSpacing = plMath::Min(fMinSpacing, m_Tiles[i].m_fGridSpacing);
  }

  float fNear = 0.0f;
  float fFar = fMaxDistance;
  const float fStart[2] = {vStart.x, vStart.y};
  const float fDirs[2] = {vDir.x, vDir.y};
  const float fMin[2] = {bounds.x, bounds.y};
  const float fMax[2] = {bounds.Right(), bounds.Bottom()};
  for (plUInt32 a = 0; a < 2; ++a)
  {
    if (plMath::Abs(fDirs[a]) < 1e-8f)
    {
      if (fStart[a] < fMin[a] || fStart[a] > fMax[a])
        return false;
      continue;
    }

    float t0 = (fMin[a] - fStart[a]) / fDirs[a];
    float t1 = (fMax[a] - fStart[a]) / fDirs[a];
    if (t0 > t1)
      plMath::Swap(t0, t1);
    fNear = plMath::Max(fNear, t0);
    fFar = plMath::Min(fFar, t1);
  }

  if (fNear > fFar)
    return false;

  // march until the ray is below the ground, with steps that shrink as it gets close, then bisect
  const float fMinStep = fMinSpacing * 0.5f;
  float t = fNear;
  float fPrevT = t;
  bool bPrevAbove = false;
  bool bHavePrev = false;

  while (t <= fFar)
  {
    const plVec3 p = vStart + vDir * t;
    float fHeight = 0.0f;
    const bool bGround = SampleHeight(p.GetAsVec2(), fHeight);

    if (bGround)
    {
      const bool bAbove = p.z > fHeight;
      if (!bAbove && bHavePrev && bPrevAbove)
      {
        float a = fPrevT;
        float b = t;
        for (plUInt32 k = 0; k < 16; ++k)
        {
          const float m = (a + b) * 0.5f;
          const plVec3 pm = vStart + vDir * m;
          float hm = 0.0f;
          if (SampleHeight(pm.GetAsVec2(), hm) && pm.z <= hm)
            b = m;
          else
            a = m;
        }

        out_vPosition = vStart + vDir * b;
        float fHit = out_vPosition.z;
        SampleHeight(out_vPosition.GetAsVec2(), fHit, out_pTile);
        out_vPosition.z = fHit;
        out_vNormal = SampleNormal(out_vPosition.GetAsVec2());
        return true;
      }

      bPrevAbove = bAbove;
      bHavePrev = true;
      fPrevT = t;
      t += plMath::Clamp((p.z - fHeight) * 0.3f, fMinStep, 64.0f);
    }
    else
    {
      // off the tiles or over a hole: the ray passes
      bHavePrev = false;
      fPrevT = t;
      t += fMinStep;
    }
  }

  return false;
}
