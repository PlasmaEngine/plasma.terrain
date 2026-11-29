#pragma once

#include <TerrainPlugin/Editing/TerrainTileData.h>

class plImageView;

/// \brief A heightmap of any size in metres, as the terrain tools import and export it: read from a 16-bit or float
/// image or a RAW r16 file, resampled to a tile grid, split into tiles with shared edges, and stitched back.
///
/// Sample (x, y) is column x of row y; row 0 is the first image row, which is the tiles' vertex row 0 (local Y = 0).
class PL_TERRAINPLUGIN_DLL plTerrainHeightmap
{
public:
  void Reset(plUInt32 uiWidth, plUInt32 uiHeight, float fValue = 0.0f);

  plUInt32 GetWidth() const { return m_uiWidth; }
  plUInt32 GetHeight() const { return m_uiHeight; }
  bool IsEmpty() const { return m_Samples.IsEmpty(); }

  float Get(plUInt32 uiX, plUInt32 uiY) const { return m_Samples[uiY * m_uiWidth + uiX]; }
  void Set(plUInt32 uiX, plUInt32 uiY, float fValue) { m_Samples[uiY * m_uiWidth + uiX] = fValue; }
  plArrayPtr<const float> GetSamples() const { return m_Samples; }

  /// The first channel of an image, in [0, 1] for normalised formats (16-bit PNG, R16) or as stored for float formats.
  void FromImage(const plImageView& image);

  /// Reads a 16-bit or float image file (PNG, TIFF, DDS, EXR, anything plImage reads), first channel.
  plResult LoadImage(plStringView sFile);

  /// Reads a RAW file of little-endian unsigned 16-bit samples, row by row, into [0, 1]. Without \a uiWidth the file
  /// must be square.
  plResult LoadRaw16(plStringView sFile, plUInt32 uiWidth = 0);

  /// Writes the samples as little-endian unsigned 16-bit RAW, mapping [fMin, fMax] to [0, 65535].
  plResult SaveRaw16(plStringView sFile, float fMin, float fMax) const;

  /// Maps the samples from [0, 1] to [fMin, fMax] metres.
  void Remap(float fMin, float fMax);

  void GetRange(float& out_fMin, float& out_fMax) const;

  /// Bilinear between the samples; (0, 0) is the first sample and (width - 1, height - 1) the last.
  float SampleBilinear(float fX, float fY) const;

  /// Resamples corner to corner: the first and last samples stay where they are.
  void Resample(plUInt32 uiWidth, plUInt32 uiHeight, plTerrainHeightmap& out_result) const;

  /// Splits a heightmap of (tilesX * cells + 1) by (tilesY * cells + 1) samples into tiles that share their edge
  /// samples, row by row: tile (tx, ty) is out_tiles[ty * tilesX + tx] and starts at sample (tx * cells, ty * cells).
  plResult Split(plUInt32 uiCellsPerTile, plUInt32 uiTilesX, plUInt32 uiTilesY, plDynamicArray<plTerrainTileData>& out_tiles) const;

  /// The inverse of Split(): one heightmap from tiles of the same resolution.
  plResult Stitch(plArrayPtr<const plTerrainTileData* const> tiles, plUInt32 uiTilesX, plUInt32 uiTilesY);

private:
  plUInt32 m_uiWidth = 0;
  plUInt32 m_uiHeight = 0;
  plDynamicArray<float> m_Samples;
};
