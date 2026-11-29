#include <TerrainPlugin/TerrainPluginPCH.h>

#include <TerrainPlugin/Editing/TerrainBrushPreset.h>

// clang-format off
PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainBrushPreset, 1, plRTTIDefaultAllocator<plTerrainBrushPreset>)
{
  PL_BEGIN_PROPERTIES
  {
    PL_ENUM_MEMBER_PROPERTY("Kind", plTerrainBrushOp, m_Kind),
    PL_MEMBER_PROPERTY("Radius", m_fRadius)->AddAttributes(new plDefaultValueAttribute(8.0f), new plClampValueAttribute(0.5f, 512.0f), new plSuffixAttribute(" m")),
    PL_MEMBER_PROPERTY("Strength", m_fStrength)->AddAttributes(new plDefaultValueAttribute(0.5f), new plClampValueAttribute(0.0f, 1.0f)),
    PL_MEMBER_PROPERTY("Softness", m_fSoftness)->AddAttributes(new plDefaultValueAttribute(0.5f), new plClampValueAttribute(0.0f, 1.0f)),
    PL_MEMBER_PROPERTY("NoiseScale", m_fNoiseScale)->AddAttributes(new plDefaultValueAttribute(16.0f), new plClampValueAttribute(1.0f, 1024.0f), new plSuffixAttribute(" m")),
    PL_ENUM_MEMBER_PROPERTY("PatternShape", plTerrainPatternShape, m_PatternShape),
    PL_MEMBER_PROPERTY("PatternTexture", m_sPatternTexture)->AddAttributes(new plAssetBrowserAttribute("CompatibleAsset_Texture_2D")),
    PL_MEMBER_PROPERTY("PatternTile", m_bPatternTile),
    PL_MEMBER_PROPERTY("PatternRotation", m_fPatternRotation)->AddAttributes(new plClampValueAttribute(0.0f, 360.0f), new plSuffixAttribute(" deg")),
    PL_MEMBER_PROPERTY("PatternFollowStroke", m_bPatternFollowStroke),
    PL_MEMBER_PROPERTY("PatternScale", m_fPatternScale)->AddAttributes(new plDefaultValueAttribute(1.0f), new plClampValueAttribute(0.05f, 256.0f)),
    PL_MEMBER_PROPERTY("PatternAmount", m_fPatternAmount)->AddAttributes(new plDefaultValueAttribute(2.0f), new plClampValueAttribute(0.01f, 64.0f), new plSuffixAttribute(" m")),
    PL_MEMBER_PROPERTY("PaintThroughPattern", m_bPaintThroughPattern),
    PL_ENUM_MEMBER_PROPERTY("ErosionType", plTerrainErosionType, m_ErosionType),
    PL_MEMBER_PROPERTY("ErosionIterations", m_uiErosionIterations)->AddAttributes(new plDefaultValueAttribute(4), new plClampValueAttribute(1, 32)),
    PL_MEMBER_PROPERTY("Deposition", m_fDeposition)->AddAttributes(new plDefaultValueAttribute(0.3f), new plClampValueAttribute(0.0f, 1.0f)),
    PL_MEMBER_PROPERTY("Talus", m_fTalus)->AddAttributes(new plDefaultValueAttribute(35.0f), new plClampValueAttribute(5.0f, 70.0f), new plSuffixAttribute(" deg")),
    PL_MEMBER_PROPERTY("DepositLayer", m_iDepositLayer)->AddAttributes(new plDefaultValueAttribute(-1), new plClampValueAttribute(-1, 31)),
    PL_MEMBER_PROPERTY("Layer", m_iLayer)->AddAttributes(new plDefaultValueAttribute(1), new plClampValueAttribute(0, 31)),
  }
  PL_END_PROPERTIES;
}
PL_END_DYNAMIC_REFLECTED_TYPE;
// clang-format on

plTerrainPatternMapping plTerrainBrushPreset::GetPatternMapping(plAngle strokeDirection) const
{
  plTerrainPatternMapping mapping;
  mapping.m_bTile = m_bPatternTile;
  mapping.m_fScale = m_fPatternScale;
  mapping.m_Rotation = plAngle::MakeFromDegree(m_fPatternRotation);
  if (m_bPatternFollowStroke && !m_bPatternTile)
    mapping.m_Rotation += strokeDirection;
  return mapping;
}

plTerrainBrushStamp plTerrainBrushPreset::MakeStamp(plVec2 vCenter, const plTerrainPattern* pPattern, plAngle strokeDirection) const
{
  plTerrainBrushStamp stamp;
  stamp.m_Op = m_Kind;
  stamp.m_vCenter = vCenter;
  stamp.m_fRadius = m_fRadius;
  stamp.m_fStrength = m_fStrength;
  stamp.m_fSoftness = m_fSoftness;
  stamp.m_fNoiseScale = m_fNoiseScale;
  stamp.m_uiLayer = static_cast<plUInt8>(plMath::Clamp(m_iLayer, 0, 254));

  switch (m_Kind)
  {
    case plTerrainBrushOp::Pattern:
      stamp.m_pPattern = pPattern;
      stamp.m_fAmount = m_fPatternAmount;
      break;

    case plTerrainBrushOp::Paint:
    case plTerrainBrushOp::Erase:
      stamp.m_pPattern = m_bPaintThroughPattern ? pPattern : nullptr;
      break;

    case plTerrainBrushOp::Erode:
      stamp.m_Erosion.m_Type = m_ErosionType;
      stamp.m_Erosion.m_uiIterations = plMath::Clamp<plUInt32>(m_uiErosionIterations, 1, 32);
      stamp.m_Erosion.m_fDeposition = m_fDeposition;
      stamp.m_Erosion.m_Talus = plAngle::MakeFromDegree(m_fTalus);
      stamp.m_uiDepositLayer = m_iDepositLayer < 0 ? 255 : static_cast<plUInt8>(plMath::Min(m_iDepositLayer, 31));
      break;

    default:
      // Raise, Lower and Noise move a twentieth of the radius per dab at full strength, as the Terrain mode does
      stamp.m_fAmount = m_fRadius * 0.05f;
      break;
  }

  stamp.m_PatternMapping = GetPatternMapping(strokeDirection);
  return stamp;
}
