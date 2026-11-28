#pragma once

#include <Foundation/Containers/DynamicArray.h>
#include <Foundation/Math/Angle.h>
#include <Foundation/Math/Vec2.h>
#include <Foundation/Reflection/Reflection.h>
#include <TerrainPlugin/TerrainPluginDLL.h>

/// \brief Which erosion the Erode brush runs.
struct PL_TERRAINPLUGIN_DLL plTerrainErosionType
{
  using StorageType = plUInt8;
  enum Enum : plUInt8
  {
    Both,      ///< thermal, then hydraulic
    Thermal,   ///< material above the talus angle slides to lower neighbours
    Hydraulic, ///< droplets carry sediment downhill and drop it where they slow

    Default = Both
  };
};
PL_DECLARE_REFLECTABLE_TYPE(PL_TERRAINPLUGIN_DLL, plTerrainErosionType);

/// \brief The settings of one Erode dab.
struct PL_TERRAINPLUGIN_DLL plTerrainErosionSettings
{
  plTerrainErosionType::Enum m_Type = plTerrainErosionType::Both;
  plUInt32 m_uiIterations = 4;                       ///< thermal steps, and batches of droplets
  float m_fDeposition = 0.3f;                        ///< 0 to 1: how readily droplets drop their sediment
  plAngle m_Talus = plAngle::MakeFromDegree(35.0f);  ///< thermal: steeper slopes slide
  plUInt32 m_uiSeed = 1;                             ///< hydraulic: the same seed gives the same droplets
};

/// \brief A rectangle of terrain vertices to erode: world heights on a regular grid, and how much each vertex takes part.
///
/// A weight of 0 keeps a vertex as it is (outside the brush, or on a tile that is not edited); 1 lets it change fully.
/// Material only moves between vertices that both take part, so the region's total height stays the same.
struct PL_TERRAINPLUGIN_DLL plTerrainHeightRegion
{
  plUInt32 m_uiWidth = 0;
  plUInt32 m_uiHeight = 0;
  float m_fSpacing = 1.0f;                ///< metres between vertices
  plVec2 m_vOrigin = plVec2::MakeZero();  ///< world XY of vertex (0, 0)
  plDynamicArray<float> m_Heights;        ///< world Z, row by row
  plDynamicArray<float> m_Weights;        ///< 0 to 1, row by row

  void Reset(plUInt32 uiWidth, plUInt32 uiHeight, float fSpacing, plVec2 vOrigin);
  float& Height(plUInt32 x, plUInt32 y) { return m_Heights[y * m_uiWidth + x]; }
  float Height(plUInt32 x, plUInt32 y) const { return m_Heights[y * m_uiWidth + x]; }
  float Weight(plUInt32 x, plUInt32 y) const { return m_Weights[y * m_uiWidth + x]; }

  /// The sum of the heights of the vertices that take part.
  double ComputeMass() const;
};

/// \brief Runs the dab's erosion on the region: thermal, hydraulic or both, as the settings say.
PL_TERRAINPLUGIN_DLL void plTerrainErode(plTerrainHeightRegion& ref_region, const plTerrainErosionSettings& settings);

/// \brief Thermal erosion: m_uiIterations steps of material sliding off slopes above the talus angle. Conserves mass.
PL_TERRAINPLUGIN_DLL void plTerrainErodeThermal(plTerrainHeightRegion& ref_region, const plTerrainErosionSettings& settings);

/// \brief Hydraulic erosion: droplets seeded from m_uiSeed run downhill, picking up sediment where they gain speed and
/// dropping it where they slow. The same region and settings always give the same result. Conserves mass.
PL_TERRAINPLUGIN_DLL void plTerrainErodeHydraulic(plTerrainHeightRegion& ref_region, const plTerrainErosionSettings& settings);
