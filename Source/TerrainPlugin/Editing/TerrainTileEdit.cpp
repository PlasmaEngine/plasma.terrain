#include <TerrainPlugin/TerrainPluginPCH.h>

#include <Foundation/IO/MemoryStream.h>
#include <TerrainPlugin/Editing/TerrainTileEdit.h>

namespace
{
  constexpr plUInt8 s_uiRegionVersion = 1;
  constexpr plUInt32 s_uiMaxCells = 4096;
} // namespace

void plTerrainTileRegion::Capture(const plTerrainTileData& tile, const plTerrainDirtyRect& rect, plUInt8 uiFillLayer)
{
  m_uiCellsPerSide = tile.GetCellsPerSide();
  m_bHasLayers = tile.HasLayers();
  m_uiFillLayer = uiFillLayer;
  m_Heights.Clear();
  m_Layers.Clear();
  m_Rect = plTerrainDirtyRect();

  if (rect.IsEmpty() || tile.IsEmpty())
    return;

  const plUInt32 uiLast = tile.GetCellsPerSide();
  m_Rect.m_uiMinX = plMath::Min(rect.m_uiMinX, uiLast);
  m_Rect.m_uiMinY = plMath::Min(rect.m_uiMinY, uiLast);
  m_Rect.m_uiMaxX = plMath::Min(rect.m_uiMaxX, uiLast);
  m_Rect.m_uiMaxY = plMath::Min(rect.m_uiMaxY, uiLast);

  const plUInt32 uiW = m_Rect.m_uiMaxX - m_Rect.m_uiMinX + 1;
  const plUInt32 uiH = m_Rect.m_uiMaxY - m_Rect.m_uiMinY + 1;
  m_Heights.SetCountUninitialized(uiW * uiH);
  if (m_bHasLayers)
    m_Layers.SetCountUninitialized(uiW * uiH);

  for (plUInt32 y = 0; y < uiH; ++y)
  {
    for (plUInt32 x = 0; x < uiW; ++x)
    {
      m_Heights[y * uiW + x] = tile.GetHeight(m_Rect.m_uiMinX + x, m_Rect.m_uiMinY + y);
      if (m_bHasLayers)
        m_Layers[y * uiW + x] = tile.GetLayers(m_Rect.m_uiMinX + x, m_Rect.m_uiMinY + y);
    }
  }
}

void plTerrainTileRegion::CaptureAll(const plTerrainTileData& tile, plUInt8 uiFillLayer)
{
  plTerrainDirtyRect rect;
  rect.Add(0, 0);
  rect.Add(tile.GetCellsPerSide(), tile.GetCellsPerSide());
  Capture(tile, rect, uiFillLayer);
}

bool plTerrainTileRegion::IsFullTile() const
{
  return !m_Rect.IsEmpty() && m_Rect.m_uiMinX == 0 && m_Rect.m_uiMinY == 0 && m_Rect.m_uiMaxX == m_uiCellsPerSide && m_Rect.m_uiMaxY == m_uiCellsPerSide;
}

plResult plTerrainTileRegion::Apply(plTerrainTileData& ref_tile) const
{
  if (m_uiCellsPerSide == 0)
    return PL_SUCCESS;

  if (ref_tile.IsEmpty() && IsFullTile())
    ref_tile.Reset(m_uiCellsPerSide);

  if (ref_tile.GetCellsPerSide() != m_uiCellsPerSide)
    return PL_FAILURE;

  if (m_bHasLayers)
    ref_tile.EnsureLayers(m_uiFillLayer);
  else if (ref_tile.HasLayers())
    ref_tile.ClearLayers();

  if (m_Rect.IsEmpty())
    return PL_SUCCESS;

  const plUInt32 uiW = m_Rect.m_uiMaxX - m_Rect.m_uiMinX + 1;
  const plUInt32 uiH = m_Rect.m_uiMaxY - m_Rect.m_uiMinY + 1;

  for (plUInt32 y = 0; y < uiH; ++y)
  {
    for (plUInt32 x = 0; x < uiW; ++x)
    {
      ref_tile.SetHeight(m_Rect.m_uiMinX + x, m_Rect.m_uiMinY + y, m_Heights[y * uiW + x]);
      if (m_bHasLayers)
        ref_tile.SetLayers(m_Rect.m_uiMinX + x, m_Rect.m_uiMinY + y, m_Layers[y * uiW + x]);
    }
  }

  return PL_SUCCESS;
}

void plTerrainTileRegion::Write(plStreamWriter& inout_stream) const
{
  inout_stream << s_uiRegionVersion;
  inout_stream << m_uiCellsPerSide;
  inout_stream << m_Rect.m_uiMinX << m_Rect.m_uiMinY << m_Rect.m_uiMaxX << m_Rect.m_uiMaxY;
  inout_stream << m_bHasLayers;
  inout_stream << m_uiFillLayer;
  inout_stream << m_Heights.GetCount();
  inout_stream.WriteBytes(m_Heights.GetData(), m_Heights.GetCount() * sizeof(float)).IgnoreResult();
  inout_stream << m_Layers.GetCount();
  inout_stream.WriteBytes(m_Layers.GetData(), m_Layers.GetCount() * sizeof(plUInt64)).IgnoreResult();
}

plResult plTerrainTileRegion::Read(plStreamReader& inout_stream)
{
  plUInt8 uiVersion = 0;
  inout_stream >> uiVersion;
  if (uiVersion != s_uiRegionVersion)
    return PL_FAILURE;

  inout_stream >> m_uiCellsPerSide;
  inout_stream >> m_Rect.m_uiMinX >> m_Rect.m_uiMinY >> m_Rect.m_uiMaxX >> m_Rect.m_uiMaxY;
  inout_stream >> m_bHasLayers;
  inout_stream >> m_uiFillLayer;

  if (m_uiCellsPerSide > s_uiMaxCells)
    return PL_FAILURE;

  const plUInt64 uiMaxVertices = plUInt64(m_uiCellsPerSide + 1) * (m_uiCellsPerSide + 1);
  const plUInt64 uiExpected = m_Rect.IsEmpty() ? 0 : plUInt64(m_Rect.m_uiMaxX - m_Rect.m_uiMinX + 1) * (m_Rect.m_uiMaxY - m_Rect.m_uiMinY + 1);
  if (!m_Rect.IsEmpty() && (m_Rect.m_uiMaxX > m_uiCellsPerSide || m_Rect.m_uiMaxY > m_uiCellsPerSide))
    return PL_FAILURE;

  plUInt32 uiHeights = 0;
  inout_stream >> uiHeights;
  if (uiHeights != uiExpected || uiHeights > uiMaxVertices)
    return PL_FAILURE;
  m_Heights.SetCountUninitialized(uiHeights);
  if (inout_stream.ReadBytes(m_Heights.GetData(), uiHeights * sizeof(float)) != uiHeights * sizeof(float))
    return PL_FAILURE;

  plUInt32 uiLayers = 0;
  inout_stream >> uiLayers;
  if (uiLayers != (m_bHasLayers ? uiExpected : 0))
    return PL_FAILURE;
  m_Layers.SetCountUninitialized(uiLayers);
  if (inout_stream.ReadBytes(m_Layers.GetData(), uiLayers * sizeof(plUInt64)) != uiLayers * sizeof(plUInt64))
    return PL_FAILURE;

  return PL_SUCCESS;
}

bool plTerrainTileRegion::operator==(const plTerrainTileRegion& other) const
{
  return m_uiCellsPerSide == other.m_uiCellsPerSide && m_Rect.m_uiMinX == other.m_Rect.m_uiMinX && m_Rect.m_uiMinY == other.m_Rect.m_uiMinY && m_Rect.m_uiMaxX == other.m_Rect.m_uiMaxX && m_Rect.m_uiMaxY == other.m_Rect.m_uiMaxY && m_bHasLayers == other.m_bHasLayers && m_uiFillLayer == other.m_uiFillLayer && m_Heights == other.m_Heights && m_Layers == other.m_Layers;
}

void plTerrainTilePreviewMsg::ToBuffer(plDynamicArray<plUInt8>& out_buffer) const
{
  out_buffer.Clear();
  plMemoryStreamContainerWrapperStorage<plDynamicArray<plUInt8>> storage(&out_buffer);
  plMemoryStreamWriter writer(&storage);
  writer << m_Component;
  m_Region.Write(writer);
}

plResult plTerrainTilePreviewMsg::FromBuffer(plArrayPtr<const plUInt8> buffer)
{
  plRawMemoryStreamReader reader(buffer.GetPtr(), buffer.GetCount());
  reader >> m_Component;
  return m_Region.Read(reader);
}
