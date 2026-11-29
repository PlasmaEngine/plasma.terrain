#pragma once

#include <Foundation/Reflection/Reflection.h>
#include <Foundation/Types/Delegate.h>
#include <Foundation/Types/Enum.h>
#include <TerrainPlugin/Editing/TerrainErosion.h>
#include <TerrainPlugin/Editing/TerrainPattern.h>
#include <TerrainPlugin/Editing/TerrainTileData.h>

/// \brief What a terrain tool dab does to the vertices under it.
struct PL_TERRAINPLUGIN_DLL plTerrainBrushOp
{
  using StorageType = plUInt8;
  enum Enum : plUInt8
  {
    Raise,    ///< Adds Amount x strength x weight metres.
    Lower,    ///< Subtracts Amount x strength x weight metres.
    Smooth,   ///< Moves each height toward the 3x3 average of the heights before the dab.
    Flatten,  ///< Moves each height toward TargetHeight.
    Noise,    ///< Adds world-space fbm noise of NoiseScale metres, Amount metres high.
    Paint,    ///< Adds weight to Layer, keeping the three strongest layers of each vertex.
    Erase,    ///< Paints BaseLayer, taking the other layers back out.
    Hole,     ///< Makes the vertices a hole where the weight is at least one half.
    FillHole, ///< Closes holes where the weight is above zero.
    Pattern,  ///< Raises the ground toward its height at the stroke's start plus Pattern x Amount (Invert: cuts it in).
    Erode,    ///< Thermal and/or hydraulic erosion under the brush (plTerrainTileSet::ApplyStamp; across tiles).

    Default = Raise
  };
};
PL_DECLARE_REFLECTABLE_TYPE(PL_TERRAINPLUGIN_DLL, plTerrainBrushOp);

/// \brief One dab of a terrain tool, in the world-space ground plane (XY, Z up).
struct PL_TERRAINPLUGIN_DLL plTerrainBrushStamp
{
  plEnum<plTerrainBrushOp> m_Op;
  plVec2 m_vCenter = plVec2::MakeZero(); ///< World XY.
  float m_fRadius = 5.0f;                ///< Metres; nothing changes beyond it.
  float m_fSoftness = 0.5f;              ///< 0 = full weight up to the radius, 1 = weight falls off from the centre.
  float m_fStrength = 0.5f;              ///< 0 to 1.
  float m_fAmount = 1.0f;                ///< Metres at full strength and weight (Raise, Lower, Noise).
  float m_fTargetHeight = 0.0f;          ///< Flatten, in the patch's height space.
  float m_fNoiseScale = 8.0f;            ///< Noise feature size in metres.
  plUInt8 m_uiLayer = 0;                 ///< Paint.
  plUInt8 m_uiBaseLayer = 0;             ///< Erase, FillHole.
  plUInt32 m_uiLockedLayers = 0;         ///< Paint and Erase: bit N set keeps the weight of layer N (0 to 31) as it is.

  /// Pattern: the mask it raises the ground by. Paint and Erase: when set, the weight is multiplied by it. Not owned.
  const plTerrainPattern* m_pPattern = nullptr;
  plTerrainPatternMapping m_PatternMapping;
  bool m_bInvert = false;                ///< Pattern: lowers the ground by the pattern instead.

  plTerrainErosionSettings m_Erosion;    ///< Erode.
  plUInt8 m_uiDepositLayer = 255;        ///< Erode: painted where sediment settles; 255 for none.
};

/// \brief The weight of a dab at a distance from its centre: 1 inside the hard core, 0 at the radius, smoothstep between.
///
/// The same curve as the terrain brush components (smoothstep of the normalised distance into the falloff ring).
PL_TERRAINPLUGIN_DLL float plTerrainBrushWeight(float fDistance, float fRadius, float fSoftness);

/// \brief The package's terrain noise (TerrainNoise.h FBM2D) on the CPU, in [-1, 1].
PL_TERRAINPLUGIN_DLL float plTerrainNoise2D(plVec2 vPosition);

/// \brief Reads the height of a vertex outside a tile (vertex coordinates of that tile), so Smooth does not stop at a
/// tile edge. Returns false where there is no terrain; the tile's edge height is used then.
using plTerrainHeightLookup = plDelegate<bool(plInt32 iX, plInt32 iY, float& out_fHeight)>;

/// \brief The vertex rectangle a dab changed, inclusive. Empty when nothing changed.
struct PL_TERRAINPLUGIN_DLL plTerrainDirtyRect
{
  plUInt32 m_uiMinX = 0xFFFFFFFFu;
  plUInt32 m_uiMinY = 0xFFFFFFFFu;
  plUInt32 m_uiMaxX = 0;
  plUInt32 m_uiMaxY = 0;

  bool IsEmpty() const { return m_uiMinX > m_uiMaxX || m_uiMinY > m_uiMaxY; }
  void Add(plUInt32 uiX, plUInt32 uiY);
  void Add(const plTerrainDirtyRect& other);
};

/// \brief Applies a dab to one tile.
///
/// The tile's vertex (x, y) lies at \a vTileOrigin + (x, y) * \a fGridSpacing in world XY; the tile is axis aligned. A
/// dab over several tiles is applied to each of them; tiles of one terrain share their edge vertices, and since every
/// operation depends only on the world position (and, for Smooth, on \a smoothLookup across the edge), both copies of
/// an edge vertex get the same value. Returns the vertices that changed.
///
/// \a pStrokeBase is the tile as it was when the stroke started (same size), which Pattern raises toward; without it
/// Pattern raises from the heights as they are.
PL_TERRAINPLUGIN_DLL plTerrainDirtyRect plTerrainApplyStamp(plTerrainTileData& ref_tile, plVec2 vTileOrigin, float fGridSpacing, const plTerrainBrushStamp& stamp, const plTerrainHeightLookup& smoothLookup = {}, const plTerrainTileData* pStrokeBase = nullptr);

/// \brief Adds \a fAmount (0 to 1) of \a uiLayer to packed layers, keeping the three strongest and the total at full
/// weight. Holes are left alone.
///
/// Locked layers (bit N of \a uiLockedLayers for layer N, 0 to 31) keep their weight and their slot: the layer gains
/// only from the unlocked ones, and a vertex whose slots all hold locked layers is left as it is.
PL_TERRAINPLUGIN_DLL plUInt64 plTerrainAddLayer(plUInt64 uiPacked, plUInt8 uiLayer, float fAmount, plUInt32 uiLockedLayers = 0);

/// \brief Makes packed layers a hole: index 255 in slot 0 and the two strongest layers moved behind it, so FillHole can
/// bring them back.
PL_TERRAINPLUGIN_DLL plUInt64 plTerrainMakeHole(plUInt64 uiPacked);

/// \brief Gives layer uiFrom's weight to layer uiTo (deleting a layer: its ground shows uiTo). The total stays the same;
/// holes are left alone.
PL_TERRAINPLUGIN_DLL plUInt64 plTerrainReplaceLayer(plUInt64 uiPacked, plUInt8 uiFrom, plUInt8 uiTo);

/// \brief Closes a hole made by plTerrainMakeHole(), restoring the layers it kept (or \a uiBaseLayer if there were none).
PL_TERRAINPLUGIN_DLL plUInt64 plTerrainFillHole(plUInt64 uiPacked, plUInt8 uiBaseLayer);

/// \brief Adds the weight of every layer of the tile's vertices to \a inout_coverage (256 entries, one per layer index;
/// a vertex at full weight adds 1). Holes count under index 255. Tiles without layers add everything to \a uiDefaultLayer.
PL_TERRAINPLUGIN_DLL void plTerrainAddLayerCoverage(const plTerrainTileData& tile, plUInt8 uiDefaultLayer, plArrayPtr<double> inout_coverage);
