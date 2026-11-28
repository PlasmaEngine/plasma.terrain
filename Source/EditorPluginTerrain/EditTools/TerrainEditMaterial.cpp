#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorFramework/EditorApp/EditorApp.h>
#include <EditorPluginScene/Scene/Scene2Document.h>
#include <EditorPluginScene/WorldStreaming/PartitionEditing.h>
#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <Foundation/IO/OSFile.h>
#include <ToolsFoundation/Object/ObjectAccessorBase.h>
#include <ToolsFoundation/Project/ToolsProject.h>

// named rather than anonymous: unity builds merge the anonymous namespaces of the context files
namespace plTerrainEditMaterialDetail
{
  constexpr plUInt32 SlotCount = 32;
  constexpr const char* NeutralNormal = "Textures/NeutralNormal.tga";

  plString GuidString(const plUuid& guid)
  {
    plStringBuilder s;
    return plConversionUtils::ToString(guid, s);
  }

  /// The absolute path of an asset (a GUID or a path), or empty.
  plString AssetPath(plStringView sAsset)
  {
    if (sAsset.IsEmpty() || plAssetCurator::GetSingleton() == nullptr)
      return {};
    auto pAsset = plAssetCurator::GetSingleton()->FindSubAsset(sAsset);
    return pAsset ? plString(pAsset->m_pAssetInfo->m_Path.GetAbsolutePath()) : plString();
  }

  plString ReadText(plStringView sFile)
  {
    plOSFile file;
    if (file.Open(sFile, plFileOpenMode::Read).Failed())
      return {};
    plDataBuffer data;
    file.ReadAll(data);
    plStringBuilder s;
    s.SetSubString_ElementCount(reinterpret_cast<const char*>(data.GetData()), data.GetCount());
    return s;
  }

  /// The text between the quotes of `%Name{"..."}` in an asset file.
  plString FindString(plStringView sText, plStringView sName)
  {
    plStringBuilder sKey("%", sName, "{\"");
    const char* szStart = sText.FindSubString(sKey);
    if (szStart == nullptr)
      return {};
    szStart += sKey.GetElementCount();
    const char* szEnd = plStringView(szStart, sText.GetEndPointer()).FindSubString("\"");
    return szEnd != nullptr ? plString(plStringView(szStart, szEnd)) : plString();
  }

  /// Opens a document without a window, or takes the one that is open; out_bOwned says whether to close it after.
  plDocument* OpenHidden(plStringView sAbsolutePath, bool& out_bOwned)
  {
    out_bOwned = false;
    for (plDocumentManager* pManager : plDocumentManager::GetAllDocumentManagers())
    {
      if (plDocument* pOpen = pManager->GetDocumentByPath(sAbsolutePath))
        return pOpen;
    }

    const plDocumentTypeDescriptor* pDesc = nullptr;
    if (plDocumentManager::FindDocumentTypeFromPath(sAbsolutePath, false, pDesc).Failed())
      return nullptr;

    plDocument* pDocument = nullptr;
    if (pDesc->m_pManager->OpenDocument(pDesc->m_sDocumentTypeName, sAbsolutePath, pDocument, plDocumentFlags::None).Failed())
      return nullptr;

    out_bOwned = true;
    return pDocument;
  }

  void CloseIfOwned(plDocument* pDocument, bool bOwned)
  {
    if (pDocument != nullptr && bOwned)
      pDocument->GetDocumentManager()->CloseDocument(pDocument);
  }

  /// A material document's shader properties object (its parameters, e.g. LayerBaseTexture).
  const plDocumentObject* FindShaderProperties(plDocument* pMaterial)
  {
    const plDocumentObject* pRoot = pMaterial->GetObjectManager()->GetRootObject();
    for (const plDocumentObject* pProps : pRoot->GetChildren())
    {
      for (const plDocumentObject* pChild : pProps->GetChildren())
      {
        if (pChild->GetParentProperty() == "ShaderProperties")
          return pChild;
      }
    }
    return nullptr;
  }

  /// A new texture array asset document (array of slices, the given usage) at a path, saved and closed.
  plStatus CreateArray(plStringView sPath, plStringView sUsage, plString& out_sGuid)
  {
    const plDocumentTypeDescriptor* pDesc = nullptr;
    if (plDocumentManager::FindDocumentTypeFromPath(sPath, true, pDesc).Failed())
      return plStatus("Texture assets are not available.");

    plDocument* pDocument = nullptr;
    PL_SUCCEED_OR_RETURN(pDesc->m_pManager->CreateDocument(pDesc->m_sDocumentTypeName, sPath, pDocument, plDocumentFlags::None));

    plObjectAccessorBase* pAccessor = pDocument->GetObjectAccessor();
    const plDocumentObject* pProps = pDocument->GetObjectManager()->GetRootObject()->GetChildren()[0];

    pAccessor->StartTransaction("Terrain layers");
    pAccessor->SetValueByName(pProps, "IsArrayTexture", true).LogFailure();

    // every slice the same size, so images of any size can share the array
    if (const plAbstractProperty* pResolution = pProps->GetType()->FindPropertyByName("Resolution"))
    {
      plInt64 iValue = 0;
      if (plReflectionUtils::StringToEnumeration(pResolution->GetSpecificType(), "plTexture2DResolution::Fixed1024x1024", iValue))
        pAccessor->SetValueByName(pProps, "Resolution", iValue).LogFailure();
    }
    if (const plAbstractProperty* pUsage = pProps->GetType()->FindPropertyByName("Usage"))
    {
      plInt64 iValue = 0;
      if (plReflectionUtils::StringToEnumeration(pUsage->GetSpecificType(), plStringBuilder("plTexConvUsage::", sUsage), iValue))
        pAccessor->SetValueByName(pProps, "Usage", iValue).LogFailure();
    }
    pAccessor->FinishTransaction();

    const plStatus saved = pDocument->SaveDocument(true);
    out_sGuid = GuidString(pDocument->GetGuid());
    pDocument->GetDocumentManager()->CloseDocument(pDocument);
    plAssetCurator::GetSingleton()->NotifyOfFileChange(sPath);
    return saved;
  }

  /// Appends slices to a texture array asset until it has uiCount, then the image: returns the image's slice index.
  plStatus AppendSlice(plStringView sArrayAsset, plUInt32 uiCount, plStringView sFiller, plStringView sImage, plUInt32& out_uiSlice)
  {
    bool bOwned = false;
    plDocument* pDocument = OpenHidden(AssetPath(sArrayAsset), bOwned);
    if (pDocument == nullptr)
      return plStatus(plFmt("The texture array '{}' could not be opened.", sArrayAsset));

    plObjectAccessorBase* pAccessor = pDocument->GetObjectAccessor();
    const plDocumentObject* pProps = pDocument->GetObjectManager()->GetRootObject()->GetChildren()[0];

    plInt32 iCount = 0;
    pAccessor->GetCountByName(pProps, "ArraySlices", iCount).LogFailure();

    pAccessor->StartTransaction("Add terrain layer");
    for (plInt32 i = iCount; i < static_cast<plInt32>(uiCount); ++i)
      pAccessor->InsertValueByName(pProps, "ArraySlices", plString(sFiller), -1).LogFailure();
    pAccessor->InsertValueByName(pProps, "ArraySlices", plString(sImage), -1).LogFailure();
    pAccessor->FinishTransaction();

    out_uiSlice = plMath::Max<plUInt32>(uiCount, static_cast<plUInt32>(iCount));
    const plStatus saved = pDocument->SaveDocument(true);
    CloseIfOwned(pDocument, bOwned);
    return saved;
  }

  plUInt32 CountSlices(plStringView sArrayAsset)
  {
    plDynamicArray<plString> slices;
    const plString sText = ReadText(AssetPath(sArrayAsset));
    const char* szStart = sText.FindSubString("%ArraySlices");
    if (szStart == nullptr)
      return 0;
    const char* szOpen = plStringView(szStart, sText.GetView().GetEndPointer()).FindSubString("{");
    const char* szClose = szOpen != nullptr ? plStringView(szOpen, sText.GetView().GetEndPointer()).FindSubString("}") : nullptr;
    if (szOpen == nullptr || szClose == nullptr)
      return 0;

    plUInt32 uiCount = 0;
    for (const char* p = szOpen; p < szClose; ++p)
      uiCount += (*p == 's' && p + 1 < szClose && p[1] == '{') ? 1 : 0;
    return uiCount;
  }

  /// "Textures/Rock.png" -> "Textures/Rock_normal.png" when such a file exists next to it (any of the usual names).
  plString FindNormalMap(plStringView sImage)
  {
    plStringBuilder sAbsolute = sImage;
    if (!plEditorApp::GetSingleton()->MakeDataDirectoryRelativePathAbsolute(sAbsolute))
      return {};

    plStringBuilder sStem = sAbsolute;
    sStem.RemoveFileExtension();
    for (const char* szSuffix : {"_albedo", "_basecolor", "_base_color", "_diffuse", "_diff", "_color", "_col", "_d"})
    {
      if (sStem.EndsWith_NoCase(szSuffix))
      {
        sStem.Shrink(0, plStringUtils::GetStringElementCount(szSuffix));
        break;
      }
    }

    for (const char* szSuffix : {"_normal", "_nrm", "_norm", "_n"})
    {
      for (const char* szExt : {".png", ".tga", ".jpg", ".dds", ".tif"})
      {
        plStringBuilder sCandidate(sStem, szSuffix, szExt);
        if (plOSFile::ExistsFile(sCandidate))
        {
          plString sRelative = sCandidate;
          if (plEditorApp::GetSingleton()->MakePathDataDirectoryRelative(sRelative))
            return sRelative;
        }
      }
    }
    return {};
  }
} // namespace plTerrainEditMaterialDetail

bool plTerrainEditContext::IsMaterialInProject() const
{
  using namespace plTerrainEditMaterialDetail;

  const plString sPath = AssetPath(m_sLayerMaterial);
  if (sPath.IsEmpty() || plToolsProject::GetSingleton() == nullptr)
    return false;

  // the project's own files, not a package in its store
  plStringBuilder sProject = plToolsProject::GetSingleton()->GetProjectDirectory();
  plStringBuilder sPlugins(sProject, "/Plugins/");
  return sPath.StartsWith_NoCase(sProject) && !sPath.StartsWith_NoCase(sPlugins);
}

plStatus plTerrainEditContext::SetMaterial(plStringView sMaterial)
{
  if (!IsEditing() || m_Targets.IsEmpty())
    return plStatus("No terrain tiles to change.");

  plScene2Document* pScene2 = plDynamicCast<plScene2Document*>(m_pDocument);
  plPartitionEditing* pPartition = (pScene2 != nullptr && pScene2->IsPartitionMode()) ? pScene2->GetPartitionEditing() : nullptr;
  plObjectAccessorBase* pAccessor = m_pDocument->GetObjectAccessor();

  m_bOwnEdit = true;
  pAccessor->StartTransaction("Terrain Material");
  plUInt32 uiChanged = 0;
  for (const Target& target : m_Targets)
  {
    if (!target.m_sProblem.IsEmpty())
      continue;

    const plDocumentObject* pComponent = pPartition != nullptr ? pPartition->FindObject(target.m_Component) : m_pDocument->GetObjectManager()->GetObject(target.m_Component);
    if (pComponent != nullptr && pAccessor->SetValueByName(pComponent, "Material", plString(sMaterial)).Succeeded())
      ++uiChanged;
  }

  if (uiChanged > 0)
    pAccessor->FinishTransaction();
  else
    pAccessor->CancelTransaction();
  m_bOwnEdit = false;

  if (uiChanged == 0)
    return plStatus("No tile took the material.");

  m_pLayerSource.Clear();
  UpdateLayerSource();
  Notify();
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainEditContext::AddLayer(const plUuid& textureAsset, plUInt8& out_uiLayer)
{
  using namespace plTerrainEditMaterialDetail;

  if (!IsEditing() || m_Targets.IsEmpty())
    return plStatus("No terrain to add a layer to.");

  // the texture asset's image
  const plString sTexture = GuidString(textureAsset);
  const plString sImage = FindString(ReadText(AssetPath(sTexture)), "Input1");
  if (sImage.IsEmpty())
    return plStatus("The texture has no source image to use as a layer.");

  // a material of the terrain's own, with its arrays; the package's is copied the first time
  if (!IsMaterialInProject())
  {
    plStringBuilder sFolder = m_pDocument->GetDocumentPath();
    sFolder.RemoveFileExtension();
    sFolder.Append("_Terrain");
    if (plOSFile::CreateDirectoryStructure(sFolder).Failed())
      return plStatus(plFmt("Could not create '{}'.", sFolder));

    const plString sSource = AssetPath(m_sLayerMaterial);
    if (sSource.IsEmpty())
      return plStatus("The terrain has no material to start from.");

    // a copy of the material file under a new GUID: the copy of its document id is the only one in the file
    plStringBuilder sText = ReadText(sSource);
    const char* szId = sText.FindSubString("%DocumentID{u4{");
    if (szId == nullptr)
      return plStatus("The terrain material's file could not be read.");
    const char* szIdStart = szId + 15;
    const char* szIdEnd = plStringView(szIdStart, sText.GetView().GetEndPointer()).FindSubString("}");
    const plString sOldId(plStringView(szIdStart, szIdEnd));

    // written as DDL writes it: low half, then high half
    const plUuid newGuid = plUuid::MakeUuid();
    plUInt64 uiLow = 0, uiHigh = 0;
    newGuid.GetValues(uiLow, uiHigh);
    plStringBuilder sNewId;
    sNewId.SetFormat("{},{}", uiLow, uiHigh);
    sText.ReplaceAll(sOldId, sNewId);

    plStringBuilder sMaterialPath(sFolder, "/Terrain Layers.plMaterialAsset");
    for (plUInt32 i = 2; plOSFile::ExistsFile(sMaterialPath) && i < 100; ++i)
      sMaterialPath.SetFormat("{}/Terrain Layers {}.plMaterialAsset", sFolder, i);

    {
      plOSFile file;
      if (file.Open(sMaterialPath, plFileOpenMode::Write).Failed() || file.Write(sText.GetData(), sText.GetElementCount()).Failed())
        return plStatus(plFmt("Could not write '{}'.", sMaterialPath));
    }
    plAssetCurator::GetSingleton()->NotifyOfFileChange(sMaterialPath);
    plAssetCurator::GetSingleton()->MainThreadTick(false);

    // its texture arrays
    plStringBuilder sBasePath(sFolder, "/Terrain Layers Base Colour.plTextureAsset");
    plStringBuilder sNormalPath(sFolder, "/Terrain Layers Normal.plTextureAsset");
    plString sBaseGuid, sNormalGuid;
    PL_SUCCEED_OR_RETURN(CreateArray(sBasePath, "Color", sBaseGuid));
    PL_SUCCEED_OR_RETURN(CreateArray(sNormalPath, "NormalMap", sNormalGuid));
    plAssetCurator::GetSingleton()->MainThreadTick(false);

    bool bOwned = false;
    plDocument* pMaterial = OpenHidden(sMaterialPath, bOwned);
    if (pMaterial == nullptr)
      return plStatus("The terrain's new material could not be opened.");
    if (const plDocumentObject* pShader = FindShaderProperties(pMaterial))
    {
      plObjectAccessorBase* pAccessor = pMaterial->GetObjectAccessor();
      pAccessor->StartTransaction("Terrain layers");
      pAccessor->SetValueByName(pShader, "LayerBaseTexture", sBaseGuid).LogFailure();
      pAccessor->SetValueByName(pShader, "LayerNormalTexture", sNormalGuid).LogFailure();
      // no slot shows a texture yet
      plStringBuilder sSlot;
      for (plUInt32 i = 0; i < SlotCount; ++i)
      {
        sSlot.SetFormat("Material{}TextureIndex", i);
        pAccessor->SetValueByName(pShader, sSlot, plVec2I32(255, 255)).IgnoreResult();
      }
      pAccessor->FinishTransaction();
    }
    const plStatus saved = pMaterial->SaveDocument(true);
    const plString sMaterialGuid = GuidString(pMaterial->GetGuid());
    CloseIfOwned(pMaterial, bOwned);
    PL_SUCCEED_OR_RETURN(saved);

    PL_SUCCEED_OR_RETURN(SetMaterial(sMaterialGuid));
  }

  // the arrays the material names
  const plString sMaterialText = ReadText(AssetPath(m_sLayerMaterial));
  const plString sBaseArray = FindString(sMaterialText, "LayerBaseTexture");
  const plString sNormalArray = FindString(sMaterialText, "LayerNormalTexture");
  if (sBaseArray.IsEmpty())
    return plStatus("The terrain material has no base colour texture array.");

  // the next slot no layer uses: no texture, not the base, nothing painted
  plUInt8 uiSlot = 255;
  for (plUInt32 i = 0; i < SlotCount && uiSlot == 255; ++i)
  {
    const plUInt8 uiLayer = static_cast<plUInt8>(i);
    if (uiLayer != GetBaseLayer() && GetLayerInfo(uiLayer).m_sTexture.IsEmpty() && GetLayerShare(uiLayer) <= 0.0f)
      uiSlot = uiLayer;
  }
  if (uiSlot == 255)
    return plStatus("Every layer slot of the terrain material is in use.");

  // the slices: base colour, and the normal map at the same index
  const plUInt32 uiSlices = CountSlices(sBaseArray);
  plUInt32 uiSlice = 0;
  PL_SUCCEED_OR_RETURN(AppendSlice(sBaseArray, uiSlices, sImage, sImage, uiSlice));
  if (!sNormalArray.IsEmpty())
  {
    plString sNormal = FindNormalMap(sImage);
    if (sNormal.IsEmpty())
      sNormal = NeutralNormal;
    plUInt32 uiNormalSlice = 0;
    PL_SUCCEED_OR_RETURN(AppendSlice(sNormalArray, uiSlice, NeutralNormal, sNormal, uiNormalSlice));
  }

  // the slot shows the slice on the ground and on slopes
  bool bOwned = false;
  plDocument* pMaterial = OpenHidden(AssetPath(m_sLayerMaterial), bOwned);
  if (pMaterial == nullptr)
    return plStatus("The terrain material could not be opened.");
  if (const plDocumentObject* pShader = FindShaderProperties(pMaterial))
  {
    plObjectAccessorBase* pAccessor = pMaterial->GetObjectAccessor();
    plStringBuilder sSlot;
    sSlot.SetFormat("Material{}TextureIndex", uiSlot);
    pAccessor->StartTransaction("Add terrain layer");
    pAccessor->SetValueByName(pShader, sSlot, plVec2I32(static_cast<plInt32>(uiSlice), static_cast<plInt32>(uiSlice))).LogFailure();
    pAccessor->FinishTransaction();
  }
  const plStatus saved = pMaterial->SaveDocument(true);
  CloseIfOwned(pMaterial, bOwned);
  PL_SUCCEED_OR_RETURN(saved);

  // the layer list reads the material again
  m_pLayerSource.Clear();
  UpdateLayerSource();
  out_uiLayer = uiSlot;
  m_Settings.m_uiLayer = uiSlot;
  SetOp(plTerrainBrushOp::Paint);
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainEditContext::RemoveLayer(plUInt8 uiLayer)
{
  using namespace plTerrainEditMaterialDetail;

  if (!IsEditing() || m_bStroke)
    return plStatus("The terrain is busy.");

  const plUInt8 uiBase = GetBaseLayer();
  if (uiLayer == uiBase)
    return plStatus("The base layer cannot be deleted: it is what unpainted ground shows.");

  // the tiles: one stroke that gives the layer's weight to the base layer everywhere, so it undoes as one step
  m_bStroke = true;
  m_StrokeOp = plTerrainBrushOp::Erase;
  bool bAny = false;
  for (Target& target : m_Targets)
  {
    target.m_bTouched = false;
    target.m_StrokeRect = plTerrainDirtyRect();
    target.m_PreviewRect = plTerrainDirtyRect();
    if (target.m_pTile == nullptr || !target.m_sProblem.IsEmpty() || !target.m_pTile->m_Data.HasLayers())
      continue;

    plTerrainTileData& data = target.m_pTile->m_Data;
    const plTerrainTileData before = data;
    const plUInt32 uiLast = data.GetCellsPerSide();
    for (plUInt32 y = 0; y <= uiLast; ++y)
    {
      for (plUInt32 x = 0; x <= uiLast; ++x)
      {
        const plUInt64 uiOld = data.GetLayers(x, y);
        const plUInt64 uiNew = plTerrainReplaceLayer(uiOld, uiLayer, target.m_pTile->m_uiBaseLayer);
        if (uiNew != uiOld)
        {
          data.SetLayers(x, y, uiNew);
          target.m_StrokeRect.Add(x, y);
        }
      }
    }

    if (!target.m_StrokeRect.IsEmpty())
    {
      target.m_bTouched = true;
      target.m_Before = before;
      target.m_PreviewRect = target.m_StrokeRect;
      target.m_pTile->m_bDirty = true;
      bAny = true;
    }
  }
  EndStroke(false);

  // the slot, in the terrain's own material
  if (IsMaterialInProject())
  {
    bool bOwned = false;
    plDocument* pMaterial = OpenHidden(AssetPath(m_sLayerMaterial), bOwned);
    if (pMaterial != nullptr)
    {
      if (const plDocumentObject* pShader = FindShaderProperties(pMaterial))
      {
        plObjectAccessorBase* pAccessor = pMaterial->GetObjectAccessor();
        plStringBuilder sSlot;
        sSlot.SetFormat("Material{}TextureIndex", uiLayer);
        pAccessor->StartTransaction("Delete terrain layer");
        pAccessor->SetValueByName(pShader, sSlot, plVec2I32(255, 255)).LogFailure();
        pAccessor->FinishTransaction();
        pMaterial->SaveDocument(true).LogFailure();
      }
      CloseIfOwned(pMaterial, bOwned);
    }
    m_pLayerSource.Clear();
    UpdateLayerSource();
  }

  if (m_Settings.m_uiLayer == uiLayer)
    m_Settings.m_uiLayer = uiBase;
  Notify();
  return bAny || IsMaterialInProject() ? plStatus(PL_SUCCESS) : plStatus("The layer is not painted on these tiles, and the package material keeps its slot.");
}

plStatus plTerrainEditContext::OpenMaterial()
{
  const plString sPath = plTerrainEditMaterialDetail::AssetPath(m_sLayerMaterial);
  if (sPath.IsEmpty())
    return plStatus("The terrain has no material.");
  plEditorApp::GetSingleton()->OpenDocumentQueued(sPath);
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainEditContext::OpenLayerTexture(plUInt8 uiLayer)
{
  // the texture asset whose source image is the layer's
  plString sImage = GetLayerInfo(uiLayer).m_sTexture;
  if (sImage.IsEmpty())
    return plStatus("The layer has no texture.");
  plEditorApp::GetSingleton()->MakePathDataDirectoryRelative(sImage);

  plString sFound;
  {
    plAssetCurator::plLockedSubAssetTable all = plAssetCurator::GetSingleton()->GetKnownSubAssets();
    for (auto it = all->GetIterator(); it.IsValid() && sFound.IsEmpty(); ++it)
    {
      const plSubAsset& asset = it.Value();
      if (!asset.m_bMainAsset || asset.m_pAssetInfo->m_Info == nullptr)
        continue;
      if (!asset.m_pAssetInfo->m_Path.GetAbsolutePath().EndsWith_NoCase(".plTextureAsset"))
        continue;
      if (asset.m_pAssetInfo->m_Info->m_TransformDependencies.Contains(sImage))
        sFound = asset.m_pAssetInfo->m_Path.GetAbsolutePath();
    }
  }

  if (sFound.IsEmpty())
    return plStatus("No texture asset uses the layer's image.");
  plEditorApp::GetSingleton()->OpenDocumentQueued(sFound);
  return plStatus(PL_SUCCESS);
}
