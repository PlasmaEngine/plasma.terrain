#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Actions/AssetActions.h>
#include <EditorFramework/Actions/ProjectActions.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushAsset.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushPatterns.h>
#include <Foundation/Serialization/ReflectionSerializer.h>
#include <GuiFoundation/Action/ActionMapManager.h>
#include <GuiFoundation/Action/CommandHistoryActions.h>
#include <GuiFoundation/Action/DocumentActions.h>
#include <GuiFoundation/Action/StandardMenus.h>
#include <GuiFoundation/UIServices/ImageCache.h>
#include <Texture/Image/Image.h>

// clang-format off
PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainBrushAssetDocument, 1, plRTTINoAllocator)
PL_END_DYNAMIC_REFLECTED_TYPE;

PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainBrushAssetDocumentManager, 1, plRTTIDefaultAllocator<plTerrainBrushAssetDocumentManager>)
PL_END_DYNAMIC_REFLECTED_TYPE;
// clang-format on

namespace
{
  constexpr const char* s_szMenuBar = "TerrainBrushAssetMenuBar";
  constexpr const char* s_szToolBar = "TerrainBrushAssetToolBar";

  /// The colour a brush kind is drawn in on its thumbnail, as the brush ring shows it in the views.
  plColor KindColor(plTerrainBrushOp::Enum kind)
  {
    switch (kind)
    {
      case plTerrainBrushOp::Raise:
      case plTerrainBrushOp::Paint:
        return plColor(0.45f, 0.78f, 0.45f);
      case plTerrainBrushOp::Lower:
      case plTerrainBrushOp::Erase:
        return plColor(0.92f, 0.6f, 0.3f);
      case plTerrainBrushOp::Smooth:
        return plColor(0.35f, 0.78f, 0.85f);
      case plTerrainBrushOp::Flatten:
        return plColor(0.9f, 0.82f, 0.35f);
      case plTerrainBrushOp::Erode:
        return plColor(0.72f, 0.55f, 0.38f);
      default:
        return plColor(0.75f, 0.75f, 0.8f);
    }
  }
} // namespace

plTerrainBrushAssetDocument::plTerrainBrushAssetDocument(plStringView sDocumentPath)
  : plSimpleAssetDocument<plTerrainBrushPreset>(sDocumentPath, plAssetDocEngineConnection::None)
{
}

void plTerrainBrushAssetDocument::DrawThumbnail(const plTerrainBrushPreset& preset, plImage& out_image)
{
  plImageHeader header;
  header.SetImageFormat(plImageFormat::R8G8B8A8_UNORM_SRGB);
  header.SetWidth(plThumbnailSize);
  header.SetHeight(plThumbnailSize);
  out_image.ResetAndAlloc(header);

  const bool bPattern = preset.m_Kind == plTerrainBrushOp::Pattern || ((preset.m_Kind == plTerrainBrushOp::Paint || preset.m_Kind == plTerrainBrushOp::Erase) && preset.m_bPaintThroughPattern);
  plTerrainPattern pattern;
  if (bPattern)
    plTerrainBuildPattern(preset, pattern);

  // the brush as a disc: its falloff, and the pattern inside it
  const plColor tint = KindColor(preset.m_Kind);
  const plTerrainPatternMapping mapping = preset.GetPatternMapping();
  const float fHalf = plThumbnailSize * 0.5f;
  constexpr float fRadius = 1.0f;
  for (plUInt32 y = 0; y < plThumbnailSize; ++y)
  {
    for (plUInt32 x = 0; x < plThumbnailSize; ++x)
    {
      const plVec2 vPos((x + 0.5f - fHalf) / fHalf, (y + 0.5f - fHalf) / fHalf);
      const float fWeight = plTerrainBrushWeight(vPos.GetLength(), fRadius * 0.96f, preset.m_fSoftness);

      float fValue = fWeight;
      if (bPattern)
      {
        // Tile patterns show four repeats across the disc
        plTerrainPatternMapping shown = mapping;
        if (shown.m_bTile)
          shown.m_fScale = 0.5f;
        fValue = (0.25f + 0.75f * shown.Evaluate(pattern, vPos, plVec2::MakeZero(), fRadius)) * plMath::Max(fWeight, 0.15f * (vPos.GetLength() < 0.96f));
      }

      const plColor background(0.09f, 0.095f, 0.1f);
      const plColor color = plMath::Lerp(background, tint, plMath::Clamp(fValue, 0.0f, 1.0f));
      plUInt8* pPixel = out_image.GetPixelPointer<plUInt8>(0, 0, 0, x, y);
      const plColorGammaUB gamma = color;
      pPixel[0] = gamma.r;
      pPixel[1] = gamma.g;
      pPixel[2] = gamma.b;
      pPixel[3] = 255;
    }
  }
}

plTransformStatus plTerrainBrushAssetDocument::InternalTransformAsset(plStreamWriter& stream, plStringView sOutputTag, const plPlatformProfile* pAssetProfile, const plAssetFileHeader& AssetHeader, plBitflags<plTransformFlags> transformFlags)
{
  PL_IGNORE_UNUSED(sOutputTag);
  PL_IGNORE_UNUSED(pAssetProfile);
  PL_IGNORE_UNUSED(AssetHeader);
  PL_IGNORE_UNUSED(transformFlags);

  // nothing at runtime reads this; the file only lets the asset system track the brush like other assets
  const plTerrainBrushPreset* pPreset = GetProperties();
  plReflectionSerializer::WriteObjectToBinary(stream, pPreset->GetDynamicRTTI(), pPreset);
  return plStatus(PL_SUCCESS);
}

plTransformStatus plTerrainBrushAssetDocument::InternalCreateThumbnail(const ThumbnailInfo& thumbnailInfo)
{
  plImage image;
  DrawThumbnail(*GetProperties(), image);
  return SaveThumbnail(image, thumbnailInfo);
}

//////////////////////////////////////////////////////////////////////////

plTerrainBrushAssetDocumentManager::plTerrainBrushAssetDocumentManager()
{
  plDocumentManager::s_Events.AddEventHandler(plMakeDelegate(&plTerrainBrushAssetDocumentManager::OnDocumentManagerEvent, this));

  m_DocTypeDesc.m_sDocumentTypeName = s_szTypeName;
  m_DocTypeDesc.m_sFileExtension = "plTerrainBrushAsset";
  m_DocTypeDesc.m_sIcon = ":/TypeIcons/plTerrainEditTool.svg";
  m_DocTypeDesc.m_sAssetCategory = "Terrain";
  m_DocTypeDesc.m_pDocumentType = plGetStaticRTTI<plTerrainBrushAssetDocument>();
  m_DocTypeDesc.m_pManager = this;
  m_DocTypeDesc.m_CompatibleTypes.PushBack("CompatibleAsset_TerrainBrush");

  m_DocTypeDesc.m_sResourceFileExtension = "plBinTerrainBrush";
  m_DocTypeDesc.m_AssetDocumentFlags = plAssetDocumentFlags::AutoTransformOnSave | plAssetDocumentFlags::SupportsThumbnail;
}

plTerrainBrushAssetDocumentManager::~plTerrainBrushAssetDocumentManager()
{
  plDocumentManager::s_Events.RemoveEventHandler(plMakeDelegate(&plTerrainBrushAssetDocumentManager::OnDocumentManagerEvent, this));
}

void plTerrainBrushAssetDocumentManager::RegisterActionMaps()
{
  // the plugin can be reloaded; the maps stay registered from the first load
  if (plActionMapManager::GetActionMap(s_szMenuBar) == nullptr)
  {
    plActionMapManager::RegisterActionMap(s_szMenuBar).AssertSuccess();
    plStandardMenus::MapActions(s_szMenuBar, plStandardMenuTypes::Default | plStandardMenuTypes::Edit);
    plProjectActions::MapActions(s_szMenuBar);
    plDocumentActions::MapMenuActions(s_szMenuBar);
    plAssetActions::MapMenuActions(s_szMenuBar);
    plDocumentActions::MapToolsActions(s_szMenuBar);
    plCommandHistoryActions::MapActions(s_szMenuBar);
  }

  if (plActionMapManager::GetActionMap(s_szToolBar) == nullptr)
  {
    plActionMapManager::RegisterActionMap(s_szToolBar).AssertSuccess();
    plDocumentActions::MapToolbarActions(s_szToolBar);
    plCommandHistoryActions::MapActions(s_szToolBar, "");
    plAssetActions::MapToolBarActions(s_szToolBar, true);
  }
}

void plTerrainBrushAssetDocumentManager::OnDocumentManagerEvent(const plDocumentManager::Event& e)
{
  if (e.m_Type == plDocumentManager::Event::Type::DocumentWindowRequested && e.m_pDocument->GetDynamicRTTI() == plGetStaticRTTI<plTerrainBrushAssetDocument>())
  {
    new plTerrainBrushAssetDocumentWindow(e.m_pDocument); // NOLINT: the window deletes itself when it closes
  }
}

void plTerrainBrushAssetDocumentManager::InternalCreateDocument(plStringView sDocumentTypeName, plStringView sPath, bool bCreateNewDocument, plDocument*& out_pDocument, const plDocumentObject* pOpenContext)
{
  PL_IGNORE_UNUSED(sDocumentTypeName);
  PL_IGNORE_UNUSED(bCreateNewDocument);
  PL_IGNORE_UNUSED(pOpenContext);
  out_pDocument = new plTerrainBrushAssetDocument(sPath);
}

void plTerrainBrushAssetDocumentManager::InternalGetSupportedDocumentTypes(plDynamicArray<const plDocumentTypeDescriptor*>& inout_DocumentTypes) const
{
  inout_DocumentTypes.PushBack(&m_DocTypeDesc);
}

//////////////////////////////////////////////////////////////////////////

plTerrainBrushAssetDocumentWindow::plTerrainBrushAssetDocumentWindow(plDocument* pDocument)
  : plDocumentWindow(pDocument)
{
  SetMenuBarActions(s_szMenuBar);
  SetToolBarActions(s_szToolBar);

  // the property grid is the whole document
  AddPropertiesPanel({"TerrainBrushAssetDockWidget", "Terrain Brush"});
  pDocument->GetSelectionManager()->SetSelection(pDocument->GetObjectManager()->GetRootObject()->GetChildren()[0]);
}
