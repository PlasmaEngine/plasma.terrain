#pragma once

#include <Foundation/Math/Vec3.h>
#include <TerrainPlugin/Editing/TerrainBrushKernels.h>

/// \brief The tiles a terrain tool edits, placed in the world: brushes, raycasts and height samples in world space over
/// all of them at once.
///
/// Every tile is axis aligned, with Z up: its vertex (x, y) lies at origin + (x * spacing, y * spacing, height). Tiles of
/// one terrain sit edge to edge and share their edge vertices; a brush writes the same value into every copy.
///
/// The set does not own the tiles; it keeps pointers to them.
class PL_TERRAINPLUGIN_DLL plTerrainTileSet
{
public:
  struct Tile
  {
    plTerrainTileData* m_pData = nullptr;
    plVec3 m_vOrigin = plVec3::MakeZero(); ///< world position of vertex (0, 0) at height 0
    float m_fGridSpacing = 1.0f;
    bool m_bEditable = true;               ///< false: read (raycasts, Smooth across its edge) but never changed
    const plTerrainTileData* m_pStrokeBase = nullptr; ///< the tile when the current stroke reached it (Pattern), or null
  };

  void Clear() { m_Tiles.Clear(); }
  plUInt32 AddTile(const Tile& tile);
  plUInt32 GetCount() const { return m_Tiles.GetCount(); }
  const Tile& GetTile(plUInt32 uiIndex) const { return m_Tiles[uiIndex]; }
  Tile& ModifyTile(plUInt32 uiIndex) { return m_Tiles[uiIndex]; }

  /// The tile's area in world XY, from vertex 0 to the last vertex.
  plRectFloat GetTileArea(plUInt32 uiIndex) const;

  /// Applies a dab to every editable tile under it. The stamp is in world space: its centre is world XY and Flatten's
  /// target is a world Z. \a out_dirty gets one rectangle per tile (empty for tiles it did not change). Returns whether
  /// anything changed.
  bool ApplyStamp(const plTerrainBrushStamp& stamp, plDynamicArray<plTerrainDirtyRect>& out_dirty);

  /// The vertices within a circle as one region on the grid of the first tile there, across tile edges, with world
  /// heights. Each vertex's weight is the brush weight times \a fStrength where every tile holding it is editable, and 0
  /// where one is not or no tile holds it. False when no tile is under the circle.
  bool GatherRegion(plVec2 vCenter, float fRadius, float fSoftness, float fStrength, plTerrainHeightRegion& out_region) const;

  /// Writes a region's changed heights back into every editable tile that holds each vertex, so shared edges stay equal.
  /// With uiDepositLayer < 255, where a height rose that layer is painted by how much (a quarter metre paints it fully),
  /// keeping uiLockedLayers. out_dirty gets one rectangle per tile.
  void ScatterRegion(const plTerrainHeightRegion& before, const plTerrainHeightRegion& after, plUInt8 uiDepositLayer, plUInt8 uiBaseLayer, plUInt32 uiLockedLayers, plDynamicArray<plTerrainDirtyRect>& out_dirty);

  /// The terrain height (world Z) at a world XY, bilinear between the vertices; false off the tiles and over holes.
  bool SampleHeight(plVec2 vPosition, float& out_fHeight, plUInt32* out_pTile = nullptr) const;

  /// The surface normal at a world XY, from the heights around it.
  plVec3 SampleNormal(plVec2 vPosition) const;

  /// The first point where the ray meets the terrain, within \a fMaxDistance. Holes let the ray through.
  bool Raycast(const plVec3& vStart, const plVec3& vDirection, float fMaxDistance, plVec3& out_vPosition, plVec3& out_vNormal, plUInt32* out_pTile = nullptr) const;

  /// The tiles whose area a circle in world XY overlaps.
  void FindTiles(plVec2 vCenter, float fRadius, plDynamicArray<plUInt32>& out_tiles) const;

private:
  plDynamicArray<Tile> m_Tiles;
};
