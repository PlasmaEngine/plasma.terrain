#pragma once

#include <EditorFramework/Assets/AssetDocumentManager.h>
#include <EditorFramework/Assets/SimpleAssetDocument.h>
#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <GuiFoundation/DocumentWindow/DocumentWindow.h>
#include <TerrainPlugin/Editing/TerrainBrushPreset.h>

/// \brief A Terrain Brush asset: one brush preset (plTerrainBrushPreset) the Terrain mode's Brushes panel lists.
///
/// Editor only. The transform writes the preset to a small file nothing at runtime reads, so the asset system tracks it
/// like any other asset; games ship none of it. The thumbnail is drawn on the CPU: the pattern for Pattern brushes (and
/// Paint brushes that paint through one), else the brush's falloff.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainBrushAssetDocument : public plSimpleAssetDocument<plTerrainBrushPreset>
{
  PL_ADD_DYNAMIC_REFLECTION(plTerrainBrushAssetDocument, plSimpleAssetDocument<plTerrainBrushPreset>);

public:
  plTerrainBrushAssetDocument(plStringView sDocumentPath);

  /// The brush's thumbnail image, plThumbnailSize square.
  static void DrawThumbnail(const plTerrainBrushPreset& preset, plImage& out_image);

protected:
  virtual plTransformStatus InternalTransformAsset(plStreamWriter& stream, plStringView sOutputTag, const plPlatformProfile* pAssetProfile,
    const plAssetFileHeader& AssetHeader, plBitflags<plTransformFlags> transformFlags) override;

  virtual plTransformStatus InternalCreateThumbnail(const ThumbnailInfo& thumbnailInfo) override;
};

class PL_EDITORPLUGINTERRAIN_DLL plTerrainBrushAssetDocumentManager : public plAssetDocumentManager
{
  PL_ADD_DYNAMIC_REFLECTION(plTerrainBrushAssetDocumentManager, plAssetDocumentManager);

public:
  plTerrainBrushAssetDocumentManager();
  ~plTerrainBrushAssetDocumentManager();

  /// The asset type's name in the asset curator.
  static constexpr const char* s_szTypeName = "Terrain Brush";

  /// Registers the asset window's menu and tool bars; the plugin calls it once.
  static void RegisterActionMaps();

private:
  void OnDocumentManagerEvent(const plDocumentManager::Event& e);

  virtual void InternalCreateDocument(plStringView sDocumentTypeName, plStringView sPath, bool bCreateNewDocument, plDocument*& out_pDocument, const plDocumentObject* pOpenContext) override;
  virtual void InternalGetSupportedDocumentTypes(plDynamicArray<const plDocumentTypeDescriptor*>& inout_DocumentTypes) const override;
  virtual bool GeneratesProfileSpecificAssets() const override { return false; }

  plAssetDocumentTypeDescriptor m_DocTypeDesc;
};

/// \brief The Terrain Brush asset's window: its properties.
class plTerrainBrushAssetDocumentWindow : public plDocumentWindow
{
public:
  plTerrainBrushAssetDocumentWindow(plDocument* pDocument);
};
