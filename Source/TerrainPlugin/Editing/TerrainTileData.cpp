#include <TerrainPlugin/TerrainPluginPCH.h>

#include <Foundation/Utilities/AssetFileHeader.h>
#include <Foundation/Algorithm/HashingUtils.h>
#include <Foundation/IO/MemoryStream.h>
#include <Foundation/IO/OSFile.h>
#include <Texture/Image/Formats/ImageFileFormat.h>
#include <TerrainPlugin/Editing/TerrainTileData.h>
#include <Texture/Image/Image.h>
#include <Texture/Image/ImageUtils.h>

void plTerrainTileData::Reset(plUInt32 uiCellsPerSide)
{
  m_uiCellsPerSide = uiCellsPerSide;
  const plUInt32 uiVertices = GetVerticesPerSide() * GetVerticesPerSide();
  m_Heights.Clear();
  m_Heights.SetCount(uiVertices, 0.0f);
  m_Layers.Clear();
}

void plTerrainTileData::EnsureLayers(plUInt8 uiLayer)
{
  if (HasLayers())
    return;

  const plUInt8 indices[3] = {uiLayer, uiLayer, uiLayer};
  const plUInt8 weights[3] = {255, 0, 0};
  m_Layers.SetCount(m_Heights.GetCount(), PackLayers(indices, weights));
}

plUInt64 plTerrainTileData::ComputeHash() const
{
  plUInt64 uiHash = plHashingUtils::xxHash64(&m_uiCellsPerSide, sizeof(m_uiCellsPerSide));
  uiHash = plHashingUtils::xxHash64(m_Heights.GetData(), m_Heights.GetCount() * sizeof(float), uiHash);
  uiHash = plHashingUtils::xxHash64(m_Layers.GetData(), m_Layers.GetCount() * sizeof(plUInt64), uiHash);
  return uiHash;
}

plUInt64 plTerrainTileData::PackLayers(const plUInt8* pIndices, const plUInt8* pWeights)
{
  return plUInt64(pIndices[0]) | (plUInt64(pIndices[1]) << 8) | (plUInt64(pIndices[2]) << 16) | (plUInt64(pWeights[0]) << 24) | (plUInt64(pWeights[1]) << 32) | (plUInt64(pWeights[2]) << 40);
}

void plTerrainTileData::UnpackLayers(plUInt64 uiPacked, plUInt8* out_pIndices, plUInt8* out_pWeights)
{
  for (plUInt32 i = 0; i < 3; ++i)
  {
    out_pIndices[i] = static_cast<plUInt8>((uiPacked >> (8 * i)) & 0xFFu);
    out_pWeights[i] = static_cast<plUInt8>((uiPacked >> (24 + 8 * i)) & 0xFFu);
  }
}

plUInt64 plTerrainTileData::DecodeLayerTexel(const plColor& texel)
{
  const float channels[3] = {texel.r, texel.g, texel.b};
  plUInt8 indices[3], weights[3];

  for (plUInt32 i = 0; i < 3; ++i)
  {
    const plUInt32 uiValue = static_cast<plUInt32>(plMath::Clamp(channels[i], 0.0f, 1.0f) * 65535.0f + 0.5f);
    indices[i] = static_cast<plUInt8>(uiValue >> 8);
    weights[i] = static_cast<plUInt8>(uiValue & 0xFFu);
  }

  return PackLayers(indices, weights);
}

plColor plTerrainTileData::EncodeLayerTexel(plUInt64 uiPacked)
{
  plUInt8 indices[3], weights[3];
  UnpackLayers(uiPacked, indices, weights);

  float channels[3];
  for (plUInt32 i = 0; i < 3; ++i)
    channels[i] = static_cast<float>((plUInt32(indices[i]) << 8) | weights[i]) / 65535.0f;

  return plColor(channels[0], channels[1], channels[2], 1.0f);
}

void plTerrainTileData::ReadHeights(const plImageView& image, plVec2 vOffset, plVec2 vSize, float fHeightScale)
{
  const plColor* pPixels = image.GetPixelPointer<plColor>();
  const plUInt32 uiW = image.GetWidth();
  const plUInt32 uiH = image.GetHeight();
  const plUInt32 V = GetVerticesPerSide();
  const float fInvV = (V > 1) ? 1.0f / static_cast<float>(V - 1) : 0.0f;

  for (plUInt32 y = 0; y < V; ++y)
  {
    for (plUInt32 x = 0; x < V; ++x)
    {
      const float u = vOffset.x + static_cast<float>(x) * fInvV * vSize.x;
      const float v = vOffset.y + static_cast<float>(y) * fInvV * vSize.y;
      m_Heights[GetIndex(x, y)] = plImageUtils::BilinearSample(pPixels, uiW, uiH, plImageAddressMode::Clamp, plVec2(u, v)).r * fHeightScale;
    }
  }
}

void plTerrainTileData::ReadLayers(const plImageView& image, plVec2 vOffset, plVec2 vSize)
{
  const plColor* pPixels = image.GetPixelPointer<plColor>();
  const plInt32 iW = static_cast<plInt32>(image.GetWidth());
  const plInt32 iH = static_cast<plInt32>(image.GetHeight());
  const plUInt32 V = GetVerticesPerSide();
  const float fInvV = (V > 1) ? 1.0f / static_cast<float>(V - 1) : 0.0f;

  m_Layers.SetCount(m_Heights.GetCount());

  for (plUInt32 y = 0; y < V; ++y)
  {
    for (plUInt32 x = 0; x < V; ++x)
    {
      const float u = vOffset.x + static_cast<float>(x) * fInvV * vSize.x;
      const float v = vOffset.y + static_cast<float>(y) * fInvV * vSize.y;

      // Layer indices cannot be interpolated, so the nearest texel is taken.
      const plInt32 tx = plMath::Clamp(static_cast<plInt32>(u * iW), 0, iW - 1);
      const plInt32 ty = plMath::Clamp(static_cast<plInt32>(v * iH), 0, iH - 1);
      m_Layers[GetIndex(x, y)] = DecodeLayerTexel(pPixels[ty * iW + tx]);
    }
  }
}

void plTerrainTileData::WriteHeights(plImage& out_image, float fHeightScale) const
{
  const plUInt32 V = GetVerticesPerSide();

  plImageHeader header;
  header.SetImageFormat(plImageFormat::R32_FLOAT);
  header.SetWidth(V);
  header.SetHeight(V);
  out_image.ResetAndAlloc(header);

  const float fInvScale = (fHeightScale != 0.0f) ? 1.0f / fHeightScale : 0.0f;
  float* pTexels = out_image.GetPixelPointer<float>();

  for (plUInt32 i = 0; i < m_Heights.GetCount(); ++i)
    pTexels[i] = m_Heights[i] * fInvScale;
}

void plTerrainTileData::WriteLayers(plImage& out_image) const
{
  const plUInt32 V = GetVerticesPerSide();

  plImageHeader header;
  header.SetImageFormat(plImageFormat::R32G32B32A32_FLOAT);
  header.SetWidth(V);
  header.SetHeight(V);
  out_image.ResetAndAlloc(header);

  plColor* pTexels = out_image.GetPixelPointer<plColor>();

  for (plUInt32 i = 0; i < m_Heights.GetCount(); ++i)
    pTexels[i] = HasLayers() ? EncodeLayerTexel(m_Layers[i]) : plColor(0.0f, 0.0f, 0.0f, 1.0f);
}

void plTerrainTileData::GetTexelCenteredRect(plUInt32 uiCellsPerSide, plVec2& out_vOffset, plVec2& out_vSize)
{
  const float fTexels = static_cast<float>(uiCellsPerSide + 1);
  out_vOffset = plVec2(0.5f / fTexels);
  out_vSize = plVec2(static_cast<float>(uiCellsPerSide) / fTexels);
}

plResult plTerrainTileData::LoadImageFile(plStringView sFile, plImage& out_image)
{
  out_image.Clear();

  plStringBuilder sPath = sFile;
  if (sPath.HasExtension("plBinImageData"))
  {
    plOSFile file;
    PL_SUCCEED_OR_RETURN(file.Open(sPath, plFileOpenMode::Read));

    plDynamicArray<plUInt8> content;
    content.SetCountUninitialized(static_cast<plUInt32>(file.GetFileSize()));
    if (file.Read(content.GetData(), content.GetCount()) != content.GetCount())
      return PL_FAILURE;

    plRawMemoryStreamReader reader(content.GetData(), content.GetCount());

    plAssetFileHeader header;
    PL_SUCCEED_OR_RETURN(header.Read(reader));

    // the layout plImageDataResource reads: version 1, then 1 for PNG or 2 for DDS
    plUInt8 uiVersion = 0;
    plUInt8 uiFormat = 0;
    reader >> uiVersion;
    reader >> uiFormat;
    if (uiVersion != 1 || (uiFormat != 1 && uiFormat != 2))
      return PL_FAILURE;

    const char* szFormat = uiFormat == 2 ? "dds" : "png";
    plImageFileFormat* pFormat = plImageFileFormat::GetReaderFormat(szFormat);
    if (pFormat == nullptr)
      return PL_FAILURE;

    PL_SUCCEED_OR_RETURN(pFormat->ReadImage(reader, out_image, szFormat));
  }
  else
  {
    PL_SUCCEED_OR_RETURN(out_image.LoadFrom(sPath));
  }

  return out_image.Convert(plImageFormat::R32G32B32A32_FLOAT);
}

void plTerrainBuildStoredSource(const plTerrainTileNeighbours& neighbours, plArrayPtr<float> out_heights, plArrayPtr<plUInt64> out_mask)
{
  const plTerrainTileData& self = *neighbours.m_pTiles[1][1];
  const plInt32 V = static_cast<plInt32>(self.GetVerticesPerSide());
  const plInt32 S = V + 8;
  const plInt32 iLast = V - 1;

  PL_ASSERT_DEV(out_heights.GetCount() == static_cast<plUInt32>(S * S), "Stored height grid has the wrong size");

  const bool bMask = self.HasLayers() && !out_mask.IsEmpty();

  for (plInt32 sy = 0; sy < S; ++sy)
  {
    for (plInt32 sx = 0; sx < S; ++sx)
    {
      // the vertex in the patch's own grid, up to 4 beyond each edge
      const plInt32 x = sx - 4;
      const plInt32 y = sy - 4;
      const plInt32 dx = (x < 0) ? -1 : (x > iLast ? 1 : 0);
      const plInt32 dy = (y < 0) ? -1 : (y > iLast ? 1 : 0);

      // Read from the neighbour that covers the vertex. A missing diagonal falls back to the side neighbours (with
      // the other axis clamped), and a missing side to this patch (clamped), as the bake did before neighbours.
      const plInt32 tries[4][2] = {{dx, dy}, {dx, 0}, {0, dy}, {0, 0}};

      for (const auto& t : tries)
      {
        const plTerrainTileData* pTile = neighbours.m_pTiles[t[1] + 1][t[0] + 1];
        if (pTile == nullptr || pTile->IsEmpty())
          continue;

        // a neighbour's vertex 0 is this patch's last vertex (the shared edge)
        const plInt32 nx = plMath::Clamp(x - t[0] * iLast, 0, iLast);
        const plInt32 ny = plMath::Clamp(y - t[1] * iLast, 0, iLast);

        out_heights[sy * S + sx] = pTile->GetHeight(nx, ny) + neighbours.m_fHeightOffset[t[1] + 1][t[0] + 1];

        if (bMask)
        {
          const plTerrainTileData* pLayers = pTile->HasLayers() ? pTile : &self;
          const plInt32 lx = pTile->HasLayers() ? nx : plMath::Clamp(x, 0, iLast);
          const plInt32 ly = pTile->HasLayers() ? ny : plMath::Clamp(y, 0, iLast);
          out_mask[sy * S + sx] = pLayers->GetLayers(lx, ly);
        }

        break;
      }
    }
  }
}
