#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorFramework/Assets/AssetDocumentManager.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushAsset.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushPatterns.h>
#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <EditorPluginTerrain/EditTools/TerrainThumbnails.h>
#include <Foundation/IO/MemoryStream.h>
#include <Foundation/Serialization/ReflectionSerializer.h>
#include <Foundation/Utilities/AssetFileHeader.h>
#include <Foundation/IO/OSFile.h>
#include <ToolsFoundation/Object/ObjectAccessorBase.h>
#include <ToolsFoundation/Project/ToolsProject.h>

namespace
{
  struct BuiltInBrush
  {
    plTerrainBrushOp::Enum m_Kind;
    const char* m_szName;
  };

  constexpr BuiltInBrush s_BuiltIns[] = {
    {plTerrainBrushOp::Raise, "Raise"},
    {plTerrainBrushOp::Lower, "Lower"},
    {plTerrainBrushOp::Smooth, "Smooth"},
    {plTerrainBrushOp::Flatten, "Flatten"},
    {plTerrainBrushOp::Noise, "Noise"},
    {plTerrainBrushOp::Pattern, "Pattern"},
    {plTerrainBrushOp::Erode, "Erode"},
  };

  /// A logarithmic slider between two positive values.
  float ToLog01(float fValue, float fMin, float fMax) { return plMath::Clamp(plMath::Ln(plMath::Max(fValue, fMin) / fMin) / plMath::Ln(fMax / fMin), 0.0f, 1.0f); }
  float FromLog01(float f, float fMin, float fMax) { return fMin * plMath::Pow(fMax / fMin, plMath::Clamp(f, 0.0f, 1.0f)); }

  float ToLinear01(float fValue, float fMin, float fMax) { return plMath::Clamp((fValue - fMin) / (fMax - fMin), 0.0f, 1.0f); }
  float FromLinear01(float f, float fMin, float fMax) { return fMin + (fMax - fMin) * plMath::Clamp(f, 0.0f, 1.0f); }

  const char* ShapeName(plTerrainPatternShape::Enum shape)
  {
    switch (shape)
    {
      case plTerrainPatternShape::Ridges:
        return "Ridges";
      case plTerrainPatternShape::Rings:
        return "Rings";
      case plTerrainPatternShape::Dots:
        return "Dots";
      case plTerrainPatternShape::Terraces:
        return "Terraces";
      case plTerrainPatternShape::Image:
        return "Texture";
      default:
        return "Cells";
    }
  }

  plString Format(const char* szFormat, float fValue, plUInt8 uiDecimals)
  {
    plStringBuilder s;
    s.SetFormat(szFormat, plArgF(fValue, uiDecimals));
    return s;
  }

  /// Copies every reflected member of the preset into the document's properties object, as one undo step.
  plStatus WritePreset(plTerrainBrushAssetDocument* pDocument, const plTerrainBrushPreset& preset)
  {
    plObjectAccessorBase* pAccessor = pDocument->GetObjectAccessor();
    const plDocumentObject* pObject = pDocument->GetPropertyObject();

    pAccessor->StartTransaction("Save Terrain Brush");
    plHybridArray<const plAbstractProperty*, 32> properties;
    plGetStaticRTTI<plTerrainBrushPreset>()->GetAllProperties(properties);
    for (const plAbstractProperty* pProperty : properties)
    {
      if (pProperty->GetCategory() != plPropertyCategory::Member)
        continue;

      const plVariant value = plReflectionUtils::GetMemberPropertyValue(static_cast<const plAbstractMemberProperty*>(pProperty), &preset);
      if (pAccessor->SetValue(pObject, pProperty, value).Failed())
      {
        pAccessor->CancelTransaction();
        return plStatus(plFmt("Could not set '{}'", pProperty->GetPropertyName()));
      }
    }
    pAccessor->FinishTransaction();
    return pDocument->SaveDocument();
  }

  /// The asset browser's thumbnail of a brush asset when it made one, else the brush drawn from its transformed preset.
  plString GetBrushAssetThumbnail(const plSubAsset& asset)
  {
    plAssetDocumentManager* pManager = static_cast<plAssetDocumentManager*>(asset.m_pAssetInfo->m_pDocumentTypeDescriptor->m_pManager);
    const plString sDocument = asset.m_pAssetInfo->m_Path.GetAbsolutePath();

    const plString sCurator = pManager->GenerateResourceThumbnailPath(sDocument);
    if (plOSFile::ExistsFile(sCurator))
      return sCurator;

    const plString sOutput = pManager->GetAbsoluteOutputFileName(asset.m_pAssetInfo->m_pDocumentTypeDescriptor, sDocument, "");
    plFileStats stats;
    if (plOSFile::GetFileStats(sOutput, stats).Failed())
      return {};

    plOSFile file;
    if (file.Open(sOutput, plFileOpenMode::Read).Failed())
      return {};
    plDataBuffer data;
    file.ReadAll(data);
    plRawMemoryStreamReader reader(data.GetData(), data.GetCount());

    plAssetFileHeader header;
    if (header.Read(reader).Failed())
      return {};

    plTerrainBrushPreset preset;
    plReflectionSerializer::ReadObjectPropertiesFromBinary(reader, *plGetStaticRTTI<plTerrainBrushPreset>(), &preset);

    plStringBuilder sKey, sGuid;
    sKey.SetFormat("asset2-{}-{}", plConversionUtils::ToString(asset.m_Data.m_Guid, sGuid), stats.m_LastModificationTime.GetInt64(plSIUnitOfTime::Second));
    return plTerrainThumbnails::ForBrush(preset, sKey);
  }

  /// Opens the asset's document without a window (or takes the open one); bOwned tells whether to close it after.
  plTerrainBrushAssetDocument* OpenBrushDocument(plStringView sAsset, bool& out_bOwned)
  {
    out_bOwned = false;
    if (plAssetCurator::GetSingleton() == nullptr)
      return nullptr;

    auto pAsset = plAssetCurator::GetSingleton()->FindSubAsset(sAsset);
    if (!pAsset)
      return nullptr;

    if (plDocument* pOpen = plDocumentManager::GetDocumentByGuid(pAsset->m_Data.m_Guid))
      return plDynamicCast<plTerrainBrushAssetDocument*>(pOpen);

    const plString sPath = pAsset->m_pAssetInfo->m_Path.GetAbsolutePath();
    const plDocumentTypeDescriptor* pDesc = nullptr;
    if (plDocumentManager::FindDocumentTypeFromPath(sPath, false, pDesc).Failed())
      return nullptr;

    plDocument* pDocument = nullptr;
    if (pDesc->m_pManager->OpenDocument(pDesc->m_sDocumentTypeName, sPath, pDocument, plDocumentFlags::None).Failed())
      return nullptr;

    out_bOwned = true;
    return plDynamicCast<plTerrainBrushAssetDocument*>(pDocument);
  }
} // namespace

void plTerrainEditContext::GetBrushRows(plDynamicArray<BrushRow>& out_rows) const
{
  out_rows.Clear();
  for (const BuiltInBrush& builtIn : s_BuiltIns)
  {
    BrushRow& row = out_rows.ExpandAndGetRef();
    row.m_Kind = builtIn.m_Kind;
    row.m_sName = builtIn.m_szName;

    plTerrainBrushPreset preset;
    preset.m_Kind = builtIn.m_Kind;
    row.m_sThumbnail = plTerrainThumbnails::ForBrush(preset, plStringBuilder("builtin-", builtIn.m_szName, "-2"));
  }

  if (plAssetCurator::GetSingleton() == nullptr)
    return;

  plHybridArray<BrushRow, 16> assets;
  {
    plAssetCurator::plLockedSubAssetTable all = plAssetCurator::GetSingleton()->GetKnownSubAssets();
    for (auto it = all->GetIterator(); it.IsValid(); ++it)
    {
      const plSubAsset& asset = it.Value();
      if (!asset.m_bMainAsset || asset.m_ExistanceState == plAssetExistanceState::FileRemoved || asset.m_pAssetInfo->m_pDocumentTypeDescriptor == nullptr ||
          asset.m_pAssetInfo->m_pDocumentTypeDescriptor->m_pDocumentType != plGetStaticRTTI<plTerrainBrushAssetDocument>())
        continue;

      BrushRow& row = assets.ExpandAndGetRef();
      row.m_Kind = plTerrainBrushOp::Raise;
      plStringBuilder sGuid;
      row.m_sAsset = plConversionUtils::ToString(asset.m_Data.m_Guid, sGuid);
      row.m_sName = asset.GetName();
      row.m_sThumbnail = GetBrushAssetThumbnail(asset);
    }
  }

  assets.Sort([](const BrushRow& a, const BrushRow& b)
    { return a.m_sName.Compare_NoCase(b.m_sName) < 0; });
  for (const BrushRow& row : assets)
    out_rows.PushBack(row);
}

bool plTerrainEditContext::IsBrushRowActive(const BrushRow& row) const
{
  if (!row.m_sAsset.IsEmpty() || !m_Settings.m_sBrushAsset.IsEmpty())
    return row.m_sAsset == m_Settings.m_sBrushAsset;
  return row.m_Kind == m_Settings.m_SculptOp;
}

plStatus plTerrainEditContext::UseBrush(const BrushRow& row)
{
  if (row.m_sAsset.IsEmpty())
  {
    m_Settings.m_sBrushAsset.Clear();
    SetOp(row.m_Kind);
    return plStatus(PL_SUCCESS);
  }

  bool bOwned = false;
  plTerrainBrushAssetDocument* pDocument = OpenBrushDocument(row.m_sAsset, bOwned);
  if (pDocument == nullptr)
    return plStatus(plFmt("The Terrain Brush '{}' could not be opened.", row.m_sName));

  const plTerrainBrushPreset preset = *pDocument->GetProperties();
  if (bOwned)
    pDocument->GetDocumentManager()->CloseDocument(pDocument);

  m_Settings.m_Brush = preset;
  m_Settings.m_fRadius = plMath::Clamp(preset.m_fRadius, plTerrainEditSettings::s_fMinRadius, plTerrainEditSettings::s_fMaxRadius);
  m_Settings.m_fStrength = plMath::Clamp(preset.m_fStrength, 0.0f, 1.0f);
  m_Settings.m_fFalloff = plMath::Clamp(preset.m_fSoftness, 0.0f, 1.0f);
  m_Settings.m_fNoiseScale = preset.m_fNoiseScale;
  if (preset.m_Kind == plTerrainBrushOp::Paint || preset.m_Kind == plTerrainBrushOp::Erase)
    m_Settings.m_uiLayer = static_cast<plUInt8>(plMath::Clamp(preset.m_iLayer, 0, 31));

  SetOp(preset.m_Kind);
  m_Settings.m_sBrushAsset = row.m_sAsset;
  Notify();
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainEditContext::SaveBrushAsNew(plString& out_sAsset)
{
  // the brush as it is now, in a free file of the project's Terrain Brushes folder
  plStringBuilder sFolder = plToolsProject::GetSingleton()->GetProjectDirectory();
  sFolder.AppendPath("Terrain Brushes");

  plTerrainBrushPreset preset = m_Settings.m_Brush;
  preset.m_Kind = m_Settings.GetOp();
  preset.m_fRadius = m_Settings.m_fRadius;
  preset.m_fStrength = m_Settings.m_fStrength;
  preset.m_fSoftness = m_Settings.m_fFalloff;
  preset.m_fNoiseScale = m_Settings.m_fNoiseScale;
  preset.m_iLayer = m_Settings.m_uiLayer;

  plStringBuilder sPath;
  for (plUInt32 i = 1; i < 1000; ++i)
  {
    sPath.SetFormat("{}/{} {}.plTerrainBrushAsset", sFolder, plTerrainBrushOp::Enum(preset.m_Kind) == plTerrainBrushOp::Pattern ? "Pattern" : (plTerrainBrushOp::Enum(preset.m_Kind) == plTerrainBrushOp::Erode ? "Erode" : "Brush"), i);
    if (!plOSFile::ExistsFile(sPath))
      break;
  }

  const plDocumentTypeDescriptor* pDesc = nullptr;
  PL_SUCCEED_OR_RETURN(plDocumentManager::FindDocumentTypeFromPath(sPath, true, pDesc).Succeeded() ? plStatus(PL_SUCCESS) : plStatus("The Terrain Brush asset type is not registered."));
  PL_SUCCEED_OR_RETURN(plOSFile::CreateDirectoryStructure(sFolder).Succeeded() ? plStatus(PL_SUCCESS) : plStatus(plFmt("Could not create '{}'.", sFolder)));

  plDocument* pDocument = nullptr;
  PL_SUCCEED_OR_RETURN(pDesc->m_pManager->CreateDocument(pDesc->m_sDocumentTypeName, sPath, pDocument, plDocumentFlags::None));

  plTerrainBrushAssetDocument* pBrush = plDynamicCast<plTerrainBrushAssetDocument*>(pDocument);
  const plStatus written = pBrush != nullptr ? WritePreset(pBrush, preset) : plStatus("Not a Terrain Brush document.");
  plStringBuilder sGuid;
  out_sAsset = plConversionUtils::ToString(pDocument->GetGuid(), sGuid);
  pDocument->GetDocumentManager()->CloseDocument(pDocument);
  PL_SUCCEED_OR_RETURN(written);

  plAssetCurator::GetSingleton()->NotifyOfFileChange(sPath);
  m_Settings.m_sBrushAsset = out_sAsset;
  Notify();
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainEditContext::SaveBrushToAsset()
{
  if (m_Settings.m_sBrushAsset.IsEmpty())
    return plStatus("The brush is a built-in one; save it as a new brush instead.");

  bool bOwned = false;
  plTerrainBrushAssetDocument* pDocument = OpenBrushDocument(m_Settings.m_sBrushAsset, bOwned);
  if (pDocument == nullptr)
    return plStatus("The brush's asset could not be opened.");

  plTerrainBrushPreset preset = m_Settings.m_Brush;
  preset.m_Kind = m_Settings.GetOp();
  preset.m_fRadius = m_Settings.m_fRadius;
  preset.m_fStrength = m_Settings.m_fStrength;
  preset.m_fSoftness = m_Settings.m_fFalloff;
  preset.m_fNoiseScale = m_Settings.m_fNoiseScale;
  preset.m_iLayer = m_Settings.m_uiLayer;

  const plStatus written = WritePreset(pDocument, preset);
  if (bOwned)
    pDocument->GetDocumentManager()->CloseDocument(pDocument);
  return written;
}

void plTerrainEditContext::GetBrushSettings(plTerrainBrushOp::Enum kind, plDynamicArray<BrushSetting>& out_settings)
{
  out_settings.Clear();
  switch (kind)
  {
    case plTerrainBrushOp::Noise:
      out_settings.PushBack({"NoiseScale", "Scale", false, "The size of the noise's features"});
      break;

    case plTerrainBrushOp::Pattern:
      out_settings.PushBack({"Shape", "Pattern", true, "The pattern: a built-in, or the texture the brush asset names. Click for the next"});
      out_settings.PushBack({"Mode", "Mode", true, "Stamp: one copy per dab around the brush. Tile: repeats in the world"});
      out_settings.PushBack({"Rotation", "Rotation", false, "Turns the pattern"});
      out_settings.PushBack({"Follow", "Follow", true, "Stamp: turn the pattern with the stroke's direction"});
      out_settings.PushBack({"Scale", "Scale", false, "Stamp: the pattern's size over the brush. Tile: metres per repeat"});
      out_settings.PushBack({"Amount", "Height", false, "How high white in the pattern raises the ground (Ctrl cuts it in)"});
      break;

    case plTerrainBrushOp::Erode:
      out_settings.PushBack({"Erosion", "Type", true, "Thermal: slopes slide. Hydraulic: water carves and fills. Both"});
      out_settings.PushBack({"Iterations", "Steps", false, "Erosion steps per dab"});
      out_settings.PushBack({"Deposition", "Deposit", false, "How readily water drops its sediment: low carves, high fills"});
      out_settings.PushBack({"Talus", "Talus", false, "Thermal: slopes steeper than this slide"});
      out_settings.PushBack({"DepositLayer", "Layer", true, "The paint layer laid where sediment settles; None paints nothing"});
      break;

    case plTerrainBrushOp::Paint:
    case plTerrainBrushOp::Erase:
      out_settings.PushBack({"PaintPattern", "Pattern", true, "Paint and Erase through a pattern; None paints the whole brush"});
      break;

    default:
      break;
  }
}

float plTerrainEditContext::GetBrushSettingValue(plStringView sId) const
{
  const plTerrainBrushPreset& b = m_Settings.m_Brush;
  if (sId == "NoiseScale")
    return ToLog01(m_Settings.m_fNoiseScale, 1.0f, 1024.0f);
  if (sId == "Rotation")
    return ToLinear01(b.m_fPatternRotation, 0.0f, 360.0f);
  if (sId == "Scale")
    return b.m_bPatternTile ? ToLog01(b.m_fPatternScale, 1.0f, 256.0f) : ToLog01(b.m_fPatternScale, 0.1f, 4.0f);
  if (sId == "Amount")
    return ToLog01(b.m_fPatternAmount, 0.05f, 64.0f);
  if (sId == "Iterations")
    return ToLinear01(static_cast<float>(b.m_uiErosionIterations), 1.0f, 32.0f);
  if (sId == "Deposition")
    return b.m_fDeposition;
  if (sId == "Talus")
    return ToLinear01(b.m_fTalus, 5.0f, 70.0f);
  return 0.0f;
}

plString plTerrainEditContext::GetBrushSettingText(plStringView sId) const
{
  const plTerrainBrushPreset& b = m_Settings.m_Brush;
  if (sId == "NoiseScale")
    return Format("{} m", m_Settings.m_fNoiseScale, 0);
  if (sId == "Rotation")
    return Format("{}\xC2\xB0", b.m_fPatternRotation, 0);
  if (sId == "Scale")
    return b.m_bPatternTile ? Format("{} m", b.m_fPatternScale, 1) : Format("{}\xC3\x97", b.m_fPatternScale, 2);
  if (sId == "Amount")
    return Format("{} m", b.m_fPatternAmount, b.m_fPatternAmount < 10.0f ? 2 : 1);
  if (sId == "Iterations")
    return Format("{}", static_cast<float>(b.m_uiErosionIterations), 0);
  if (sId == "Deposition")
    return Format("{}", b.m_fDeposition, 2);
  if (sId == "Talus")
    return Format("{}\xC2\xB0", b.m_fTalus, 0);
  if (sId == "Shape")
    return ShapeName(b.m_PatternShape);
  if (sId == "Mode")
    return b.m_bPatternTile ? "Tile" : "Stamp";
  if (sId == "Follow")
    return b.m_bPatternFollowStroke ? "On" : "Off";
  if (sId == "Erosion")
    return b.m_ErosionType == plTerrainErosionType::Thermal ? "Thermal" : (b.m_ErosionType == plTerrainErosionType::Hydraulic ? "Hydraulic" : "Both");
  if (sId == "DepositLayer")
    return b.m_iDepositLayer < 0 ? plString("None") : GetLayerInfo(static_cast<plUInt8>(b.m_iDepositLayer)).m_sName;
  if (sId == "PaintPattern")
    return b.m_bPaintThroughPattern ? plString(ShapeName(b.m_PatternShape)) : plString("None");
  return {};
}

void plTerrainEditContext::SetBrushSettingValue(plStringView sId, float fValue)
{
  plTerrainBrushPreset& b = m_Settings.m_Brush;
  if (sId == "NoiseScale")
  {
    SetNoiseScale(FromLog01(fValue, 1.0f, 1024.0f));
    return;
  }

  if (sId == "Rotation")
    b.m_fPatternRotation = plMath::Round(FromLinear01(fValue, 0.0f, 360.0f));
  else if (sId == "Scale")
    b.m_fPatternScale = b.m_bPatternTile ? FromLog01(fValue, 1.0f, 256.0f) : FromLog01(fValue, 0.1f, 4.0f);
  else if (sId == "Amount")
    b.m_fPatternAmount = FromLog01(fValue, 0.05f, 64.0f);
  else if (sId == "Iterations")
    b.m_uiErosionIterations = static_cast<plUInt32>(plMath::Round(FromLinear01(fValue, 1.0f, 32.0f)));
  else if (sId == "Deposition")
    b.m_fDeposition = plMath::Clamp(fValue, 0.0f, 1.0f);
  else if (sId == "Talus")
    b.m_fTalus = plMath::Round(FromLinear01(fValue, 5.0f, 70.0f));
  else
    return;

  BrushChanged();
}

void plTerrainEditContext::CycleBrushChoice(plStringView sId)
{
  plTerrainBrushPreset& b = m_Settings.m_Brush;

  // the texture shape only when the brush names a texture
  auto nextShape = [&](plTerrainPatternShape::Enum shape)
  {
    plUInt32 uiNext = (static_cast<plUInt32>(shape) + 1) % (static_cast<plUInt32>(plTerrainPatternShape::Image) + 1);
    if (uiNext == plTerrainPatternShape::Image && b.m_sPatternTexture.IsEmpty())
      uiNext = plTerrainPatternShape::Cells;
    return static_cast<plTerrainPatternShape::Enum>(uiNext);
  };

  if (sId == "Shape")
  {
    b.m_PatternShape = nextShape(b.m_PatternShape);
  }
  else if (sId == "Mode")
  {
    // keep the pattern's size about the same in metres
    b.m_bPatternTile = !b.m_bPatternTile;
    b.m_fPatternScale = b.m_bPatternTile ? plMath::Clamp(b.m_fPatternScale * 2.0f * m_Settings.m_fRadius, 1.0f, 256.0f) : plMath::Clamp(b.m_fPatternScale / (2.0f * m_Settings.m_fRadius), 0.1f, 4.0f);
  }
  else if (sId == "Follow")
  {
    b.m_bPatternFollowStroke = !b.m_bPatternFollowStroke;
  }
  else if (sId == "Erosion")
  {
    b.m_ErosionType = static_cast<plTerrainErosionType::Enum>((static_cast<plUInt32>(b.m_ErosionType) + 1) % 3);
  }
  else if (sId == "DepositLayer")
  {
    // None, then the panel's layers in turn
    plHybridArray<plUInt8, 32> layers;
    GetPanelLayers(layers);
    plInt32 iNext = -1;
    for (plUInt32 i = 0; i < layers.GetCount(); ++i)
    {
      if (b.m_iDepositLayer < 0 || layers[i] > b.m_iDepositLayer)
      {
        iNext = layers[i];
        break;
      }
    }
    b.m_iDepositLayer = iNext;
  }
  else if (sId == "PaintPattern")
  {
    // None, then every shape, then None again
    if (!b.m_bPaintThroughPattern)
    {
      b.m_bPaintThroughPattern = true;
      b.m_PatternShape = plTerrainPatternShape::Cells;
    }
    else
    {
      const plTerrainPatternShape::Enum next = nextShape(b.m_PatternShape);
      if (next == plTerrainPatternShape::Cells)
        b.m_bPaintThroughPattern = false;
      else
        b.m_PatternShape = next;
    }
  }
  else
  {
    return;
  }

  BrushChanged();
}

const plTerrainPattern& plTerrainEditContext::GetBrushPattern() const
{
  const plTerrainBrushPreset& b = m_Settings.m_Brush;
  plStringBuilder sKey;
  sKey.SetFormat("{}|{}", static_cast<plInt32>(b.m_PatternShape.GetValue()), b.m_sPatternTexture);
  if (sKey != m_sBrushPatternKey || !m_BrushPattern.IsValid())
  {
    m_sBrushPatternKey = sKey;
    plTerrainBuildPattern(b, m_BrushPattern);
  }
  return m_BrushPattern;
}

void plTerrainEditContext::SetBrush(const plTerrainBrushPreset& brush)
{
  m_Settings.m_Brush = brush;
  BrushChanged();
}

void plTerrainEditContext::BrushChanged()
{
  Notify();
}
