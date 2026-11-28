#include <TerrainPlugin/TerrainPluginPCH.h>

#include <Foundation/IO/OSFile.h>
#include <TerrainPlugin/Editing/TerrainHeightmap.h>
#include <Texture/Image/Image.h>
#include <Texture/Image/ImageConversion.h>

void plTerrainHeightmap::Reset(plUInt32 uiWidth, plUInt32 uiHeight, float fValue)
{
  m_uiWidth = uiWidth;
  m_uiHeight = uiHeight;
  m_Samples.Clear();
  m_Samples.SetCount(uiWidth * uiHeight, fValue);
}

void plTerrainHeightmap::FromImage(const plImageView& image)
{
  plImage converted;
  plImageView view = image;

  if (image.GetImageFormat() != plImageFormat::R32G32B32A32_FLOAT)
  {
    if (plImageConversion::Convert(image, converted, plImageFormat::R32G32B32A32_FLOAT).Failed())
    {
      Reset(0, 0);
      return;
    }
    view = converted;
  }

  Reset(view.GetWidth(), view.GetHeight());
  for (plUInt32 y = 0; y < m_uiHeight; ++y)
  {
    for (plUInt32 x = 0; x < m_uiWidth; ++x)
      Set(x, y, view.GetPixelPointer<plColor>(0, 0, 0, x, y)->r);
  }
}

plResult plTerrainHeightmap::LoadImage(plStringView sFile)
{
  plImage image;
  PL_SUCCEED_OR_RETURN(image.LoadFrom(sFile));
  FromImage(image);
  return IsEmpty() ? PL_FAILURE : PL_SUCCESS;
}

plResult plTerrainHeightmap::LoadRaw16(plStringView sFile, plUInt32 uiWidth)
{
  plOSFile file;
  PL_SUCCEED_OR_RETURN(file.Open(sFile, plFileOpenMode::Read));

  const plUInt64 uiBytes = file.GetFileSize();
  const plUInt64 uiCount = uiBytes / 2;
  if (uiCount == 0)
    return PL_FAILURE;

  if (uiWidth == 0)
  {
    uiWidth = static_cast<plUInt32>(plMath::Sqrt(static_cast<double>(uiCount)) + 0.5);
    if (plUInt64(uiWidth) * uiWidth != uiCount)
      return PL_FAILURE;
  }

  if (uiCount % uiWidth != 0)
    return PL_FAILURE;

  plDynamicArray<plUInt16> raw;
  raw.SetCountUninitialized(static_cast<plUInt32>(uiCount));
  if (file.Read(raw.GetData(), uiCount * 2) != uiCount * 2)
    return PL_FAILURE;

  Reset(uiWidth, static_cast<plUInt32>(uiCount / uiWidth));
  for (plUInt32 i = 0; i < raw.GetCount(); ++i)
    m_Samples[i] = raw[i] / 65535.0f;

  return PL_SUCCESS;
}

plResult plTerrainHeightmap::SaveRaw16(plStringView sFile, float fMin, float fMax) const
{
  const float fRange = plMath::Max(fMax - fMin, 1e-6f);

  plDynamicArray<plUInt16> raw;
  raw.SetCountUninitialized(m_Samples.GetCount());
  for (plUInt32 i = 0; i < raw.GetCount(); ++i)
    raw[i] = static_cast<plUInt16>(plMath::Clamp((m_Samples[i] - fMin) / fRange, 0.0f, 1.0f) * 65535.0f + 0.5f);

  plOSFile file;
  PL_SUCCEED_OR_RETURN(file.Open(sFile, plFileOpenMode::Write));
  return file.Write(raw.GetData(), raw.GetCount() * sizeof(plUInt16));
}

void plTerrainHeightmap::Remap(float fMin, float fMax)
{
  for (float& f : m_Samples)
    f = fMin + f * (fMax - fMin);
}

void plTerrainHeightmap::GetRange(float& out_fMin, float& out_fMax) const
{
  out_fMin = plMath::MaxValue<float>();
  out_fMax = -plMath::MaxValue<float>();
  for (float f : m_Samples)
  {
    out_fMin = plMath::Min(out_fMin, f);
    out_fMax = plMath::Max(out_fMax, f);
  }

  if (m_Samples.IsEmpty())
    out_fMin = out_fMax = 0.0f;
}

float plTerrainHeightmap::SampleBilinear(float fX, float fY) const
{
  fX = plMath::Clamp(fX, 0.0f, static_cast<float>(m_uiWidth - 1));
  fY = plMath::Clamp(fY, 0.0f, static_cast<float>(m_uiHeight - 1));

  const plUInt32 x0 = static_cast<plUInt32>(fX);
  const plUInt32 y0 = static_cast<plUInt32>(fY);
  const plUInt32 x1 = plMath::Min(x0 + 1, m_uiWidth - 1);
  const plUInt32 y1 = plMath::Min(y0 + 1, m_uiHeight - 1);
  const float tx = fX - x0;
  const float ty = fY - y0;

  return plMath::Lerp(plMath::Lerp(Get(x0, y0), Get(x1, y0), tx), plMath::Lerp(Get(x0, y1), Get(x1, y1), tx), ty);
}

void plTerrainHeightmap::Resample(plUInt32 uiWidth, plUInt32 uiHeight, plTerrainHeightmap& out_result) const
{
  out_result.Reset(uiWidth, uiHeight);
  if (IsEmpty() || uiWidth == 0 || uiHeight == 0)
    return;

  const float fSX = uiWidth > 1 ? static_cast<float>(m_uiWidth - 1) / (uiWidth - 1) : 0.0f;
  const float fSY = uiHeight > 1 ? static_cast<float>(m_uiHeight - 1) / (uiHeight - 1) : 0.0f;

  // shrinking by more than 2x averages the source under each sample (a box of the step), so detail does not alias
  const plInt32 iBoxX = fSX > 2.0f ? static_cast<plInt32>(fSX * 0.5f) : 0;
  const plInt32 iBoxY = fSY > 2.0f ? static_cast<plInt32>(fSY * 0.5f) : 0;

  for (plUInt32 y = 0; y < uiHeight; ++y)
  {
    for (plUInt32 x = 0; x < uiWidth; ++x)
    {
      const float fX = x * fSX;
      const float fY = y * fSY;

      if (iBoxX == 0 && iBoxY == 0)
      {
        out_result.Set(x, y, SampleBilinear(fX, fY));
        continue;
      }

      float fSum = 0.0f;
      plUInt32 uiCount = 0;
      for (plInt32 dy = -iBoxY; dy <= iBoxY; ++dy)
      {
        for (plInt32 dx = -iBoxX; dx <= iBoxX; ++dx)
        {
          fSum += SampleBilinear(fX + dx, fY + dy);
          ++uiCount;
        }
      }
      out_result.Set(x, y, fSum / uiCount);
    }
  }

  // the four corners keep their exact source values
  out_result.Set(0, 0, Get(0, 0));
  out_result.Set(uiWidth - 1, 0, Get(m_uiWidth - 1, 0));
  out_result.Set(0, uiHeight - 1, Get(0, m_uiHeight - 1));
  out_result.Set(uiWidth - 1, uiHeight - 1, Get(m_uiWidth - 1, m_uiHeight - 1));
}

plResult plTerrainHeightmap::Split(plUInt32 uiCellsPerTile, plUInt32 uiTilesX, plUInt32 uiTilesY, plDynamicArray<plTerrainTileData>& out_tiles) const
{
  out_tiles.Clear();

  if (uiCellsPerTile == 0 || uiTilesX == 0 || uiTilesY == 0 || m_uiWidth != uiTilesX * uiCellsPerTile + 1 || m_uiHeight != uiTilesY * uiCellsPerTile + 1)
    return PL_FAILURE;

  out_tiles.SetCount(uiTilesX * uiTilesY);
  for (plUInt32 ty = 0; ty < uiTilesY; ++ty)
  {
    for (plUInt32 tx = 0; tx < uiTilesX; ++tx)
    {
      plTerrainTileData& tile = out_tiles[ty * uiTilesX + tx];
      tile.Reset(uiCellsPerTile);

      for (plUInt32 y = 0; y <= uiCellsPerTile; ++y)
        for (plUInt32 x = 0; x <= uiCellsPerTile; ++x)
          tile.SetHeight(x, y, Get(tx * uiCellsPerTile + x, ty * uiCellsPerTile + y));
    }
  }

  return PL_SUCCESS;
}

plResult plTerrainHeightmap::Stitch(plArrayPtr<const plTerrainTileData* const> tiles, plUInt32 uiTilesX, plUInt32 uiTilesY)
{
  if (tiles.GetCount() != uiTilesX * uiTilesY || tiles.IsEmpty() || tiles[0] == nullptr)
    return PL_FAILURE;

  const plUInt32 uiCells = tiles[0]->GetCellsPerSide();
  for (const plTerrainTileData* pTile : tiles)
  {
    if (pTile == nullptr || pTile->GetCellsPerSide() != uiCells)
      return PL_FAILURE;
  }

  Reset(uiTilesX * uiCells + 1, uiTilesY * uiCells + 1);
  for (plUInt32 ty = 0; ty < uiTilesY; ++ty)
  {
    for (plUInt32 tx = 0; tx < uiTilesX; ++tx)
    {
      const plTerrainTileData& tile = *tiles[ty * uiTilesX + tx];
      for (plUInt32 y = 0; y <= uiCells; ++y)
        for (plUInt32 x = 0; x <= uiCells; ++x)
          Set(tx * uiCells + x, ty * uiCells + y, tile.GetHeight(x, y));
    }
  }

  return PL_SUCCESS;
}
