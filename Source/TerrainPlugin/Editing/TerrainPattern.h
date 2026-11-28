#pragma once

#include <Foundation/Containers/DynamicArray.h>
#include <Foundation/Math/Angle.h>
#include <Foundation/Math/Vec2.h>
#include <Foundation/Reflection/Reflection.h>
#include <TerrainPlugin/TerrainPluginDLL.h>

/// \brief The patterns the Pattern brush has without a texture.
struct PL_TERRAINPLUGIN_DLL plTerrainPatternShape
{
  using StorageType = plUInt8;
  enum Enum : plUInt8
  {
    Cells,    ///< stones: the distance to scattered points
    Ridges,   ///< parallel ridges
    Rings,    ///< rings around the middle
    Dots,     ///< a grid of round bumps
    Terraces, ///< steps
    Image,    ///< a texture's grey values (plTerrainPattern::SetImage())

    Default = Cells
  };
};
PL_DECLARE_REFLECTABLE_TYPE(PL_TERRAINPLUGIN_DLL, plTerrainPatternShape);

/// \brief A grey mask the Pattern brush raises the ground or paints a layer by: values 0 to 1 on a square that repeats.
///
/// Sampled bilinearly with wrap-around, so a pattern tiles without seams when its image does.
class PL_TERRAINPLUGIN_DLL plTerrainPattern
{
public:
  /// One of the built-ins, uiSize texels square. The same shape always gives the same values.
  void MakeBuiltIn(plTerrainPatternShape::Enum shape, plUInt32 uiSize = 256);

  /// Values 0 to 1, row by row from the top-left; uiWidth * uiHeight of them.
  void SetImage(plUInt32 uiWidth, plUInt32 uiHeight, plArrayPtr<const float> values);

  bool IsValid() const { return !m_Values.IsEmpty(); }
  plUInt32 GetWidth() const { return m_uiWidth; }
  plUInt32 GetHeight() const { return m_uiHeight; }

  /// The value at a point of the pattern square, 0 to 1 across one repeat; wraps outside it.
  float Sample(plVec2 vUv) const;

private:
  plUInt32 m_uiWidth = 0;
  plUInt32 m_uiHeight = 0;
  plDynamicArray<float> m_Values;
};

/// \brief How the Pattern brush lays its pattern on the ground.
struct PL_TERRAINPLUGIN_DLL plTerrainPatternMapping
{
  bool m_bTile = false;                       ///< false: one copy per dab around its centre; true: repeats in world space
  plAngle m_Rotation;                         ///< turns the pattern about the dab centre (Stamp) or the world origin (Tile)
  float m_fScale = 1.0f;                      ///< Stamp: the pattern's size over the brush diameter; Tile: metres per repeat

  /// The pattern's value at a world XY for a dab, 0 outside a Stamp copy.
  float Evaluate(const plTerrainPattern& pattern, plVec2 vWorld, plVec2 vDabCenter, float fRadius) const;
};
