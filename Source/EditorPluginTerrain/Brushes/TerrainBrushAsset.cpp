#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Actions/AssetActions.h>
#include <EditorFramework/Actions/ProjectActions.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushAsset.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushPatterns.h>
#include <TerrainPlugin/Editing/TerrainTileSet.h>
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
  // what the brush does, shown on a small piece of ground: the brush applied a few times at its middle, hill-shaded
  constexpr plUInt32 uiCells = 64;
  constexpr float fRadius = 24.0f;
  const plVec2 vCenter(uiCells * 0.5f, uiCells * 0.5f);

  // the starting ground suits the brush: rough for Smooth, a cone for Erode, slopes for Flatten, flat for the rest
  plTerrainTileData tile;
  tile.Reset(uiCells);
  const plTerrainBrushOp::Enum kind = preset.m_Kind;
  for (plUInt32 y = 0; y <= uiCells; ++y)
  {
    for (plUInt32 x = 0; x <= uiCells; ++x)
    {
      const plVec2 v(static_cast<float>(x), static_cast<float>(y));
      float h = 0.0f;
      if (kind == plTerrainBrushOp::Smooth)
        h = plTerrainNoise2D(v * 0.25f) * 2.5f;
      else if (kind == plTerrainBrushOp::Erode)
        h = plMath::Max(0.0f, 22.0f - (v - vCenter).GetLength() * 0.8f) + plTerrainNoise2D(v * 0.3f) * 0.6f;
      else if (kind == plTerrainBrushOp::Flatten)
        h = (v.x + v.y) * 0.12f;
      tile.SetHeight(x, y, h);
    }
  }

  plTerrainPattern pattern;
  const bool bPattern = kind == plTerrainBrushOp::Pattern || ((kind == plTerrainBrushOp::Paint || kind == plTerrainBrushOp::Erase) && preset.m_bPaintThroughPattern);
  if (bPattern)
    plTerrainBuildPattern(preset, pattern);

  plTerrainBrushPreset shown = preset;
  shown.m_fRadius = fRadius;
  shown.m_fStrength = 1.0f;
  if (kind == plTerrainBrushOp::Pattern)
  {
    shown.m_Kind = plTerrainBrushOp::Pattern;
    shown.m_fPatternAmount = 4.0f;
    if (shown.m_bPatternTile)
      shown.m_fPatternScale = 12.0f;
  }
  else if (kind == plTerrainBrushOp::Paint || kind == plTerrainBrushOp::Erase)
  {
    // paint shows as a raised mask, so its pattern and falloff read like the sculpt brushes'
    shown.m_Kind = bPattern ? plTerrainBrushOp::Pattern : plTerrainBrushOp::Raise;
    shown.m_fPatternAmount = 4.0f;
  }

  const plUInt32 uiDabs = kind == plTerrainBrushOp::Erode ? 6 : (kind == plTerrainBrushOp::Smooth ? 12 : 4);
  const plTerrainTileData base = tile;
  for (plUInt32 d = 0; d < uiDabs; ++d)
  {
    plTerrainBrushStamp stamp = shown.MakeStamp(vCenter, &pattern);
    stamp.m_fTargetHeight = 4.0f;
    stamp.m_Erosion.m_uiSeed = d + 1;
    if (kind == plTerrainBrushOp::Erode)
    {
      plTerrainTileSet set;
      plTerrainTileSet::Tile one;
      one.m_pData = &tile;
      set.AddTile(one);
      plDynamicArray<plTerrainDirtyRect> dirty;
      set.ApplyStamp(stamp, dirty);
    }
    else
    {
      plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp, {}, &base);
    }
  }

  plImageHeader header;
  header.SetImageFormat(plImageFormat::R8G8B8A8_UNORM_SRGB);
  header.SetWidth(plThumbnailSize);
  header.SetHeight(plThumbnailSize);
  out_image.ResetAndAlloc(header);

  // light from the top left; the brush's colour where the ground changed, grey where it did not
  const plColor tint = KindColor(kind);
  const plColor ground(0.55f, 0.55f, 0.57f);
  const plVec3 vLight = plVec3(-0.5f, -0.6f, 0.62f).GetNormalized();
  const float fScale = static_cast<float>(uiCells) / plThumbnailSize;
  for (plUInt32 py = 0; py < plThumbnailSize; ++py)
  {
    for (plUInt32 px = 0; px < plThumbnailSize; ++px)
    {
      const plUInt32 x = plMath::Min(static_cast<plUInt32>(px * fScale), uiCells - 1);
      const plUInt32 y = plMath::Min(static_cast<plUInt32>(py * fScale), uiCells - 1);
      const float dx = tile.GetHeight(x + 1, y) - tile.GetHeight(x, y);
      const float dy = tile.GetHeight(x, y + 1) - tile.GetHeight(x, y);
      const plVec3 vNormal = plVec3(-dx, -dy, 1.0f).GetNormalized();
      const float fLight = plMath::Clamp(0.35f + 0.85f * vNormal.Dot(vLight), 0.1f, 1.2f);

      const float fChange = plMath::Min(1.0f, plMath::Abs(tile.GetHeight(x, y) - base.GetHeight(x, y)) * 1.5f);
      const plColor surface = plMath::Lerp(ground, tint, 0.35f + 0.65f * fChange) * fLight;

      plUInt8* pPixel = out_image.GetPixelPointer<plUInt8>(0, 0, 0, px, py);
      const plColorGammaUB gamma = surface;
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
