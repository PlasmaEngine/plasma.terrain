#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorEngineProcessFramework/EngineProcess/EngineProcessMessages.h>
#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorFramework/Assets/AssetDocumentManager.h>
#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorPluginTerrain/EditTools/TerrainTileSave.h>
#include <EditorPluginTerrain/EditTools/TerrainTileStore.h>
#include <Foundation/Containers/HashSet.h>
#include <Foundation/IO/FileSystem/DeferredFileWriter.h>
#include <Foundation/IO/OSFile.h>
#include <Foundation/Strings/PathUtils.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <Texture/Image/Formats/ImageFileFormat.h>
#include <Texture/Image/Image.h>
#if __has_include(<ToolsFoundation/Document/DocumentSaveDependencies.h>)
#  include <ToolsFoundation/Document/DocumentSaveDependencies.h>
#endif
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

  plStatus WriteTileImage(plStringView sFile, const plImage& image)
  {
    const plImageFileFormat* pWriter = plImageFileFormat::GetWriterFormat("dds");
    if (pWriter == nullptr || !image.IsValid())
      return plStatus("Terrain requires a valid image and the DDS writer.");

    plDeferredFileWriter file;
    file.SetOutput(sFile);
    if (pWriter->WriteImage(file, image, "dds").Failed())
    {
      file.Discard();
      return plStatus(plFmt("Could not encode terrain image '{}'.", sFile));
    }
    if (file.CloseAtomically().Failed())
      return plStatus(plFmt("Could not write terrain image '{}'.", sFile));
    return plStatus(PL_SUCCESS);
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
#if __has_include(<ToolsFoundation/Document/DocumentSaveDependencies.h>)
  plDocumentSaveDependencies::s_Collect.AddEventHandler(plMakeDelegate(&plTerrainTileStore::CollectSaveDependencies, this));
#else
  plDocument::s_EventsAny.AddEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentEventHandler, this));
#endif
  plDocumentManager::s_Events.AddEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentManagerEventHandler, this));
}

plTerrainTileStore::~plTerrainTileStore()
{
  plDocumentManager::s_Events.RemoveEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentManagerEventHandler, this));
#if __has_include(<ToolsFoundation/Document/DocumentSaveDependencies.h>)
  plDocumentSaveDependencies::s_Collect.RemoveEventHandler(plMakeDelegate(&plTerrainTileStore::CollectSaveDependencies, this));
#else
  plDocument::s_EventsAny.RemoveEventHandler(plMakeDelegate(&plTerrainTileStore::DocumentEventHandler, this));
#endif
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

    if (tile.m_bDirty && tile.m_Data.ComputeHash() != tile.m_uiSourceHash)
    {
      s_SourceKeys.Remove(pComponent->GetGuid());
      out_sProblem = "save or undo the pending terrain edits before changing resolution";
      return nullptr;
    }

    if (ReadTile(tile, pComponent, out_sProblem).Failed())
    {
      m_Tiles.Remove(pComponent->GetGuid());
      return nullptr;
    }

    tile.m_uiSourceHash = tile.m_Data.ComputeHash();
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

  pTile->m_uiSourceHash = pTile->m_Data.ComputeHash();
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
  if (set.Failed())
  {
    pAccessor->CancelTransaction();
    pDocument->GetDocumentManager()->CloseDocument(pDocument);
    return set;
  }
  pAccessor->FinishTransaction();

  const plUuid guid = pDocument->GetGuid();
  const plStatus saved = pDocument->SaveDocument();
  pDocument->GetDocumentManager()->CloseDocument(pDocument);
  PL_SUCCEED_OR_RETURN(saved);
  plAssetCurator::GetSingleton()->NotifyOfFileChange(sAsset);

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
    PL_SUCCEED_OR_RETURN(WriteTileImage(sFile, image));

    plString sGuid;
    PL_SUCCEED_OR_RETURN(CreateImageDataAsset(sFile, sGuid));
    PL_SUCCEED_OR_RETURN(pAccessor->SetValueByName(pComponent, "HeightImage", sGuid.GetView()));
    ref_tile.m_sHeightImage = sGuid;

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
    PL_SUCCEED_OR_RETURN(WriteTileImage(sFile, image));

    plString sGuid;
    PL_SUCCEED_OR_RETURN(CreateImageDataAsset(sFile, sGuid));
    PL_SUCCEED_OR_RETURN(pAccessor->SetValueByName(pComponent, "LayerMap", sGuid.GetView()));
    ref_tile.m_sLayerImage = sGuid;
  }

  // the component reads what the store holds; only the next save writes newer edits
  s_SourceKeys[pComponent->GetGuid()] = GetSourceKey(pComponent);
  return plStatus(PL_SUCCESS);
}

namespace
{
  struct SavedTile
  {
    plSharedPtr<plTerrainTileStore::Tile> m_pTile;
    plTerrainTileData m_Data;
    float m_fHeightScale = 1;
    plString m_sHeightAsset;
    plString m_sLayerAsset;
  };

  struct TileOutput
  {
    plUInt32 m_uiTile = 0;
    bool m_bLayers = false;
    bool m_bHadFile = false;
    bool m_bKeepBackup = false;
    plUuid m_Asset;
    plString m_sPath;
    plString m_sStage;
    plString m_sBackup;
  };

  // Capture only dirty tiles, once per document revision. Neither an undo nor
  // another brush stroke can change what an outstanding save will write.
  struct TileBatch : public plRefCounted
  {
    plDynamicArray<SavedTile> m_Tiles;
    plDynamicArray<TileOutput> m_Outputs;
    plHashSet<plString> m_OutputPaths;

    ~TileBatch()
    {
      for (const TileOutput& output : m_Outputs)
      {
        if (!output.m_sStage.IsEmpty())
          plOSFile::DeleteFile(output.m_sStage).IgnoreResult();
        if (!output.m_bKeepBackup && !output.m_sBackup.IsEmpty())
          plOSFile::DeleteFile(output.m_sBackup).IgnoreResult();
      }
    }

    plStatus Capture(const plDocument* pOwner, const plHashTable<plUuid, plSharedPtr<plTerrainTileStore::Tile>>& tiles)
    {
      for (auto it = tiles.GetIterator(); it.IsValid(); ++it)
      {
        const auto& tile = *it.Value();
        if (tile.m_pOwner != pOwner || !tile.m_bDirty)
          continue;

        const auto* component = pOwner->GetObjectManager()->GetObject(tile.m_Component);
        if (component != nullptr)
        {
          const auto& source = component->GetTypeAccessor();
          if (source.GetValue("Resolution").ConvertTo<plUInt32>() != tile.m_Data.GetCellsPerSide())
            return plStatus("Restore the edited terrain resolution and save the pending tile before resizing.");
          if (source.GetValue("HeightImage").ConvertTo<plString>() != tile.m_sHeightImage ||
              (tile.m_Data.HasLayers() && source.GetValue("LayerMap").ConvertTo<plString>() != tile.m_sLayerImage))
            return plStatus("Terrain source references changed. Reopen the terrain tool to refresh them before saving.");
        }

        const plString sHeight = plTerrainTileStore::GetImageInputFile(tile.m_sHeightImage);
        if (!plTerrainTileStore::IsToolFile(sHeight) && tile.m_Data.ComputeHash() == tile.m_uiSourceHash)
          continue; // undo of the first adoption restored the original image

        if (!plMath::IsFinite(tile.m_fHeightScale) || tile.m_fHeightScale <= 0.0f)
          return plStatus("Set a positive terrain height scale before saving the edited tile.");

        const plUInt32 index = m_Tiles.GetCount();
        PL_SUCCEED_OR_RETURN(AddOutput(index, tile.m_sHeightImage, sHeight, false));
        if (tile.m_Data.HasLayers())
          PL_SUCCEED_OR_RETURN(AddOutput(index, tile.m_sLayerImage, plTerrainTileStore::GetImageInputFile(tile.m_sLayerImage), true));

        auto& snapshot = m_Tiles.ExpandAndGetRef();
        snapshot.m_pTile = it.Value();
        snapshot.m_Data = tile.m_Data;
        snapshot.m_sHeightAsset = tile.m_sHeightImage;
        snapshot.m_sLayerAsset = tile.m_sLayerImage;
        snapshot.m_fHeightScale = tile.m_fHeightScale;
      }
      return plStatus(PL_SUCCESS);
    }

    plStatus AddOutput(plUInt32 index, plStringView sAsset, const plString& sFile, bool bLayers)
    {
      if (!sFile.IsAbsolutePath() || !plTerrainTileStore::IsToolFile(sFile) || !sFile.EndsWith_NoCase(bLayers ? s_sLayersSuffix : s_sHeightSuffix))
        return plStatus(plFmt("The edited terrain {} has no writable tile source. Assign a terrain image or undo the edit and retry.", bLayers ? "layer map" : "height map"));

      plStringBuilder path = sFile;
      path.MakeCleanPath();
      path.ToLower();
      if (m_OutputPaths.Insert(path.GetView()))
        return plStatus(plFmt("Two edited tiles target '{}'. Give each tile its own source.", sFile));

      auto asset = plAssetCurator::GetSingleton()->FindSubAsset(sAsset);
      if (!asset || !asset->m_Data.m_Guid.IsValid())
        return plStatus(plFmt("Could not find the terrain image asset for '{}'.", sFile));

      auto& output = m_Outputs.ExpandAndGetRef();
      output.m_uiTile = index;
      output.m_bLayers = bLayers;
      output.m_Asset = asset->m_Data.m_Guid;
      output.m_sPath = sFile;
      return plStatus(PL_SUCCESS);
    }

    plUInt32 Count() const { return m_Outputs.GetCount(); }

    plStatus Stage()
    {
      for (TileOutput& output : m_Outputs)
      {
        const auto& snapshot = m_Tiles[output.m_uiTile];
        const plString id = GuidToString(plUuid::MakeUuid());
        output.m_sStage = plStringBuilder(output.m_sPath, ".", id, ".stage");
        output.m_sBackup = plStringBuilder(output.m_sPath, ".", id, ".rollback");

        plImage image;
        if (output.m_bLayers)
          snapshot.m_Data.WriteLayers(image);
        else
          snapshot.m_Data.WriteHeights(image, snapshot.m_fHeightScale);

        PL_SUCCEED_OR_RETURN(WriteTileImage(output.m_sStage, image));
        output.m_bHadFile = plOSFile::ExistsFile(output.m_sPath);
        if (output.m_bHadFile && plOSFile::CopyFile(output.m_sPath, output.m_sBackup).Failed())
          return plStatus(plFmt("Could not preserve the previous terrain file '{}'.", output.m_sPath));
      }
      return plStatus(PL_SUCCESS);
    }

    plStatus Replace(plUInt32 i)
    {
      const auto& output = m_Outputs[i];
      if (plOSFile::AtomicReplaceFile(output.m_sStage, output.m_sPath).Failed())
        return plStatus(plFmt("Could not replace terrain file '{}'.", output.m_sPath));
      return plStatus(PL_SUCCESS);
    }

    plStatus Transform(plUInt32 i)
    {
      const auto& output = m_Outputs[i];
      auto* curator = plAssetCurator::GetSingleton();
      curator->NotifyOfFileChange(output.m_sPath);
      const auto status = curator->TransformAsset(output.m_Asset, plTransformFlags::TriggeredManually | plTransformFlags::ForceTransform);
      if (!status.Succeeded())
        return plStatus(plFmt("Could not transform terrain file '{}'. {}", output.m_sPath, status.m_sMessage));
      return plStatus(PL_SUCCESS);
    }

    plStatus Restore(plUInt32 i)
    {
      auto& output = m_Outputs[i];
      if (!output.m_bHadFile)
      {
        if (plOSFile::DeleteFile(output.m_sPath).Failed())
          return plStatus(plFmt("Could not remove the new terrain file '{}' during recovery.", output.m_sPath));
      }
      else if (plOSFile::AtomicReplaceFile(output.m_sBackup, output.m_sPath).Failed())
      {
        output.m_bKeepBackup = true;
        plLog::Error("Could not restore '{}'. The previous contents remain at '{}'.", output.m_sPath, output.m_sBackup);
        return plStatus(plFmt("Terrain recovery is incomplete. The previous file is at '{}'.", output.m_sBackup));
      }
      return plStatus(PL_SUCCESS);
    }

    void RefreshRestored(plUInt32 i)
    {
      const auto& output = m_Outputs[i];
      if (output.m_bHadFile && !output.m_bKeepBackup)
        Transform(i).LogFailure();
      else
        plAssetCurator::GetSingleton()->NotifyOfFileChange(output.m_sPath);
    }

    plStatus Commit()
    {
      PL_SUCCEED_OR_RETURN(plTerrainEditing::CommitTileFiles(*this));
      for (auto& saved : m_Tiles)
      {
        auto& tile = *saved.m_pTile;
        if (tile.m_sHeightImage == saved.m_sHeightAsset && tile.m_sLayerImage == saved.m_sLayerAsset && tile.m_fHeightScale == saved.m_fHeightScale)
        {
          tile.m_uiSourceHash = saved.m_Data.ComputeHash();
          tile.m_bDirty = tile.m_Data.ComputeHash() != tile.m_uiSourceHash;
        }
      }
      return plStatus(PL_SUCCESS);
    }
  };
} // namespace

plStatus plTerrainTileStore::SaveTiles(const plDocument* pOwner)
{
  TileBatch batch;
  PL_SUCCEED_OR_RETURN(batch.Capture(pOwner, m_Tiles));
  return batch.Commit();
}

#if __has_include(<ToolsFoundation/Document/DocumentSaveDependencies.h>)
void plTerrainTileStore::CollectSaveDependencies(plDocumentSaveDependencies& ref_save)
{
  if (m_Tiles.IsEmpty() || ref_save.m_Status.Failed())
    return;
  plSharedPtr<TileBatch> batch = PL_DEFAULT_NEW(TileBatch);
  ref_save.m_Status = batch->Capture(ref_save.m_pDocument, m_Tiles);
  if (ref_save.m_Status.Succeeded() && batch->Count() > 0)
    ref_save.m_Actions.PushBack([batch]() mutable { return batch->Commit(); });
}
#else
// Earlier SDKs only broadcast after saving. Keep dirty edits and report the
// error there. Returning a failure to Save/Close requires the collection hook.
void plTerrainTileStore::DocumentEventHandler(const plDocumentEvent& e)
{
  if (e.m_Type != plDocumentEvent::Type::DocumentSaved || e.m_pDocument->IsModified())
    return;
  const plStatus status = SaveTiles(e.m_pDocument);
  if (status.Failed())
  {
    e.m_pDocument->ShowDocumentStatus(plFmt("Terrain tiles were not saved. {}", status.m_sMessage));
    plLog::Error("Terrain tiles were not saved. {}", status.m_sMessage);
  }
}
#endif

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
