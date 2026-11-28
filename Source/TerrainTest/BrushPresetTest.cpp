#include <TerrainTest/TerrainTestPCH.h>

#include <Foundation/IO/MemoryStream.h>
#include <Foundation/Serialization/ReflectionSerializer.h>
#include <TerrainPlugin/Editing/TerrainBrushPreset.h>

PL_CREATE_SIMPLE_TEST_GROUP(TerrainBrushPreset);

PL_CREATE_SIMPLE_TEST(TerrainBrushPreset, RoundTrip)
{
  plTerrainBrushPreset preset;
  preset.m_Kind = plTerrainBrushOp::Erode;
  preset.m_fRadius = 21.5f;
  preset.m_fStrength = 0.8f;
  preset.m_fSoftness = 0.25f;
  preset.m_PatternShape = plTerrainPatternShape::Terraces;
  preset.m_sPatternTexture = "{ 01234567-89ab-cdef-0123-456789abcdef }";
  preset.m_bPatternTile = true;
  preset.m_fPatternRotation = 30.0f;
  preset.m_ErosionType = plTerrainErosionType::Hydraulic;
  preset.m_uiErosionIterations = 12;
  preset.m_fDeposition = 0.6f;
  preset.m_iDepositLayer = 5;

  plContiguousMemoryStreamStorage storage;
  plMemoryStreamWriter writer(&storage);
  plReflectionSerializer::WriteObjectToDDL(writer, preset.GetDynamicRTTI(), &preset);

  plMemoryStreamReader reader(&storage);
  const plRTTI* pType = nullptr;
  plTerrainBrushPreset* pRead = static_cast<plTerrainBrushPreset*>(plReflectionSerializer::ReadObjectFromDDL(reader, pType));
  PL_TEST_BOOL(pRead != nullptr && pType == plGetStaticRTTI<plTerrainBrushPreset>());
  if (pRead == nullptr)
    return;

  PL_TEST_BOOL(pRead->m_Kind == plTerrainBrushOp::Erode);
  PL_TEST_FLOAT(pRead->m_fRadius, 21.5f, 0.0f);
  PL_TEST_FLOAT(pRead->m_fStrength, 0.8f, 0.0f);
  PL_TEST_FLOAT(pRead->m_fSoftness, 0.25f, 0.0f);
  PL_TEST_BOOL(pRead->m_PatternShape == plTerrainPatternShape::Terraces);
  PL_TEST_STRING(pRead->m_sPatternTexture, preset.m_sPatternTexture);
  PL_TEST_BOOL(pRead->m_bPatternTile);
  PL_TEST_FLOAT(pRead->m_fPatternRotation, 30.0f, 0.0f);
  PL_TEST_BOOL(pRead->m_ErosionType == plTerrainErosionType::Hydraulic);
  PL_TEST_INT(pRead->m_uiErosionIterations, 12);
  PL_TEST_FLOAT(pRead->m_fDeposition, 0.6f, 0.0f);
  PL_TEST_INT(pRead->m_iDepositLayer, 5);

  pType->GetAllocator()->Deallocate(pRead);
}

PL_CREATE_SIMPLE_TEST(TerrainBrushPreset, MakeStamp)
{
  plTerrainPattern pattern;
  pattern.MakeBuiltIn(plTerrainPatternShape::Ridges, 32);

  PL_TEST_BLOCK(plTestBlock::Enabled, "Pattern")
  {
    plTerrainBrushPreset preset;
    preset.m_Kind = plTerrainBrushOp::Pattern;
    preset.m_fRadius = 10.0f;
    preset.m_fPatternAmount = 3.0f;
    preset.m_fPatternRotation = 45.0f;
    preset.m_bPatternFollowStroke = true;

    const plTerrainBrushStamp stamp = preset.MakeStamp(plVec2(1.0f, 2.0f), &pattern, plAngle::MakeFromDegree(10.0f));
    PL_TEST_BOOL(stamp.m_Op == plTerrainBrushOp::Pattern);
    PL_TEST_BOOL(stamp.m_pPattern == &pattern);
    PL_TEST_FLOAT(stamp.m_fAmount, 3.0f, 0.0f);
    PL_TEST_VEC2(stamp.m_vCenter, plVec2(1.0f, 2.0f), 0.0f);
    PL_TEST_FLOAT(stamp.m_PatternMapping.m_Rotation.GetDegree(), 55.0f, 0.001f); // turned with the stroke
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Erode")
  {
    plTerrainBrushPreset preset;
    preset.m_Kind = plTerrainBrushOp::Erode;
    preset.m_ErosionType = plTerrainErosionType::Thermal;
    preset.m_uiErosionIterations = 99;
    preset.m_iDepositLayer = -1;

    const plTerrainBrushStamp stamp = preset.MakeStamp(plVec2::MakeZero(), &pattern);
    PL_TEST_BOOL(stamp.m_pPattern == nullptr);
    PL_TEST_BOOL(stamp.m_Erosion.m_Type == plTerrainErosionType::Thermal);
    PL_TEST_INT(stamp.m_Erosion.m_uiIterations, 32); // clamped
    PL_TEST_INT(stamp.m_uiDepositLayer, 255);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Paint through the pattern only when asked")
  {
    plTerrainBrushPreset preset;
    preset.m_Kind = plTerrainBrushOp::Paint;
    preset.m_iLayer = 3;
    PL_TEST_BOOL(preset.MakeStamp(plVec2::MakeZero(), &pattern).m_pPattern == nullptr);
    preset.m_bPaintThroughPattern = true;
    const plTerrainBrushStamp stamp = preset.MakeStamp(plVec2::MakeZero(), &pattern);
    PL_TEST_BOOL(stamp.m_pPattern == &pattern);
    PL_TEST_INT(stamp.m_uiLayer, 3);
  }
}
