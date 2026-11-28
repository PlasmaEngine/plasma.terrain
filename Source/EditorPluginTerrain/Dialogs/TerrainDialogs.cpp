#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorPluginScene/Scene/Scene2Document.h>
#include <EditorPluginScene/WorldStreaming/PartitionEditing.h>
#include <EditorPluginScene/WorldStreaming/WorldStreamingEditor.h>
#include <EditorPluginTerrain/Commands/TerrainTileEditCommand.h>
#include <EditorPluginTerrain/Dialogs/TerrainDialogs.h>
#include <EditorPluginTerrain/EditTools/TerrainTileStore.h>
#include <EditorUi/Controls.h>
#include <EditorUi/ModalDialog.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Widgets.h>
#include <Foundation/IO/MemoryStream.h>
#include <Foundation/IO/OSFile.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <GameUiPlugin/Elements/UiElements.h>
#include <GuiFoundation/Dialogs/FileDialog.h>
#include <GuiFoundation/UIServices/UIServices.h>
#include <TerrainPlugin/Components/TerrainHeightfieldComponent.h>
#include <TerrainPlugin/Editing/TerrainHeightmap.h>
#include <Texture/Image/Image.h>
#include <ToolsFoundation/Command/TreeCommands.h>
#include <ToolsFoundation/CommandHistory/CommandHistory.h>
#include <ToolsFoundation/Object/ObjectAccessorBase.h>

namespace
{
  constexpr float s_fDialogWidth = 520.0f;
  constexpr float s_fPad = 16.0f;

  /// A heightfield of the scene or a loaded layer, placed in the world.
  struct Heightfield
  {
    const plDocumentObject* m_pComponent = nullptr;
    const plDocument* m_pOwner = nullptr;
    plUuid m_Cell;
    plVec3 m_vPosition = plVec3::MakeZero();
    plUInt32 m_uiCells = 0;
    float m_fSize = 0.0f;
    bool m_bEditable = false;
  };

  plTransform ComputeGlobalTransform(const plDocumentObject* pObject)
  {
    plTransform t = plGameObjectDocument::QueryLocalTransform(pObject);
    for (const plDocumentObject* pParent = pObject->GetParent(); pParent != nullptr && pParent->GetType() == plGetStaticRTTI<plGameObject>(); pParent = pParent->GetParent())
      t = plGameObjectDocument::QueryLocalTransform(pParent) * t;
    return t;
  }

  void CollectComponents(const plDocumentObject* pObject, plDynamicArray<const plDocumentObject*>& inout_components)
  {
    for (const plDocumentObject* pChild : pObject->GetChildren())
    {
      if (pChild->GetParentProperty() == "Components")
      {
        if (pChild->GetType() == plGetStaticRTTI<plTerrainHeightfieldComponent>())
          inout_components.PushBack(pChild);
      }
      else if (pChild->GetParentProperty() == "Children")
      {
        CollectComponents(pChild, inout_components);
      }
    }
  }

  plPartitionEditing* GetPartition(plGameObjectDocument* pDocument)
  {
    plScene2Document* pScene = plDynamicCast<plScene2Document*>(pDocument);
    return (pScene != nullptr && pScene->IsPartitionMode()) ? pScene->GetPartitionEditing() : nullptr;
  }

  void GatherHeightfields(plGameObjectDocument* pDocument, plDynamicArray<Heightfield>& out_fields)
  {
    out_fields.Clear();

    plScene2Document* pScene2 = plDynamicCast<plScene2Document*>(pDocument);
    plPartitionEditing* pPartition = GetPartition(pDocument);

    plHybridArray<const plDocumentObjectManager*, 32> managers;
    managers.PushBack(pDocument->GetObjectManager());
    if (pScene2 != nullptr)
    {
      if (!managers.Contains(pScene2->GetSceneObjectManager()))
        managers.PushBack(pScene2->GetSceneObjectManager());

      plHybridArray<plSceneDocument*, 32> layers;
      pScene2->GetLoadedLayers(layers);
      for (plSceneDocument* pLayer : layers)
      {
        if (!managers.Contains(pLayer->GetObjectManager()))
          managers.PushBack(pLayer->GetObjectManager());
      }
    }

    for (const plDocumentObjectManager* pManager : managers)
    {
      plHybridArray<const plDocumentObject*, 64> components;
      CollectComponents(pManager->GetRootObject(), components);

      for (const plDocumentObject* pComponent : components)
      {
        Heightfield& field = out_fields.ExpandAndGetRef();
        field.m_pComponent = pComponent;
        field.m_pOwner = pManager->GetDocument();
        field.m_vPosition = ComputeGlobalTransform(pComponent->GetParent()).m_vPosition;
        field.m_uiCells = pComponent->GetTypeAccessor().GetValue("Resolution").ConvertTo<plUInt32>();
        field.m_fSize = pComponent->GetTypeAccessor().GetValue("Size").ConvertTo<float>();
        if (pPartition != nullptr)
          field.m_Cell = pPartition->FindCellOfObject(pComponent->GetParent());
        field.m_bEditable = pDocument->GetObjectManager()->GetObject(pComponent->GetGuid()) == pComponent || field.m_Cell.IsValid();
      }
    }
  }

  bool IsValidResolution(plUInt32 uiCells)
  {
    return uiCells == 32 || uiCells == 64 || uiCells == 128 || uiCells == 256 || uiCells == 512;
  }

  /// One command into the history of the tile's cell (partition mode) or the document's.
  plStatus AddCommand(plGameObjectDocument* pDocument, plPartitionEditing* pPartition, const plUuid& cell, plCommand& ref_command)
  {
    if (pPartition != nullptr && cell.IsValid())
      return pPartition->AddCommandToCell(cell, ref_command);
    return pDocument->GetCommandHistory()->AddCommand(ref_command);
  }

  plStatus SetProperty(plGameObjectDocument* pDocument, plPartitionEditing* pPartition, const plUuid& cell, const plUuid& object, plStringView sProperty, const plVariant& value)
  {
    plSetObjectPropertyCommand cmd;
    cmd.m_Object = object;
    cmd.m_sProperty = sProperty;
    cmd.m_NewValue = value;
    return AddCommand(pDocument, pPartition, cell, cmd);
  }

  using NewTile = plTerrainDialogs::TileDesc;

  plString TileName(plInt32 iX, plInt32 iY)
  {
    plStringBuilder s;
    s.SetFormat("Tile_{}_{}", iX, iY);
    return s;
  }

  /// The material new tiles get, as a property value: the package's HeightfieldTerrain material.
  plString GetDefaultMaterial()
  {
    // found by path where the package is mounted; the GUID it ships with otherwise
    plUuid guid(16926755640102286251ull, 5567642352271245084ull);
    if (plAssetCurator* pCurator = plAssetCurator::GetSingleton())
    {
      if (auto pAsset = pCurator->FindSubAsset("Terrain/Materials/HeightfieldTerrain.plMaterialAsset", true))
        guid = pAsset->m_Data.m_Guid;
    }

    plStringBuilder sGuid;
    plConversionUtils::ToString(guid, sGuid);
    return sGuid;
  }

  /// Adds the tile objects inside the open transaction. In partition mode each goes to its grid cell, created if needed.
  plStatus CreateTileObjects(plGameObjectDocument* pDocument, plArrayPtr<const NewTile> tiles)
  {
    plScene2Document* pScene2 = plDynamicCast<plScene2Document*>(pDocument);
    plPartitionEditing* pPartition = GetPartition(pDocument);
    const plString sDefaultMaterial = GetDefaultMaterial();

    for (const NewTile& tile : tiles)
    {
      plUuid cell;
      if (pPartition != nullptr)
        PL_SUCCEED_OR_RETURN(pScene2->GetWorldStreaming()->GetOrCreateCell(pPartition->GetActivePartition(), tile.m_iX, tile.m_iY, cell));

      const plUuid object = plUuid::MakeUuid();
      const plUuid component = plUuid::MakeUuid();

      {
        plAddObjectCommand cmd;
        cmd.m_pType = plGetStaticRTTI<plGameObject>();
        cmd.m_sParentProperty = "Children";
        cmd.m_Index = -1;
        cmd.m_NewObjectGuid = object;
        PL_SUCCEED_OR_RETURN(AddCommand(pDocument, pPartition, cell, cmd));
      }

      PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, object, "Name", TileName(tile.m_iX, tile.m_iY)));
      PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, object, "LocalPosition", tile.m_vPosition));

      {
        plAddObjectCommand cmd;
        cmd.m_pType = plGetStaticRTTI<plTerrainHeightfieldComponent>();
        cmd.m_Parent = object;
        cmd.m_sParentProperty = "Components";
        cmd.m_Index = -1;
        cmd.m_NewObjectGuid = component;
        PL_SUCCEED_OR_RETURN(AddCommand(pDocument, pPartition, cell, cmd));
      }

      PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "Resolution", static_cast<plInt64>(tile.m_uiCells)));
      PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "Size", tile.m_fSize));
      PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "HeightScale", tile.m_fHeightScale));
      PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "Material", tile.m_sMaterial.IsEmpty() ? sDefaultMaterial : tile.m_sMaterial));
      if (tile.m_uiBaseLayer != 0)
        PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "BaseMaterialIndex", static_cast<plInt32>(tile.m_uiBaseLayer)));
      if (!tile.m_bEnableCollider)
        PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "EnableCollider", false));

      if (!tile.m_sHeightImage.IsEmpty())
      {
        plVec2 vOffset, vSize;
        plTerrainTileData::GetTexelCenteredRect(tile.m_uiCells, vOffset, vSize);
        PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "HeightImage", tile.m_sHeightImage));
        PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "HeightImageOffset", vOffset));
        PL_SUCCEED_OR_RETURN(SetProperty(pDocument, pPartition, cell, component, "HeightImageSize", vSize));
      }
    }

    return plStatus(PL_SUCCESS);
  }

  plStatus CheckGrid(plGameObjectDocument* pDocument, plTerrainDialogs::NewTerrainDesc& inout_desc)
  {
    const float fCell = plTerrainDialogs::GetPartitionCellSize(pDocument);
    if (fCell > 0.0f)
      inout_desc.m_fTileSize = fCell; // one tile per cell

    if (inout_desc.m_fTileSize < 16.0f || inout_desc.m_fTileSize > 256.0f)
      return plStatus(plFmt("Tiles are 16 to 256 m (a heightfield's Size); this one would be {} m.", inout_desc.m_fTileSize));
    if (!IsValidResolution(inout_desc.m_uiCells))
      return plStatus("Cells per tile must be 32, 64, 128, 256 or 512.");
    if (inout_desc.m_uiTilesX == 0 || inout_desc.m_uiTilesY == 0 || inout_desc.m_uiTilesX * inout_desc.m_uiTilesY > 4096)
      return plStatus("Between 1 and 4096 tiles.");

    return plStatus(PL_SUCCESS);
  }

  /// A dialog of labelled text fields; values are read and written as text.
  struct FormField
  {
    plString m_sLabel;
    plString m_sKey;
    plString m_sValue;
    plString m_sHint;
  };

  bool RunForm(plStringView sTitle, plStringView sIntro, plDynamicArray<FormField>& inout_fields, plStringView sBrowseKey, plStringView sBrowseFilter, bool bBrowseSave, plStringView sOk)
  {
    using namespace plEditorUi;

    const float fHeight = 2.0f * s_fPad + 60.0f + inout_fields.GetCount() * (ControlHeight + 10.0f) + plEditorUiDialogHost::FooterHeight + 20.0f;
    plEditorUiModalDialog dialog(plEditorUiServices::GetEngineDialogOwner(), "TerrainForm", sTitle, plVec2(s_fDialogWidth, fHeight));
    if (!dialog.IsReady())
      return false;

    plEditorUiDialogButton ok;
    ok.m_sId = "Ok";
    ok.m_sLabel = sOk;
    ok.m_Role = plEditorUiDialogButton::Role::Accept;
    plEditorUiDialogButton cancel;
    cancel.m_sId = "Cancel";
    cancel.m_sLabel = "Cancel";
    cancel.m_Role = plEditorUiDialogButton::Role::Reject;
    const plEditorUiDialogButton buttons[] = {ok, cancel};
    dialog.GetHost().SetButtons(buttons);

    plBlackboard& board = dialog.GetSurface().GetBlackboard();
    for (const FormField& field : inout_fields)
      board.SetEntryValue(plStringBuilder("TerrainForm.", field.m_sKey).GetView(), field.m_sValue);

    const plString sIntroText = sIntro;
    const plString sBrowse = sBrowseKey;
    dialog.m_BuildBody = [&](plUiElement* pBody, const plVec2& vBody)
    {
      const float fWidth = vBody.x - 2.0f * s_fPad;
      float y = s_fPad + DialogIntro(pBody, fWidth, sIntroText) + 8.0f;

      plEditorUiForm form(pBody, plRectFloat(s_fPad, y, fWidth, vBody.y - y), 150.0f);
      for (const FormField& field : inout_fields)
      {
        plRectFloat rect = form.Row(field.m_sLabel, ControlHeight, field.m_sHint);
        const plStringBuilder sBinding("TerrainForm.", field.m_sKey);

        if (field.m_sKey == sBrowse)
        {
          plRectFloat button = rect;
          button.x = rect.Right() - 80.0f;
          button.width = 80.0f;
          rect.width -= 86.0f;
          plUiButton* pButton = Button(pBody, "Browse\xE2\x80\xA6", "TerrainForm.Browse");
          SetRect(pButton, button);
        }

        TextField(pBody, rect, plStringBuilder(sBinding, ".Field"), sBinding);
      }
    };

    dialog.m_UiEvent = [&](const plMsgUiEvent& event)
    {
      if (event.m_sIdentifier.GetView() != "TerrainForm.Browse")
        return;

      const plStringBuilder sKey("TerrainForm.", sBrowse);
      const plString sCurrent = board.GetEntryValue(plTempHashedString(sKey.GetView())).ConvertTo<plString>();
      const plString sPicked = bBrowseSave ? plFileDialog::GetSaveFileName("Export Heightmap", sCurrent, sBrowseFilter) : plFileDialog::GetOpenFileName("Import Heightmap", sCurrent, sBrowseFilter);
      if (!sPicked.IsEmpty())
      {
        board.SetEntryValue(sKey, sPicked);
        dialog.Rebuild();
      }
    };

    if (dialog.Run() != "Ok")
      return false;

    for (FormField& field : inout_fields)
      field.m_sValue = board.GetEntryValue(plTempHashedString(plStringBuilder("TerrainForm.", field.m_sKey).GetView())).ConvertTo<plString>();

    return true;
  }

  plString ToText(double f)
  {
    plStringBuilder s;
    s.SetFormat("{}", f);
    return s;
  }

  double ParseNumber(const plDynamicArray<FormField>& fields, plStringView sKey, double fFallback)
  {
    for (const FormField& field : fields)
    {
      if (field.m_sKey != sKey)
        continue;

      double f = 0.0;
      if (plConversionUtils::StringToFloat(field.m_sValue, f).Succeeded())
        return f;
    }
    return fFallback;
  }

  plString GetText(const plDynamicArray<FormField>& fields, plStringView sKey)
  {
    for (const FormField& field : fields)
    {
      if (field.m_sKey == sKey)
        return field.m_sValue;
    }
    return {};
  }

  void AddGridFields(plGameObjectDocument* pDocument, const plTerrainDialogs::NewTerrainDesc& desc, plDynamicArray<FormField>& out_fields)
  {
    const float fCell = plTerrainDialogs::GetPartitionCellSize(pDocument);
    out_fields.PushBack({"First tile X", "FirstX", ToText(desc.m_iFirstX), "Grid position of the first tile (a cell of the partition)"});
    out_fields.PushBack({"First tile Y", "FirstY", ToText(desc.m_iFirstY), ""});
    out_fields.PushBack({"Tiles X", "TilesX", ToText(desc.m_uiTilesX), ""});
    out_fields.PushBack({"Tiles Y", "TilesY", ToText(desc.m_uiTilesY), ""});
    if (fCell <= 0.0f)
      out_fields.PushBack({"Tile size (m)", "TileSize", ToText(desc.m_fTileSize), "16 to 256 m; in a world partition the tiles are its cells"});
    out_fields.PushBack({"Cells per tile", "Cells", ToText(desc.m_uiCells), "32, 64, 128, 256 or 512 (256 cells on 128 m is 0.5 m spacing)"});
    out_fields.PushBack({"Height (m)", "Height", ToText(desc.m_fHeight), "The tiles' Z"});
  }

  void ReadGridFields(const plDynamicArray<FormField>& fields, plTerrainDialogs::NewTerrainDesc& inout_desc)
  {
    inout_desc.m_iFirstX = static_cast<plInt32>(ParseNumber(fields, "FirstX", inout_desc.m_iFirstX));
    inout_desc.m_iFirstY = static_cast<plInt32>(ParseNumber(fields, "FirstY", inout_desc.m_iFirstY));
    inout_desc.m_uiTilesX = static_cast<plUInt32>(plMath::Max(1.0, ParseNumber(fields, "TilesX", inout_desc.m_uiTilesX)));
    inout_desc.m_uiTilesY = static_cast<plUInt32>(plMath::Max(1.0, ParseNumber(fields, "TilesY", inout_desc.m_uiTilesY)));
    inout_desc.m_fTileSize = static_cast<float>(ParseNumber(fields, "TileSize", inout_desc.m_fTileSize));
    inout_desc.m_uiCells = static_cast<plUInt32>(ParseNumber(fields, "Cells", inout_desc.m_uiCells));
    inout_desc.m_fHeight = static_cast<float>(ParseNumber(fields, "Height", inout_desc.m_fHeight));
  }

  void ShowResult(plGameObjectDocument* pDocument, const plStatus& status, const plString& sReport)
  {
    if (status.Failed())
    {
      plEditorUiServices::MessageBoxWarning(plFmt("{}", status.m_sMessage));
      return;
    }

    plLog::Info("{}", sReport);
    pDocument->ShowDocumentStatus(sReport.GetView());
  }
} // namespace

plStatus plTerrainDialogs::CreateTiles(plGameObjectDocument* pDocument, plArrayPtr<const TileDesc> tiles)
{
  return CreateTileObjects(pDocument, tiles);
}

float plTerrainDialogs::GetPartitionCellSize(plGameObjectDocument* pDocument)
{
  plScene2Document* pScene2 = plDynamicCast<plScene2Document*>(pDocument);
  plPartitionEditing* pPartition = GetPartition(pDocument);
  if (pPartition == nullptr)
    return 0.0f;

  const plSceneWorldPartition* pDesc = pScene2->GetPartition(pPartition->GetActivePartition());
  return pDesc != nullptr ? pDesc->m_fCellSize : 0.0f;
}

//////////////////////////////////////////////////////////////////////////
// New Terrain

plStatus plTerrainDialogs::CreateNewTerrain(plGameObjectDocument* pDocument, const NewTerrainDesc& desc_, plString& out_sReport)
{
  NewTerrainDesc desc = desc_;
  PL_SUCCEED_OR_RETURN(CheckGrid(pDocument, desc));

  plHybridArray<NewTile, 64> tiles;
  for (plUInt32 ty = 0; ty < desc.m_uiTilesY; ++ty)
  {
    for (plUInt32 tx = 0; tx < desc.m_uiTilesX; ++tx)
    {
      NewTile& tile = tiles.ExpandAndGetRef();
      tile.m_iX = desc.m_iFirstX + static_cast<plInt32>(tx);
      tile.m_iY = desc.m_iFirstY + static_cast<plInt32>(ty);
      tile.m_vPosition = plVec3(tile.m_iX * desc.m_fTileSize, tile.m_iY * desc.m_fTileSize, desc.m_fHeight);
      tile.m_uiCells = desc.m_uiCells;
      tile.m_fSize = desc.m_fTileSize;
    }
  }

  plObjectAccessorBase* pAccessor = pDocument->GetObjectAccessor();
  pAccessor->StartTransaction("New Terrain");
  const plStatus status = CreateTileObjects(pDocument, tiles);
  if (status.Failed())
  {
    pAccessor->CancelTransaction();
    return status;
  }
  pAccessor->FinishTransaction();

  plStringBuilder sReport;
  sReport.SetFormat("New terrain: {} tiles of {} m with {} cells ({} m spacing){}", tiles.GetCount(), desc.m_fTileSize, desc.m_uiCells, plArgF(desc.m_fTileSize / desc.m_uiCells, 3), GetPartitionCellSize(pDocument) > 0.0f ? ", one per partition cell" : "");
  out_sReport = sReport;
  return plStatus(PL_SUCCESS);
}

void plTerrainDialogs::NewTerrain(plGameObjectDocument* pDocument)
{
  if (pDocument == nullptr)
    return;

  NewTerrainDesc desc;
  const float fCell = GetPartitionCellSize(pDocument);
  if (fCell > 0.0f)
    desc.m_fTileSize = fCell;

  plDynamicArray<FormField> fields;
  AddGridFields(pDocument, desc, fields);

  plStringBuilder sIntro = "A grid of flat heightfields that meet edge to edge, as root objects of the active layer.";
  if (fCell > 0.0f)
    sIntro.SetFormat("One flat heightfield per cell of the active world partition ({} m cells), in its cell.", fCell);
  if (!RunForm("New Terrain", sIntro, fields, {}, {}, false, "Create"))
    return;

  ReadGridFields(fields, desc);

  plString sReport;
  const plStatus status = CreateNewTerrain(pDocument, desc, sReport);
  ShowResult(pDocument, status, sReport);
}

//////////////////////////////////////////////////////////////////////////
// Import

plStatus plTerrainDialogs::Import(plGameObjectDocument* pDocument, const ImportDesc& desc_, plString& out_sReport)
{
  ImportDesc desc = desc_;
  PL_SUCCEED_OR_RETURN(CheckGrid(pDocument, desc.m_Grid));
  const NewTerrainDesc& grid = desc.m_Grid;

  // read and resample the map to the tile grid
  plTerrainHeightmap source;
  {
    plStringBuilder sFile = desc.m_sFile;
    const bool bRaw = sFile.HasExtension("r16") || sFile.HasExtension("raw");
    const plResult loaded = bRaw ? source.LoadRaw16(sFile, desc.m_uiRawWidth) : source.LoadImage(sFile);
    if (loaded.Failed())
      return plStatus(plFmt("'{}' could not be read as a heightmap.", desc.m_sFile));
  }
  source.Remap(desc.m_fMinHeight, desc.m_fMaxHeight);

  const plUInt32 uiWidth = grid.m_uiTilesX * grid.m_uiCells + 1;
  const plUInt32 uiHeight = grid.m_uiTilesY * grid.m_uiCells + 1;

  plTerrainHeightmap resampled;
  const bool bSameSize = source.GetWidth() == uiWidth && source.GetHeight() == uiHeight;
  if (bSameSize)
    resampled = source;
  else
    source.Resample(uiWidth, uiHeight, resampled);

  plDynamicArray<plTerrainTileData> data;
  PL_SUCCEED_OR_RETURN(resampled.Split(grid.m_uiCells, grid.m_uiTilesX, grid.m_uiTilesY, data));

  // the tiles already there
  plDynamicArray<Heightfield> existing;
  if (desc.m_bUpdateExisting)
    GatherHeightfields(pDocument, existing);

  const plString sFolder = plTerrainTileStore::GetTileFolder(pDocument);
  if (plOSFile::CreateDirectoryStructure(sFolder).Failed())
    return plStatus(plFmt("Could not create the folder '{}'", sFolder));

  plPartitionEditing* pPartition = GetPartition(pDocument);
  plObjectAccessorBase* pAccessor = pDocument->GetObjectAccessor();
  plTerrainTileStore* pStore = plTerrainTileStore::GetSingleton();

  plHybridArray<NewTile, 64> created;
  plUInt32 uiUpdated = 0;
  plUInt32 uiSkipped = 0;

  pAccessor->StartTransaction("Import Heightmap");

  for (plUInt32 ty = 0; ty < grid.m_uiTilesY; ++ty)
  {
    for (plUInt32 tx = 0; tx < grid.m_uiTilesX; ++tx)
    {
      const plInt32 iX = grid.m_iFirstX + static_cast<plInt32>(tx);
      const plInt32 iY = grid.m_iFirstY + static_cast<plInt32>(ty);
      const plVec3 vPosition(iX * grid.m_fTileSize, iY * grid.m_fTileSize, grid.m_fHeight);
      plTerrainTileData& tileData = data[ty * grid.m_uiTilesX + tx];

      // a matching tile at the position takes the heights as an edit
      const Heightfield* pMatch = nullptr;
      for (const Heightfield& field : existing)
      {
        if (field.m_uiCells == grid.m_uiCells && plMath::IsEqual(field.m_fSize, grid.m_fTileSize, 0.01f) && plMath::IsEqual(field.m_vPosition.x, vPosition.x, 0.01f) && plMath::IsEqual(field.m_vPosition.y, vPosition.y, 0.01f))
        {
          pMatch = &field;
          break;
        }
      }

      if (pMatch != nullptr)
      {
        if (!pMatch->m_bEditable)
        {
          ++uiSkipped;
          continue;
        }

        plString sProblem;
        plSharedPtr<plTerrainTileStore::Tile> pTile = pStore->GetTile(pDocument, pMatch->m_pOwner, pMatch->m_pComponent, sProblem);
        if (pTile == nullptr)
        {
          ++uiSkipped;
          continue;
        }

        // heights in the tile's own space; its layers stay
        const float fOffset = pMatch->m_vPosition.z - grid.m_fHeight;
        plTerrainTileRegion before;
        before.CaptureAll(pTile->m_Data, pTile->m_uiBaseLayer);
        for (plUInt32 y = 0; y <= grid.m_uiCells; ++y)
          for (plUInt32 x = 0; x <= grid.m_uiCells; ++x)
            pTile->m_Data.SetHeight(x, y, tileData.GetHeight(x, y) - fOffset);
        plTerrainTileRegion after;
        after.CaptureAll(pTile->m_Data, pTile->m_uiBaseLayer);

        PL_SUCCEED_OR_RETURN(pStore->Adopt(*pTile, pAccessor, pMatch->m_pComponent));

        plTerrainTileEditCommand cmd;
        cmd.m_Component = pMatch->m_pComponent->GetGuid();
        {
          plMemoryStreamContainerWrapperStorage<plDataBuffer> storage(&cmd.m_Before);
          plMemoryStreamWriter writer(&storage);
          before.Write(writer);
        }
        {
          plMemoryStreamContainerWrapperStorage<plDataBuffer> storage(&cmd.m_After);
          plMemoryStreamWriter writer(&storage);
          after.Write(writer);
        }

        const plStatus added = AddCommand(pDocument, pPartition, pMatch->m_Cell, cmd);
        if (added.Failed())
        {
          pAccessor->CancelTransaction();
          return added;
        }

        pTile->m_bDirty = true;
        pTile->m_bPreviewed = false;
        pStore->SendPreview(*pTile, plTerrainDirtyRect());
        ++uiUpdated;
        continue;
      }

      // a new tile reads its own files from the start
      plStringBuilder sFile;
      sFile.SetFormat("{}/{}_Height.dds", sFolder, TileName(iX, iY));
      plImage image;
      tileData.WriteHeights(image, 1.0f);
      if (image.SaveTo(sFile).Failed())
      {
        pAccessor->CancelTransaction();
        return plStatus(plFmt("Could not write '{}'", sFile));
      }

      NewTile& tile = created.ExpandAndGetRef();
      tile.m_iX = iX;
      tile.m_iY = iY;
      tile.m_vPosition = vPosition;
      tile.m_uiCells = grid.m_uiCells;
      tile.m_fSize = grid.m_fTileSize;
      tile.m_fHeightScale = 1.0f;

      const plStatus asset = plTerrainTileStore::CreateImageDataAsset(sFile, tile.m_sHeightImage);
      if (asset.Failed())
      {
        pAccessor->CancelTransaction();
        return asset;
      }
    }
  }

  const plStatus status = CreateTileObjects(pDocument, created);
  if (status.Failed())
  {
    pAccessor->CancelTransaction();
    return status;
  }

  pAccessor->FinishTransaction();

  float fMin = 0.0f, fMax = 0.0f;
  resampled.GetRange(fMin, fMax);

  plStringBuilder sReport;
  sReport.SetFormat("Imported {}x{} samples as {}x{} tiles of {} cells", source.GetWidth(), source.GetHeight(), grid.m_uiTilesX, grid.m_uiTilesY, grid.m_uiCells);
  if (bSameSize)
    sReport.Append(" (no resampling)");
  else
    sReport.AppendFormat(" ({} to {}x{})", uiWidth > source.GetWidth() ? "upsampled" : "downsampled", uiWidth, uiHeight);
  sReport.AppendFormat(": {} new, {} updated, {} skipped (in other layers); heights {} to {} m. One undo step.", created.GetCount(), uiUpdated, uiSkipped, plArgF(fMin, 2), plArgF(fMax, 2));
  out_sReport = sReport;
  return plStatus(PL_SUCCESS);
}

void plTerrainDialogs::ImportHeightmap(plGameObjectDocument* pDocument)
{
  if (pDocument == nullptr)
    return;

  ImportDesc desc;
  const float fCell = GetPartitionCellSize(pDocument);
  if (fCell > 0.0f)
    desc.m_Grid.m_fTileSize = fCell;

  plDynamicArray<FormField> fields;
  fields.PushBack({"File", "File", "", "16-bit PNG, TIFF, DDS, EXR or RAW r16"});
  fields.PushBack({"RAW width", "RawWidth", "0", "Samples per row of a RAW file; 0 for a square file"});
  fields.PushBack({"Lowest (m)", "Min", ToText(desc.m_fMinHeight), "The height of black (0)"});
  fields.PushBack({"Highest (m)", "Max", ToText(desc.m_fMaxHeight), "The height of white (1); 0 and 1 keep float images in metres"});
  AddGridFields(pDocument, desc.m_Grid, fields);

  const plString sIntro = "Resamples the map to tiles \xC3\x97 cells + 1 samples and splits it into tiles that share their edges. Tiles already at a position are updated in place; the others are created with their own DDS files.";
  if (!RunForm("Import Heightmap", sIntro, fields, "File", "Heightmaps (*.png *.tif *.tiff *.dds *.exr *.r16 *.raw);;All Files (*.*)", false, "Import"))
    return;

  desc.m_sFile = GetText(fields, "File");
  desc.m_uiRawWidth = static_cast<plUInt32>(plMath::Max(0.0, ParseNumber(fields, "RawWidth", 0)));
  desc.m_fMinHeight = static_cast<float>(ParseNumber(fields, "Min", desc.m_fMinHeight));
  desc.m_fMaxHeight = static_cast<float>(ParseNumber(fields, "Max", desc.m_fMaxHeight));
  ReadGridFields(fields, desc.m_Grid);

  plString sReport;
  const plStatus status = Import(pDocument, desc, sReport);
  ShowResult(pDocument, status, sReport);
}

//////////////////////////////////////////////////////////////////////////
// Export

plStatus plTerrainDialogs::Export(plGameObjectDocument* pDocument, const ExportDesc& desc, plString& out_sReport)
{
  plDynamicArray<Heightfield> fields;
  GatherHeightfields(pDocument, fields);
  if (fields.IsEmpty())
    return plStatus("There are no heightfields to export.");

  // the tiles that line up with the first one, on its grid
  const plUInt32 uiCells = fields[0].m_uiCells;
  const float fSize = fields[0].m_fSize;
  const plVec3 vOrigin = fields[0].m_vPosition;

  struct Placed
  {
    plInt32 m_iX;
    plInt32 m_iY;
    plSharedPtr<plTerrainTileStore::Tile> m_pTile;
    float m_fZ;
  };

  plHybridArray<Placed, 64> placed;
  plInt32 iMinX = plMath::MaxValue<plInt32>(), iMinY = plMath::MaxValue<plInt32>(), iMaxX = plMath::MinValue<plInt32>(), iMaxY = plMath::MinValue<plInt32>();
  plUInt32 uiOffGrid = 0;

  for (const Heightfield& field : fields)
  {
    const plVec2 vGrid = (field.m_vPosition - vOrigin).GetAsVec2() / fSize;
    const plInt32 iX = static_cast<plInt32>(plMath::Round(vGrid.x));
    const plInt32 iY = static_cast<plInt32>(plMath::Round(vGrid.y));
    if (field.m_uiCells != uiCells || !plMath::IsEqual(field.m_fSize, fSize, 0.01f) || plMath::Abs(vGrid.x - iX) > 0.001f || plMath::Abs(vGrid.y - iY) > 0.001f)
    {
      ++uiOffGrid;
      continue;
    }

    plString sProblem;
    plSharedPtr<plTerrainTileStore::Tile> pTile = plTerrainTileStore::GetSingleton()->GetTile(pDocument, field.m_pOwner, field.m_pComponent, sProblem);
    if (pTile == nullptr)
    {
      ++uiOffGrid;
      continue;
    }

    placed.PushBack({iX, iY, pTile, field.m_vPosition.z});
    iMinX = plMath::Min(iMinX, iX);
    iMinY = plMath::Min(iMinY, iY);
    iMaxX = plMath::Max(iMaxX, iX);
    iMaxY = plMath::Max(iMaxY, iY);
  }

  const plUInt32 uiTilesX = static_cast<plUInt32>(iMaxX - iMinX + 1);
  const plUInt32 uiTilesY = static_cast<plUInt32>(iMaxY - iMinY + 1);

  // missing tiles export flat at the lowest height
  plDynamicArray<plTerrainTileData> world;
  world.SetCount(uiTilesX * uiTilesY);
  for (plTerrainTileData& tile : world)
    tile.Reset(uiCells);

  for (const Placed& p : placed)
  {
    plTerrainTileData& tile = world[(p.m_iY - iMinY) * uiTilesX + (p.m_iX - iMinX)];
    tile = p.m_pTile->m_Data;
    tile.ClearLayers();
    for (float& h : tile.GetHeights())
      h += p.m_fZ;
  }

  plHybridArray<const plTerrainTileData*, 64> pointers;
  for (const plTerrainTileData& tile : world)
    pointers.PushBack(&tile);

  plTerrainHeightmap map;
  PL_SUCCEED_OR_RETURN(map.Stitch(pointers, uiTilesX, uiTilesY));

  float fMin = 0.0f, fMax = 0.0f;
  map.GetRange(fMin, fMax);

  plStringBuilder sFile = desc.m_sFile;
  if (sFile.HasExtension("dds"))
  {
    plImageHeader header;
    header.SetImageFormat(plImageFormat::R32_FLOAT);
    header.SetWidth(map.GetWidth());
    header.SetHeight(map.GetHeight());
    plImage image;
    image.ResetAndAlloc(header);
    plMemoryUtils::Copy(image.GetPixelPointer<float>(), map.GetSamples().GetPtr(), map.GetSamples().GetCount());
    if (image.SaveTo(sFile).Failed())
      return plStatus(plFmt("Could not write '{}'", sFile));
  }
  else
  {
    if (!sFile.HasExtension("r16") && !sFile.HasExtension("raw"))
      sFile.ChangeFileExtension("r16");
    PL_SUCCEED_OR_RETURN(map.SaveRaw16(sFile, fMin, fMax));
  }

  plStringBuilder sReport;
  sReport.SetFormat("Exported {}x{} tiles ({}x{} samples) to '{}', heights {} to {} m{}", uiTilesX, uiTilesY, map.GetWidth(), map.GetHeight(), sFile, plArgF(fMin, 3), plArgF(fMax, 3), sFile.HasExtension("dds") ? " (32-bit float metres)" : " (16 bit over that range)");
  if (uiOffGrid > 0)
    sReport.AppendFormat("; {} heightfields off the grid were left out", uiOffGrid);
  out_sReport = sReport;
  return plStatus(PL_SUCCESS);
}

void plTerrainDialogs::ExportHeightmap(plGameObjectDocument* pDocument)
{
  if (pDocument == nullptr)
    return;

  plDynamicArray<FormField> fields;
  plStringBuilder sDefault = plTerrainTileStore::GetTileFolder(pDocument);
  sDefault.Append("/Heightmap.r16");
  fields.PushBack({"File", "File", sDefault, ".r16 (16 bit over the heights' range) or .dds (32-bit float metres)"});

  if (!RunForm("Export Heightmap", "Stitches the heightfields on the grid of the first one, loaded or not edited yet, into one heightmap.", fields, "File", "RAW r16 (*.r16);;DDS float (*.dds)", true, "Export"))
    return;

  ExportDesc desc;
  desc.m_sFile = GetText(fields, "File");

  plString sReport;
  const plStatus status = Export(pDocument, desc, sReport);
  ShowResult(pDocument, status, sReport);
}
