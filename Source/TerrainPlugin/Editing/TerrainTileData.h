#pragma once

#include <Foundation/Containers/DynamicArray.h>
#include <Foundation/Math/Rect.h>
#include <Foundation/Math/Vec2.h>
#include <TerrainPlugin/TerrainPluginDLL.h>

class plImage;
class plImageView;
struct plColor;

/// \brief The source of one heightfield patch as the terrain tools edit it: a height and three painted layers per vertex.
///
/// The grid has (CellsPerSide + 1)^2 vertices, row by row (Y), then by column (X). Heights are metres in the patch's own
/// space (the height image sample times the height scale). Layers are packed as in the bake's source mask: bits [7:0],
/// [15:8], [23:16] are the layer indices of the three slots and bits [31:24], [39:32], [47:40] their weights. Layer index
/// 255 in slot 0 makes the vertex a hole. A tile without layers (HasLayers() false) leaves the mask to the bake's default
/// material.
///
/// The tile is what plTerrainSystem bakes a patch from: read from the patch's images, or set directly by an editor
/// (plTerrainSystem::SetSourceOverride()) so edits show without writing the images first.
class PL_TERRAINPLUGIN_DLL plTerrainTileData
{
public:
  /// Layer index in slot 0 that marks a vertex as a hole: the render shader drops its triangles, the collider its quads.
  static constexpr plUInt8 s_uiHoleLayer = 0xFF;

  plTerrainTileData() = default;

  /// Sizes the tile for the patch resolution and fills it flat at height 0, without layers.
  void Reset(plUInt32 uiCellsPerSide);

  plUInt32 GetCellsPerSide() const { return m_uiCellsPerSide; }
  plUInt32 GetVerticesPerSide() const { return m_uiCellsPerSide + 1; }
  bool IsEmpty() const { return m_Heights.IsEmpty(); }

  plUInt32 GetIndex(plUInt32 uiX, plUInt32 uiY) const { return uiY * GetVerticesPerSide() + uiX; }

  float GetHeight(plUInt32 uiX, plUInt32 uiY) const { return m_Heights[GetIndex(uiX, uiY)]; }
  void SetHeight(plUInt32 uiX, plUInt32 uiY, float fHeight) { m_Heights[GetIndex(uiX, uiY)] = fHeight; }

  plArrayPtr<float> GetHeights() { return m_Heights; }
  plArrayPtr<const float> GetHeights() const { return m_Heights; }

  /// Whether the tile carries painted layers. Without them, the bake fills the default material.
  bool HasLayers() const { return !m_Layers.IsEmpty(); }

  /// Adds layers to a tile without them: every vertex fully in \a uiLayer.
  void EnsureLayers(plUInt8 uiLayer = 0);
  void ClearLayers() { m_Layers.Clear(); }

  plUInt64 GetLayers(plUInt32 uiX, plUInt32 uiY) const { return m_Layers[GetIndex(uiX, uiY)]; }
  void SetLayers(plUInt32 uiX, plUInt32 uiY, plUInt64 uiPacked) { m_Layers[GetIndex(uiX, uiY)] = uiPacked; }

  plArrayPtr<plUInt64> GetLayers() { return m_Layers; }
  plArrayPtr<const plUInt64> GetLayers() const { return m_Layers; }

  bool IsHole(plUInt32 uiX, plUInt32 uiY) const { return HasLayers() && IsHole(GetLayers(uiX, uiY)); }

  /// A hash over the size, heights and layers; equal tiles hash equal.
  plUInt64 ComputeHash() const;

  /// \name Packed layers
  ///@{

  static plUInt64 PackLayers(const plUInt8* pIndices, const plUInt8* pWeights);
  static void UnpackLayers(plUInt64 uiPacked, plUInt8* out_pIndices, plUInt8* out_pWeights);
  static bool IsHole(plUInt64 uiPacked) { return (uiPacked & 0xFFu) == s_uiHoleLayer; }

  /// A layer map texel holds the three slots in R, G and B, each as 16 bits (index << 8 | weight) over [0, 1].
  static plUInt64 DecodeLayerTexel(const plColor& texel);
  static plColor EncodeLayerTexel(plUInt64 uiPacked);

  ///@}
  /// \name Images
  ///@{

  /// Fills the heights from a height image: each vertex samples the image bilinearly over the rectangle \a vOffset,
  /// \a vSize (in UV) and multiplies by \a fHeightScale. The image is read as plColor, as plImageDataResource holds it.
  void ReadHeights(const plImageView& image, plVec2 vOffset, plVec2 vSize, float fHeightScale);

  /// Fills the layers from a layer map over the same rectangle, taking the nearest texel (indices do not interpolate).
  void ReadLayers(const plImageView& image, plVec2 vOffset, plVec2 vSize);

  /// Writes the heights into a single-channel float image of one texel per vertex, divided by \a fHeightScale, so that
  /// a heightfield with HeightScale \a fHeightScale samples them back exactly when its image rectangle is texel-centred
  /// (see GetTexelCenteredRect()). Save it as DDS, which keeps 32-bit floats and which image data assets take as is; the
  /// EXR writer stores half floats.
  void WriteHeights(plImage& out_image, float fHeightScale) const;

  /// Writes the layers into an RGBA float image of one texel per vertex, in the layer map encoding. Save it as DDS: the
  /// 16-bit layer values only survive in 32-bit floats.
  void WriteLayers(plImage& out_image) const;

  /// The image rectangle (offset, size in UV) that puts vertex i on the centre of texel i, for an image of one texel per
  /// vertex. This is the rectangle WriteHeights() and WriteLayers() images are read with.
  static void GetTexelCenteredRect(plUInt32 uiCellsPerSide, plVec2& out_vOffset, plVec2& out_vSize);

  /// Reads an image as plImageDataResource holds it (RGBA float), for ReadHeights() and ReadLayers(): a transformed
  /// image data asset (.plBinImageData) or a plain image file.
  static plResult LoadImageFile(plStringView sFile, plImage& out_image);

  ///@}

private:
  plUInt32 m_uiCellsPerSide = 0;
  plDynamicArray<float> m_Heights;
  plDynamicArray<plUInt64> m_Layers;
};

/// \brief The patches around a patch, for baking its border without seams.
///
/// The bake reads 4 vertices beyond each edge of a patch for its normals. When a patch of the same size, resolution and
/// orientation lies next to it, those vertices are read from that patch, so the normals match across the edge; else the
/// edge vertex is repeated. Index [1][1] is the patch itself; [y][x] with x, y in 0..2 are the neighbours at offset
/// (x - 1, y - 1) patch sizes.
struct PL_TERRAINPLUGIN_DLL plTerrainTileNeighbours
{
  const plTerrainTileData* m_pTiles[3][3] = {};

  /// Added to a neighbour's heights to bring them into this patch's height space (their origins can differ in Z).
  float m_fHeightOffset[3][3] = {};
};

/// \brief Builds the grid the bake reads: the patch's vertices plus 4 rings around them, (CellsPerSide + 9)^2 entries.
///
/// The rings come from the neighbours where there are any and repeat the edge vertex elsewhere. \a out_mask is only
/// written when the patch has layers; a neighbour without layers repeats this patch's edge there.
PL_TERRAINPLUGIN_DLL void plTerrainBuildStoredSource(const plTerrainTileNeighbours& neighbours, plArrayPtr<float> out_heights, plArrayPtr<plUInt64> out_mask);
