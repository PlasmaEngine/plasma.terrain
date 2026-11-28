#include <TerrainTest/TerrainTestPCH.h>

#include <Foundation/IO/MemoryStream.h>
#include <Foundation/IO/OSFile.h>
#include <TerrainPlugin/Editing/TerrainHeightmap.h>
#include <TerrainPlugin/Editing/TerrainTileEdit.h>
#include <TerrainPlugin/Editing/TerrainTileSet.h>

PL_CREATE_SIMPLE_TEST_GROUP(TerrainEdit);

namespace
{
  constexpr plUInt32 s_uiCells = 64;

  void FillSlope(plTerrainTileData& ref_tile, plVec2 vOrigin, float fSpacing)
  {
    for (plUInt32 y = 0; y <= ref_tile.GetCellsPerSide(); ++y)
    {
      for (plUInt32 x = 0; x <= ref_tile.GetCellsPerSide(); ++x)
      {
        const plVec2 p = vOrigin + plVec2(static_cast<float>(x), static_cast<float>(y)) * fSpacing;
        ref_tile.SetHeight(x, y, 0.05f * p.x + 0.02f * p.y + plMath::Sin(plAngle::MakeFromRadian(p.x * 0.3f)) * 0.5f);
      }
    }
  }

  /// 2x2 tiles of s_uiCells cells, 1 m apart, the first at the origin.
  struct Grid
  {
    plTerrainTileData m_Tiles[4];
    plTerrainTileSet m_Set;

    Grid(float fSpacing = 1.0f, float fZOffsetRight = 0.0f)
    {
      for (plUInt32 i = 0; i < 4; ++i)
      {
        const plUInt32 tx = i % 2;
        const plUInt32 ty = i / 2;
        const plVec3 vOrigin(tx * s_uiCells * fSpacing, ty * s_uiCells * fSpacing, tx == 1 ? fZOffsetRight : 0.0f);

        m_Tiles[i].Reset(s_uiCells);
        FillSlope(m_Tiles[i], vOrigin.GetAsVec2(), fSpacing);

        // heights are in each tile's own space: a raised tile stores them lower by its offset
        for (float& h : m_Tiles[i].GetHeights())
          h -= vOrigin.z;

        plTerrainTileSet::Tile tile;
        tile.m_pData = &m_Tiles[i];
        tile.m_vOrigin = vOrigin;
        tile.m_fGridSpacing = fSpacing;
        m_Set.AddTile(tile);
      }
    }

    /// The largest world-height difference between the copies of the shared edges.
    float MaxSeam(float fZOffsetRight = 0.0f) const
    {
      float fMax = 0.0f;
      for (plUInt32 i = 0; i <= s_uiCells; ++i)
      {
        for (plUInt32 row = 0; row < 2; ++row)
          fMax = plMath::Max(fMax, plMath::Abs(m_Tiles[row * 2].GetHeight(s_uiCells, i) - (m_Tiles[row * 2 + 1].GetHeight(0, i) + fZOffsetRight)));
        for (plUInt32 col = 0; col < 2; ++col)
          fMax = plMath::Max(fMax, plMath::Abs(m_Tiles[col].GetHeight(i, s_uiCells) - m_Tiles[2 + col].GetHeight(i, 0)));
      }
      return fMax;
    }
  };
} // namespace

PL_CREATE_SIMPLE_TEST(TerrainEdit, RegionUndoRedo)
{
  plTerrainTileData tile;
  tile.Reset(s_uiCells);
  FillSlope(tile, plVec2::MakeZero(), 1.0f);
  const plTerrainTileData original = tile;

  // a paint stroke on a tile without layers: before has none, after has them
  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Raise;
  stamp.m_vCenter = plVec2(20.0f, 24.0f);
  stamp.m_fRadius = 6.0f;
  stamp.m_fStrength = 1.0f;

  plTerrainDirtyRect rect = plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);
  PL_TEST_BOOL(!rect.IsEmpty());

  tile = original;
  plTerrainTileRegion before;
  before.Capture(tile, rect, 2);

  tile.EnsureLayers(2);
  plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);
  stamp.m_Op = plTerrainBrushOp::Paint;
  stamp.m_uiLayer = 7;
  rect.Add(plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp));
  before.Capture(original, rect, 2);

  plTerrainTileRegion after;
  after.Capture(tile, rect, 2);
  const plTerrainTileData edited = tile;

  PL_TEST_BOOL(!before.HasLayers());
  PL_TEST_BOOL(after.HasLayers());

  // undo gives the bytes back, layers and all
  PL_TEST_BOOL(before.Apply(tile).Succeeded());
  PL_TEST_INT(tile.ComputeHash(), original.ComputeHash());
  PL_TEST_BOOL(!tile.HasLayers());

  // redo gives the edit back
  PL_TEST_BOOL(after.Apply(tile).Succeeded());
  PL_TEST_INT(tile.ComputeHash(), edited.ComputeHash());

  // a region of another resolution is refused
  plTerrainTileData other;
  other.Reset(32);
  PL_TEST_BOOL(after.Apply(other).Failed());
}

PL_CREATE_SIMPLE_TEST(TerrainEdit, PreviewMessage)
{
  plTerrainTileData tile;
  tile.Reset(s_uiCells);
  FillSlope(tile, plVec2::MakeZero(), 1.0f);
  tile.EnsureLayers(3);

  plTerrainDirtyRect rect;
  rect.Add(5, 6);
  rect.Add(30, 17);

  plTerrainTilePreviewMsg msg;
  msg.m_Component = plUuid::MakeUuid();
  msg.m_Region.Capture(tile, rect, 3);

  plDynamicArray<plUInt8> buffer;
  msg.ToBuffer(buffer);

  plTerrainTilePreviewMsg read;
  PL_TEST_BOOL(read.FromBuffer(buffer).Succeeded());
  PL_TEST_BOOL(read.m_Component == msg.m_Component);
  PL_TEST_BOOL(read.m_Region == msg.m_Region);
  PL_TEST_INT(read.m_Region.GetRect().m_uiMaxX, 30);

  // a full-tile region rebuilds an empty tile (what the engine process gets first)
  plTerrainTilePreviewMsg full;
  full.m_Region.CaptureAll(tile, 3);
  PL_TEST_BOOL(full.m_Region.IsFullTile());
  plTerrainTileData rebuilt;
  PL_TEST_BOOL(full.m_Region.Apply(rebuilt).Succeeded());
  PL_TEST_INT(rebuilt.ComputeHash(), tile.ComputeHash());

  // a truncated message is refused
  buffer.SetCount(buffer.GetCount() / 2);
  PL_TEST_BOOL(read.FromBuffer(buffer).Failed());
}

PL_CREATE_SIMPLE_TEST(TerrainEdit, TileSetSeams)
{
  // every operation, applied over the corner all four tiles share, leaves both copies of every edge equal; the right
  // column sits 3 m higher, so heights are converted between the tiles' spaces
  const float fOffset = 3.0f;
  Grid grid(1.0f, fOffset);
  PL_TEST_FLOAT(grid.MaxSeam(fOffset), 0.0f, 1e-4f);

  const plTerrainBrushOp::Enum ops[] = {plTerrainBrushOp::Raise, plTerrainBrushOp::Smooth, plTerrainBrushOp::Flatten, plTerrainBrushOp::Noise, plTerrainBrushOp::Lower, plTerrainBrushOp::Smooth};

  plDynamicArray<plTerrainDirtyRect> dirty;
  for (plTerrainBrushOp::Enum op : ops)
  {
    for (plUInt32 k = 0; k < 12; ++k)
    {
      plTerrainBrushStamp stamp;
      stamp.m_Op = op;
      stamp.m_vCenter = plVec2(56.0f + k * 1.5f, 60.0f + k);
      stamp.m_fRadius = 9.0f;
      stamp.m_fStrength = 0.8f;
      stamp.m_fAmount = 2.0f;
      stamp.m_fTargetHeight = 6.5f;
      PL_TEST_BOOL(grid.m_Set.ApplyStamp(stamp, dirty));
    }

    PL_TEST_FLOAT(grid.MaxSeam(fOffset), 0.0f, 1e-4f);
  }

  // a dab on the corner the four tiles share changes all of them
  {
    plTerrainBrushStamp stamp;
    stamp.m_Op = plTerrainBrushOp::Raise;
    stamp.m_vCenter = plVec2(64.0f, 64.0f);
    stamp.m_fRadius = 5.0f;
    stamp.m_fStrength = 1.0f;
    PL_TEST_BOOL(grid.m_Set.ApplyStamp(stamp, dirty));
    PL_TEST_FLOAT(grid.MaxSeam(fOffset), 0.0f, 1e-4f);
  }

  PL_TEST_INT(dirty.GetCount(), 4);
  plUInt32 uiTouched = 0;
  for (const plTerrainDirtyRect& rect : dirty)
    uiTouched += rect.IsEmpty() ? 0 : 1;
  PL_TEST_INT(uiTouched, 4);

  // Flatten reached the world target on both sides of the raised edge
  {
    Grid flat(1.0f, fOffset);
    plTerrainBrushStamp stamp;
    stamp.m_Op = plTerrainBrushOp::Flatten;
    stamp.m_vCenter = plVec2(64.0f, 20.0f);
    stamp.m_fRadius = 8.0f;
    stamp.m_fSoftness = 0.0f;
    stamp.m_fStrength = 1.0f;
    stamp.m_fTargetHeight = 4.0f;
    for (plUInt32 k = 0; k < 40; ++k)
      flat.m_Set.ApplyStamp(stamp, dirty);

    float fLeft = 0.0f, fRight = 0.0f;
    PL_TEST_BOOL(flat.m_Set.SampleHeight(plVec2(62.0f, 20.0f), fLeft));
    PL_TEST_BOOL(flat.m_Set.SampleHeight(plVec2(66.0f, 20.0f), fRight));
    PL_TEST_FLOAT(fLeft, 4.0f, 0.01f);
    PL_TEST_FLOAT(fRight, 4.0f, 0.01f);
  }

  // a read-only tile is not changed
  {
    Grid locked;
    locked.m_Set.ModifyTile(1).m_bEditable = false;
    const plUInt64 uiHash = locked.m_Tiles[1].ComputeHash();

    plTerrainBrushStamp stamp;
    stamp.m_Op = plTerrainBrushOp::Raise;
    stamp.m_vCenter = plVec2(64.0f, 20.0f);
    stamp.m_fRadius = 8.0f;
    stamp.m_fStrength = 1.0f;
    PL_TEST_BOOL(locked.m_Set.ApplyStamp(stamp, dirty));
    PL_TEST_INT(locked.m_Tiles[1].ComputeHash(), uiHash);
    PL_TEST_BOOL(dirty[1].IsEmpty());
    PL_TEST_BOOL(!dirty[0].IsEmpty());
  }
}

PL_CREATE_SIMPLE_TEST(TerrainEdit, TileSetRaycast)
{
  Grid grid(0.5f);

  // straight down onto every tile, and at an angle across an edge
  const plVec2 points[] = {plVec2(3.3f, 4.1f), plVec2(40.7f, 9.2f), plVec2(12.0f, 50.5f), plVec2(60.25f, 60.75f), plVec2(32.0f, 32.0f)};
  for (const plVec2& p : points)
  {
    float fHeight = 0.0f;
    PL_TEST_BOOL(grid.m_Set.SampleHeight(p, fHeight));

    plVec3 vHit, vNormal;
    PL_TEST_BOOL(grid.m_Set.Raycast(plVec3(p.x, p.y, 100.0f), plVec3(0, 0, -1), 500.0f, vHit, vNormal));
    PL_TEST_FLOAT(vHit.x, p.x, 1e-3f);
    PL_TEST_FLOAT(vHit.y, p.y, 1e-3f);
    PL_TEST_FLOAT(vHit.z, fHeight, 1e-3f);
    PL_TEST_BOOL(vNormal.z > 0.5f);

    const plVec3 vStart(p.x - 40.0f, p.y - 30.0f, fHeight + 50.0f);
    const plVec3 vTarget(p.x, p.y, fHeight);
    PL_TEST_BOOL(grid.m_Set.Raycast(vStart, vTarget - vStart, 500.0f, vHit, vNormal));
    PL_TEST_FLOAT((vHit - vTarget).GetLength(), 0.0f, 0.05f);
  }

  // a ray that misses, and one over a hole
  plVec3 vHit, vNormal;
  PL_TEST_BOOL(!grid.m_Set.Raycast(plVec3(-10.0f, -10.0f, 50.0f), plVec3(-1, 0, 0), 500.0f, vHit, vNormal));

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Hole;
  stamp.m_vCenter = plVec2(10.0f, 10.0f);
  stamp.m_fRadius = 3.0f;
  stamp.m_fSoftness = 0.0f;
  grid.m_Tiles[0].EnsureLayers(0);
  plDynamicArray<plTerrainDirtyRect> dirty;
  grid.m_Set.ApplyStamp(stamp, dirty);

  float fHeight = 0.0f;
  PL_TEST_BOOL(!grid.m_Set.SampleHeight(plVec2(10.0f, 10.0f), fHeight));
  PL_TEST_BOOL(!grid.m_Set.Raycast(plVec3(10.0f, 10.0f, 100.0f), plVec3(0, 0, -1), 101.0f, vHit, vNormal));
}

PL_CREATE_SIMPLE_TEST(TerrainEdit, HeightmapSplitStitch)
{
  // 3x2 tiles of 32 cells from one map; the tiles share their edges and stitch back to the same map
  const plUInt32 uiCells = 32;
  plTerrainHeightmap map;
  map.Reset(3 * uiCells + 1, 2 * uiCells + 1);
  for (plUInt32 y = 0; y < map.GetHeight(); ++y)
    for (plUInt32 x = 0; x < map.GetWidth(); ++x)
      map.Set(x, y, x * 0.25f + y * y * 0.01f);

  plDynamicArray<plTerrainTileData> tiles;
  PL_TEST_BOOL(map.Split(uiCells, 3, 2, tiles).Succeeded());
  PL_TEST_INT(tiles.GetCount(), 6);
  PL_TEST_FLOAT(tiles[0].GetHeight(uiCells, 7), tiles[1].GetHeight(0, 7), 0.0f);
  PL_TEST_FLOAT(tiles[1].GetHeight(9, uiCells), tiles[4].GetHeight(9, 0), 0.0f);
  PL_TEST_FLOAT(tiles[5].GetHeight(uiCells, uiCells), map.Get(map.GetWidth() - 1, map.GetHeight() - 1), 0.0f);

  plHybridArray<const plTerrainTileData*, 8> pointers;
  for (const plTerrainTileData& tile : tiles)
    pointers.PushBack(&tile);

  plTerrainHeightmap stitched;
  PL_TEST_BOOL(stitched.Stitch(pointers, 3, 2).Succeeded());
  PL_TEST_INT(stitched.GetWidth(), map.GetWidth());
  PL_TEST_INT(stitched.GetHeight(), map.GetHeight());
  PL_TEST_BOOL(stitched.GetSamples() == map.GetSamples());

  // the wrong size does not split
  PL_TEST_BOOL(map.Split(uiCells, 2, 2, tiles).Failed());
}

PL_CREATE_SIMPLE_TEST(TerrainEdit, HeightmapResampleRaw)
{
  // a smooth 16-bit map resampled up and back down stays within one step of 16 bits
  plTerrainHeightmap map;
  map.Reset(129, 129);
  for (plUInt32 y = 0; y < 129; ++y)
    for (plUInt32 x = 0; x < 129; ++x)
      map.Set(x, y, plMath::Round((0.5f + 0.4f * plMath::Sin(plAngle::MakeFromRadian(x * 0.05f)) * plMath::Cos(plAngle::MakeFromRadian(y * 0.04f))) * 65535.0f) / 65535.0f);

  plTerrainHeightmap up, down;
  map.Resample(257, 257, up);
  up.Resample(129, 129, down);

  float fMaxError = 0.0f;
  for (plUInt32 i = 0; i < map.GetSamples().GetCount(); ++i)
    fMaxError = plMath::Max(fMaxError, plMath::Abs(map.GetSamples()[i] - down.GetSamples()[i]));
  PL_TEST_BOOL(fMaxError <= 1.0f / 65535.0f);

  // the corners stay exact through a large downsample
  plTerrainHeightmap small;
  up.Resample(33, 33, small);
  PL_TEST_FLOAT(small.Get(0, 0), up.Get(0, 0), 0.0f);
  PL_TEST_FLOAT(small.Get(32, 32), up.Get(256, 256), 0.0f);

  // RAW r16 round trip in metres
  map.Remap(-20.0f, 180.0f);
  float fMin = 0.0f, fMax = 0.0f;
  map.GetRange(fMin, fMax);

  plStringBuilder sFile = plTestFramework::GetInstance()->GetAbsOutputPath();
  sFile.AppendPath("TerrainRoundTrip.r16");
  PL_TEST_BOOL(map.SaveRaw16(sFile, fMin, fMax).Succeeded());

  plTerrainHeightmap raw;
  PL_TEST_BOOL(raw.LoadRaw16(sFile).Succeeded());
  PL_TEST_INT(raw.GetWidth(), 129);
  raw.Remap(fMin, fMax);

  float fRawError = 0.0f;
  for (plUInt32 i = 0; i < map.GetSamples().GetCount(); ++i)
    fRawError = plMath::Max(fRawError, plMath::Abs(map.GetSamples()[i] - raw.GetSamples()[i]));
  PL_TEST_BOOL(fRawError <= (fMax - fMin) / 65535.0f);

  plOSFile::DeleteFile(sFile).IgnoreResult();

  // not square without a width
  PL_TEST_BOOL(raw.LoadRaw16("does-not-exist.r16").Failed());
}

PL_CREATE_SIMPLE_TEST(TerrainEdit, LayerCoverage)
{
  plTerrainTileData tile;
  tile.Reset(16);

  plDynamicArray<double> coverage;
  coverage.SetCount(256, 0.0);
  plTerrainAddLayerCoverage(tile, 4, coverage);
  PL_TEST_DOUBLE(coverage[4], 17.0 * 17.0, 0.0);

  coverage.Clear();
  coverage.SetCount(256, 0.0);
  tile.EnsureLayers(1);

  plTerrainBrushStamp stamp;
  stamp.m_Op = plTerrainBrushOp::Paint;
  stamp.m_vCenter = plVec2(8.0f, 8.0f);
  stamp.m_fRadius = 4.0f;
  stamp.m_fStrength = 1.0f;
  stamp.m_uiLayer = 9;
  plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);
  plTerrainAddLayerCoverage(tile, 0, coverage);

  // the weights still add up to one per vertex
  double fTotal = 0.0;
  for (double f : coverage)
    fTotal += f;
  PL_TEST_DOUBLE(fTotal, 17.0 * 17.0, 1e-6);
  PL_TEST_BOOL(coverage[9] > 0.0);
  PL_TEST_BOOL(coverage[1] > coverage[9]);
}
