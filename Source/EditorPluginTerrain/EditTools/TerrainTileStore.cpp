#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorEngineProcessFramework/EngineProcess/EngineProcessMessages.h>
#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorFramework/Assets/AssetDocumentManager.h>
#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorPluginTerrain/EditTools/TerrainTileStore.h>
#include <Foundation/IO/OSFile.h>
#include <Foundation/Strings/PathUtils.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <Texture/Image/Image.h>
#include <ToolsFoundation/Document/DocumentManager.h>
#include <ToolsFoundation/Object/ObjectAccessorBase.h>

PL_IMPLEMENT_SINGLETON(plTerrainTileStore);

namespace
{
  constexpr plStringView s_sHeightSuffix = "_Height.dds";
  constexpr plStringView s_sLayersSuffix = "_Layers.dds";

  /// What the component reads its tile from; a tile without unsaved edits is read again when this changes.
  plString GetSourceKey(const plDocumentObject* pComponent)
  {
    const plIReflectedTypeAccessor& acc = pComponent->GetTypeAccessor();
    plStringBuilder s;
    s.SetFormat("{}|{}|{}|{}|{}|{}|{}", acc.GetValue("Resolution").ConvertTo<plString>(), acc.GetValue("HeightImage").ConvertTo<plString>(), acc.GetValue("LayerMap").ConvertTo<plString>(),
      acc.GetValue("HeightImageOffset").ConvertTo<plString>(), acc.GetValue("HeightImageSize").ConvertTo<plString>(), acc.GetValue("HeightScale").ConvertTo<plString>(), acc.GetValue("BaseMaterialIndex").ConvertTo<plString>());
    return s;
  }

  plHashTable<plUuid, plString> s_SourceKeys;

  /// The transformed image data of an asset, as the engine reads it.
  plResult LoadAssetImage(plStringView sAsset, plImage& out_image, plString& out_sProblem)
  {
    plStringBuilder sOutput;
    plUuid guid;
    {
      auto pSubAsset = plAssetCurator::GetSingleton()->FindSubAsset(sAsset);
      if (!pSubAsset)
      {
        out_sProblem = "its image is not an asset";
        return PL_FAILURE;
      }

      guid = pSubAsset->m_Data.m_Guid;
      sOutput = pSubAsset->m_pAssetInfo->GetManager()->GetAbsoluteOutputFileName(pSubAsset->m_pAssetInfo->m_pDocumentTypeDescriptor, pSubAsset->m_pAssetInfo->m_Path.GetAbsolutePath(), "");
    }

    if (!plOSFile::ExistsFile(sOutput))
      plAssetCurator::GetSingleton()->TransformAsset(guid, plTransformFlags::TriggeredManually);

    if (plTerrainTileData::LoadImageFile(sOutput, out_image).Failed())
    {
      out_sProblem = "its image cannot be read (is the asset transformed?)";
      return PL_FAILURE;
    }

    return PL_SUCCESS;
  }

  plString MakeTileName(const plDocumentObject* pComponent)
  {
    plStringBuilder sName;
    if (pComponent->GetParent() != nullptr)
      sName = pComponent->GetParent()->GetTypeAccessor().GetValue("Name").ConvertTo<plString>();

    // file-safe: letters, digits, '-' and '_'
    plStringBuilder sSafe;
    for (auto it = sName.GetIteratorFront(); it.IsValid(); ++it)
    {
      const plUInt32 c = it.GetCharacter();
      const bool bOk = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
      sSafe.Append(bOk ? c : '_');
    }
    if (sSafe.IsEmpty())
      sSafe = "Tile";

    plStringBuilder sGuid;
    plConversionUtils::ToString(pComponent->GetGuid(), sGuid);
    sGuid.Trim("{ }");
    if (sGuid.GetCharacterCount() > 8)
      sGuid.Shrink(0, sGuid.GetCharacterCount() - 8);
    sSafe.AppendFormat("_{}", sGuid);
    return sSafe;
  }

  plString GuidToString(const plUuid& guid)
  {
    plStringBuilder s;
    plConversionUtils::ToString(guid, s);
    return s;
  }

  bool IsTexelCentred(const plDocumentObject* pComponent, plUInt32 uiCells)
  {
    plVec2 vOffset, vSize;
    plTerrainTileData::GetTexelCenteredRect(uiCells, vOffset, vSize);
    const plVec2 vHave = pComponent->GetTypeAccessor().GetValue("HeightImageOffset").ConvertTo<plVec2>();
    const plVec2 vHaveSize = pComponent->GetTypeAccessor().GetValue("HeightImageSize").ConvertTo<plVec2>();
    return vHave.IsEqual(vOffset, 1e-6f) && vHaveSize.IsEqual(vSize, 1e-6f);
  }
} // namespace

plTerrainTileStore::plTerrainTileStore()
  : m_SingletonRegistrar(this)
{
  plDocument::s_EventsAny.AddEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentEventHandler, this));
  plDocumentManager::s_Events.AddEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentManagerEventHandler, this));
}

plTerrainTileStore::~plTerrainTileStore()
{
  plDocumentManager::s_Events.RemoveEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentManagerEventHandler, this));
  plDocument::s_EventsAny.RemoveEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentEventHandler, this));
  s_SourceKeys.Clear();
}

plSharedPtr<plTerrainTileStore::Tile> plTerrainTileStore::FindTile(const plUuid& component) const
{
  const plSharedPtr<Tile>* pTile = m_Tiles.GetValue(component);
  return pTile != nullptr ? *pTile : plSharedPtr<Tile>();
}

plSharedPtr<plTerrainTileStore::Tile> plTerrainTileStore::GetTile(plGameObjectDocument* pScene, const plDocument* pOwner, const plDocumentObject* pComponent, plString& out_sProblem)
{
  out_sProblem.Clear();

  const plString sKey = GetSourceKey(pComponent);

  if (plSharedPtr<Tile>* pExisting = m_Tiles.GetValue(pComponent->GetGuid()))
  {
    Tile& tile = **pExisting;
    tile.m_pOwner = pOwner;
    tile.m_pScene = pScene;

    const plString* pKey = s_SourceKeys.GetValue(pComponent->GetGuid());
    if (pKey != nullptr && *pKey == sKey)
      return *pExisting;

    // the references changed: undo of a first edit, or edits elsewhere. Unsaved data stays, the rest is read again.
    s_SourceKeys[pComponent->GetGuid()] = sKey;
    const plUInt32 uiCells = pComponent->GetTypeAccessor().GetValue("Resolution").ConvertTo<plUInt32>();
    if (tile.m_bDirty && tile.m_Data.GetCellsPerSide() == uiCells)
    {
      tile.m_sHeightImage = pComponent->GetTypeAccessor().GetValue("HeightImage").ConvertTo<plString>();
      tile.m_sLayerImage = pComponent->GetTypeAccessor().GetValue("LayerMap").ConvertTo<plString>();
      tile.m_fHeightScale = pComponent->GetTypeAccessor().GetValue("HeightScale").ConvertTo<float>();
      tile.m_uiBaseLayer = pComponent->GetTypeAccessor().GetValue("BaseMaterialIndex").ConvertTo<plUInt8>();
      return *pExisting;
    }

    if (ReadTile(tile, pComponent, out_sProblem).Failed())
    {
      m_Tiles.Remove(pComponent->GetGuid());
      return nullptr;
    }

    tile.m_bDirty = false;
    tile.m_bPreviewed = false;
    return *pExisting;
  }

  plSharedPtr<Tile> pTile = PL_DEFAULT_NEW(Tile);
  pTile->m_Component = pComponent->GetGuid();
  pTile->m_Object = pComponent->GetParent() != nullptr ? pComponent->GetParent()->GetGuid() : plUuid();
  pTile->m_pOwner = pOwner;
  pTile->m_pScene = pScene;

  if (ReadTile(*pTile, pComponent, out_sProblem).Failed())
    return nullptr;

  m_Tiles[pTile->m_Component] = pTile;
  s_SourceKeys[pTile->m_Component] = sKey;
  return pTile;
}

plStatus plTerrainTileStore::ReadTile(Tile& ref_tile, const plDocumentObject* pComponent, plString& out_sProblem)
{
  const plIReflectedTypeAccessor& acc = pComponent->GetTypeAccessor();

  const plUInt32 uiCells = acc.GetValue("Resolution").ConvertTo<plUInt32>();
  if (uiCells < 2 || uiCells > 4096)
  {
    out_sProblem = "its resolution is unknown";
    return plStatus(out_sProblem.GetView());
  }

  ref_tile.m_sHeightImage = acc.GetValue("HeightImage").ConvertTo<plString>();
  ref_tile.m_sLayerImage = acc.GetValue("LayerMap").ConvertTo<plString>();
  ref_tile.m_fHeightScale = acc.GetValue("HeightScale").ConvertTo<float>();
  ref_tile.m_uiBaseLayer = acc.GetValue("BaseMaterialIndex").ConvertTo<plUInt8>();
  const plVec2 vOffset = acc.GetValue("HeightImageOffset").ConvertTo<plVec2>();
  const plVec2 vSize = acc.GetValue("HeightImageSize").ConvertTo<plVec2>();

  ref_tile.m_Data.Reset(uiCells);

  // the engine reads no heights without a positive scale either
  if (!ref_tile.m_sHeightImage.IsEmpty() && ref_tile.m_fHeightScale > 0.0f)
  {
    plImage image;
    if (LoadAssetImage(ref_tile.m_sHeightImage, image, out_sProblem).Failed())
    {
      out_sProblem = plStringBuilder("height image: ", out_sProblem);
      return plStatus(out_sProblem.GetView());
    }
    ref_tile.m_Data.ReadHeights(image, vOffset, vSize, ref_tile.m_fHeightScale);
  }

  if (!ref_tile.m_sLayerImage.IsEmpty())
  {
    plImage image;
    if (LoadAssetImage(ref_tile.m_sLayerImage, image, out_sProblem).Failed())
    {
      out_sProblem = plStringBuilder("layer map: ", out_sProblem);
      return plStatus(out_sProblem.GetView());
    }
    ref_tile.m_Data.ReadLayers(image, vOffset, vSize);
  }

  return plStatus(PL_SUCCESS);
}

bool plTerrainTileStore::ApplyRegion(const plUuid& component, const plTerrainTileRegion& region)
{
  plSharedPtr<Tile> pTile = FindTile(component);
  if (pTile == nullptr)
    return false;

  if (region.Apply(pTile->m_Data).Failed())
    return false;

  pTile->m_bDirty = true;

  // a region that took the layers away (undo of the first paint) changes the whole tile
  if (!region.HasLayers())
    pTile->m_bPreviewed = false;

  SendPreview(*pTile, region.GetRect());
  return true;
}

void plTerrainTileStore::SendPreview(Tile& ref_tile, const plTerrainDirtyRect& rect)
{
  if (ref_tile.m_pScene == nullptr)
    return;

  plTerrainTilePreviewMsg preview;
  preview.m_Component = ref_tile.m_Component;

  if (!ref_tile.m_bPreviewed)
    preview.m_Region.CaptureAll(ref_tile.m_Data, ref_tile.m_uiBaseLayer);
  else if (!rect.IsEmpty())
    preview.m_Region.Capture(ref_tile.m_Data, rect, ref_tile.m_uiBaseLayer);
  else
    return;

  plDataBuffer buffer;
  preview.ToBuffer(buffer);

  plSimpleDocumentConfigMsgToEngine msg;
  msg.m_sWhatToDo = plTerrainTilePreviewMsg::s_szWhatToDo;
  msg.m_PayloadValue = buffer;

  if (ref_tile.m_pScene->SendMessageToEngine(&msg))
    ref_tile.m_bPreviewed = true;
}

void plTerrainTileStore::SendAllPreviews(plGameObjectDocument* pScene)
{
  for (auto it = m_Tiles.GetIterator(); it.IsValid(); ++it)
  {
    Tile& tile = *it.Value();
    if (tile.m_pScene != pScene || !tile.m_bDirty)
      continue;

    tile.m_bPreviewed = false;
    SendPreview(tile, plTerrainDirtyRect());
  }
}

plUInt32 plTerrainTileStore::GetUnsavedCount(const plGameObjectDocument* pScene) const
{
  plUInt32 uiCount = 0;
  for (auto it = m_Tiles.GetIterator(); it.IsValid(); ++it)
  {
    if (it.Value()->m_pScene == pScene && it.Value()->m_bDirty)
      ++uiCount;
  }
  return uiCount;
}

plString plTerrainTileStore::GetTileFolder(const plDocument* pScene)
{
  plStringBuilder sFolder = pScene->GetDocumentPath();
  const plStringBuilder sName = sFolder.GetFileName();
  sFolder.PathParentDirectory();
  sFolder.AppendFormat("{}_Terrain", sName);
  return sFolder;
}

bool plTerrainTileStore::IsToolFile(plStringView sFile)
{
  plStringBuilder sPath = sFile;
  sPath.MakeCleanPath();
  return sPath.FindSubString_NoCase("_Terrain/") != nullptr && (sPath.EndsWith_NoCase(s_sHeightSuffix) || sPath.EndsWith_NoCase(s_sLayersSuffix));
}

plString plTerrainTileStore::GetImageInputFile(plStringView sAssetGuid)
{
  if (sAssetGuid.IsEmpty())
    return {};

  auto pSubAsset = plAssetCurator::GetSingleton()->FindSubAsset(sAssetGuid);
  if (!pSubAsset || pSubAsset->m_pAssetInfo == nullptr || pSubAsset->m_pAssetInfo->m_Info == nullptr)
    return {};

  // an image data asset is made from one image file
  for (const plString& sDependency : pSubAsset->m_pAssetInfo->m_Info->m_TransformDependencies)
  {
    if (plConversionUtils::IsStringUuid(sDependency))
      continue;

    plStringBuilder sPath = sDependency;
    if (!sPath.IsAbsolutePath())
      plEditorApp::GetSingleton()->MakeDataDirectoryRelativePathAbsolute(sPath);
    sPath.MakeCleanPath();
    return sPath;
  }

  return {};
}

plStatus plTerrainTileStore::CreateImageDataAsset(plStringView sDdsFile, plString& out_sAssetGuid)
{
  plStringBuilder sAsset = sDdsFile;
  sAsset.ChangeFileExtension("plImageDataAsset");

  plStringBuilder sInput = sDdsFile;
  if (!plEditorApp::GetSingleton()->MakePathDataDirectoryRelative(sInput))
    return plStatus(plFmt("'{}' is not in a data directory of the project", sDdsFile));

  // an asset that exists already keeps its GUID
  if (plOSFile::ExistsFile(sAsset))
  {
    plAssetCurator::GetSingleton()->NotifyOfFileChange(sAsset);
    if (auto pSubAsset = plAssetCurator::GetSingleton()->FindSubAsset(sAsset))
    {
      out_sAssetGuid = GuidToString(pSubAsset->m_Data.m_Guid);
      return plStatus(PL_SUCCESS);
    }
  }

  plDocument* pDocument = plOSFile::ExistsFile(sAsset) ? plEditorApp::GetSingleton()->OpenDocument(sAsset, plDocumentFlags::None) : plEditorApp::GetSingleton()->CreateDocument(sAsset, plDocumentFlags::None);
  if (pDocument == nullptr)
    return plStatus(plFmt("Could not create the image data asset '{}'", sAsset));

  const plDocumentObject* pProperties = pDocument->GetObjectManager()->GetRootObject()->GetChildren().IsEmpty() ? nullptr : pDocument->GetObjectManager()->GetRootObject()->GetChildren()[0];
  if (pProperties == nullptr)
  {
    pDocument->GetDocumentManager()->CloseDocument(pDocument);
    return plStatus(plFmt("The image data asset '{}' has no properties", sAsset));
  }

  plObjectAccessorBase* pAccessor = pDocument->GetObjectAccessor();
  pAccessor->StartTransaction("Terrain Tile");
  const plStatus set = pAccessor->SetValueByName(pProperties, "Input", sInput.GetView());
  pAccessor->FinishTransaction();

  const plUuid guid = pDocument->GetGuid();
  const plStatus saved = pDocument->SaveDocument();
  pDocument->GetDocumentManager()->CloseDocument(pDocument);
  plAssetCurator::GetSingleton()->NotifyOfFileChange(sAsset);

  PL_SUCCEED_OR_RETURN(set);
  PL_SUCCEED_OR_RETURN(saved);

  out_sAssetGuid = GuidToString(guid);
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainTileStore::Adopt(Tile& ref_tile, plObjectAccessorBase* pAccessor, const plDocumentObject* pComponent)
{
  const plUInt32 uiCells = ref_tile.m_Data.GetCellsPerSide();
  const bool bCentred = IsTexelCentred(pComponent, uiCells);
  const bool bHeightOwned = bCentred && ref_tile.m_fHeightScale > 0.0f && IsToolFile(GetImageInputFile(ref_tile.m_sHeightImage));

  // moving the heights to texel-centred files moves the layer map too, which is read over the same rectangle
  const bool bLayersOwned = !ref_tile.m_Data.HasLayers() || (bHeightOwned && IsToolFile(GetImageInputFile(ref_tile.m_sLayerImage)));

  if (bHeightOwned && bLayersOwned)
    return plStatus(PL_SUCCESS);

  const plString sFolder = GetTileFolder(ref_tile.m_pScene != nullptr ? static_cast<const plDocument*>(ref_tile.m_pScene) : ref_tile.m_pOwner);
  if (plOSFile::CreateDirectoryStructure(sFolder).Failed())
    return plStatus(plFmt("Could not create the folder '{}'", sFolder));

  const plString sName = MakeTileName(pComponent);

  if (!bHeightOwned)
  {
    if (ref_tile.m_fHeightScale <= 0.0f)
    {
      ref_tile.m_fHeightScale = 1.0f;
      PL_SUCCEED_OR_RETURN(pAccessor->SetValueByName(pComponent, "HeightScale", ref_tile.m_fHeightScale));
    }

    plStringBuilder sFile(sFolder, "/", sName, s_sHeightSuffix);
    plImage image;
    ref_tile.m_Data.WriteHeights(image, ref_tile.m_fHeightScale);
    if (image.SaveTo(sFile).Failed())
      return plStatus(plFmt("Could not write '{}'", sFile));

    plString sGuid;
    PL_SUCCEED_OR_RETURN(CreateImageDataAsset(sFile, sGuid));
    ref_tile.m_sHeightImage = sGuid;
    PL_SUCCEED_OR_RETURN(pAccessor->SetValueByName(pComponent, "HeightImage", sGuid.GetView()));

    plVec2 vOffset, vSize;
    plTerrainTileData::GetTexelCenteredRect(uiCells, vOffset, vSize);
    PL_SUCCEED_OR_RETURN(pAccessor->SetValueByName(pComponent, "HeightImageOffset", vOffset));
    PL_SUCCEED_OR_RETURN(pAccessor->SetValueByName(pComponent, "HeightImageSize", vSize));
  }

  if (!bLayersOwned)
  {
    plStringBuilder sFile(sFolder, "/", sName, s_sLayersSuffix);
    plImage image;
    ref_tile.m_Data.WriteLayers(image);
    if (image.SaveTo(sFile).Failed())
      return plStatus(plFmt("Could not write '{}'", sFile));

    plString sGuid;
    PL_SUCCEED_OR_RETURN(CreateImageDataAsset(sFile, sGuid));
    ref_tile.m_sLayerImage = sGuid;
    PL_SUCCEED_OR_RETURN(pAccessor->SetValueByName(pComponent, "LayerMap", sGuid.GetView()));
  }

  // the component reads what the store holds; only the next save writes newer edits
  s_SourceKeys[pComponent->GetGuid()] = GetSourceKey(pComponent);
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainTileStore::SaveTiles(const plDocument* pOwner)
{
  plStatus result(PL_SUCCESS);

  for (auto it = m_Tiles.GetIterator(); it.IsValid(); ++it)
  {
    Tile& tile = *it.Value();
    if (tile.m_pOwner != pOwner || !tile.m_bDirty)
      continue;

    struct Output
    {
      plString m_sAsset;
      bool m_bLayers;
    };

    const Output outputs[] = {{tile.m_sHeightImage, false}, {tile.m_sLayerImage, true}};
    bool bWritten = true;

    for (const Output& output : outputs)
    {
      if (output.m_bLayers && !tile.m_Data.HasLayers())
        continue;

      const plString sFile = GetImageInputFile(output.m_sAsset);
      if (!IsToolFile(sFile))
      {
        // a tile edited before its files were made (or after an undo took them away) is written by its next edit
        plLog::Warning("Terrain tile of '{}' has edits that are not on its own files yet; edit it again to write them.", GuidToString(tile.m_Object));
        bWritten = false;
        continue;
      }

      plImage image;
      if (output.m_bLayers)
        tile.m_Data.WriteLayers(image);
      else
        tile.m_Data.WriteHeights(image, tile.m_fHeightScale);

      if (image.SaveTo(sFile).Failed())
      {
        result = plStatus(plFmt("Could not write '{}'", sFile));
        bWritten = false;
        continue;
      }

      plAssetCurator::GetSingleton()->NotifyOfFileChange(sFile);

      plUuid guid;
      {
        auto pSubAsset = plAssetCurator::GetSingleton()->FindSubAsset(output.m_sAsset);
        if (pSubAsset)
          guid = pSubAsset->m_Data.m_Guid;
      }

      // the engine reloads the image; it keeps baking from the preview, which holds the same data
      if (guid.IsValid())
        plAssetCurator::GetSingleton()->TransformAsset(guid, plTransformFlags::TriggeredManually | plTransformFlags::ForceTransform);
    }

    if (bWritten)
      tile.m_bDirty = false;
  }

  return result;
}

void plTerrainTileStore::DocumentEventHandler(const plDocumentEvent& e)
{
  if (e.m_Type != plDocumentEvent::Type::DocumentSaved)
    return;

  const plStatus status = SaveTiles(e.m_pDocument);
  if (status.Failed())
    plLog::Error("Terrain tiles were not saved: {}", status.m_sMessage);
}

void plTerrainTileStore::DocumentManagerEventHandler(const plDocumentManager::Event& e)
{
  if (e.m_Type != plDocumentManager::Event::Type::DocumentClosing)
    return;

  plHybridArray<plUuid, 16> remove;
  for (auto it = m_Tiles.GetIterator(); it.IsValid(); ++it)
  {
    if (it.Value()->m_pOwner == e.m_pDocument || it.Value()->m_pScene == e.m_pDocument)
      remove.PushBack(it.Key());
  }

  for (const plUuid& guid : remove)
  {
    m_Tiles.Remove(guid);
    s_SourceKeys.Remove(guid);
  }
}
