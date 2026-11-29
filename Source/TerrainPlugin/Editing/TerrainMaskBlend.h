#pragma once

#include <Foundation/Math/Vec2.h>
#include <Foundation/Types/ArrayPtr.h>
#include <TerrainPlugin/TerrainPluginDLL.h>

/// \brief The three layers a terrain pixel shades and their weights, which add up to one.
struct PL_TERRAINPLUGIN_DLL plTerrainMaskBlendResult
{
  plUInt8 m_uiLayers[3] = {0, 0, 0};
  float m_fWeights[3] = {1.0f, 0.0f, 0.0f};

  /// \brief The weight of one layer in the result, 0 when it is not one of the three.
  float GetWeight(plUInt8 uiLayer) const;
};

/// \name The blend of painted layers on the CPU
///
/// The same arithmetic as SampleTerrainMask() in HeightfieldTerrainMaterial.plShader, which renders the blend. The
/// TerrainTest suite uses it to check the blend for hard steps; change both together.
///@{

/// \brief Value noise in [0, 1] with a quintic curve (TerrainBlendNoise in the shader).
PL_TERRAINPLUGIN_DLL float plTerrainBlendNoise(plVec2 vPosition);

/// \brief Moves a lookup in a tile's vertex grid by world-space noise, up to a third of a cell, so layer edges stop
/// following the vertex lattice. The move fades out within a cell of the tile's border, so neighbouring tiles read the
/// same edge vertices.
PL_TERRAINPLUGIN_DLL plVec2 plTerrainBlendWarpGridPos(plVec2 vGridPos, plVec2 vWorldXY, float fCellsPerSide);

/// \brief Blends the packed layers of a cell's four vertices at a point inside the cell.
///
/// \param corners The packed layers (plTerrainTileData::PackLayers) at (x0,y0), (x1,y0), (x0,y1), (x1,y1).
/// \param vFrac Where the point is in the cell, 0 to 1 on each axis.
/// \param layerHeights The relief of each layer at the point, 0 to 1, indexed by layer; layers past its end count 0.
PL_TERRAINPLUGIN_DLL plTerrainMaskBlendResult plTerrainBlendMask(const plUInt64 corners[4], plVec2 vFrac, plArrayPtr<const float> layerHeights = {});

///@}
