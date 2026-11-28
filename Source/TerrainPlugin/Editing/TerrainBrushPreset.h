#pragma once

#include <TerrainPlugin/Editing/TerrainBrushKernels.h>

/// \brief Every setting of one terrain brush, as a Terrain Brush asset stores it and the Terrain mode uses it.
///
/// The settings of other kinds are kept but unused (a Pattern brush keeps its erosion settings), so switching a brush's
/// kind back and forth loses nothing.
class PL_TERRAINPLUGIN_DLL plTerrainBrushPreset : public plReflectedClass
{
  PL_ADD_DYNAMIC_REFLECTION(plTerrainBrushPreset, plReflectedClass);

public:
  plEnum<plTerrainBrushOp> m_Kind = plTerrainBrushOp::Raise;

  float m_fRadius = 8.0f;    ///< metres
  float m_fStrength = 0.5f;  ///< 0 to 1
  float m_fSoftness = 0.5f;  ///< 0 hard to 1 soft

  // Noise
  float m_fNoiseScale = 16.0f; ///< metres

  // Pattern, and the mask of Paint and Erase
  plEnum<plTerrainPatternShape> m_PatternShape;
  plString m_sPatternTexture;    ///< a 2D texture asset, used when the shape is Image
  bool m_bPatternTile = false;
  float m_fPatternRotation = 0.0f; ///< degrees
  bool m_bPatternFollowStroke = false;
  float m_fPatternScale = 1.0f;  ///< Stamp: over the brush diameter; Tile: metres per repeat
  float m_fPatternAmount = 2.0f; ///< metres at white
  bool m_bPaintThroughPattern = false; ///< Paint and Erase: use the pattern as a mask

  // Erode
  plEnum<plTerrainErosionType> m_ErosionType;
  plUInt32 m_uiErosionIterations = 4;
  float m_fDeposition = 0.3f;
  float m_fTalus = 35.0f;        ///< degrees
  plInt32 m_iDepositLayer = -1;  ///< -1 for none

  // Paint
  plInt32 m_iLayer = 1;

  /// A dab of this brush at a world XY. pPattern is the pattern the brush names (built or loaded by the caller); Flatten's
  /// target, the base layer and the locks come from the caller.
  plTerrainBrushStamp MakeStamp(plVec2 vCenter, const plTerrainPattern* pPattern, plAngle strokeDirection = {}) const;

  /// The pattern mapping the brush's settings describe.
  plTerrainPatternMapping GetPatternMapping(plAngle strokeDirection = {}) const;
};
