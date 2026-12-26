#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <Foundation/Containers/HashTable.h>
#include <Foundation/Types/SharedPtr.h>
#include <Foundation/Types/Status.h>
#include <Foundation/Types/Uuid.h>
#include <TerrainPlugin/Editing/TerrainTileEdit.h>
#include <ToolsFoundation/Document/DocumentManager.h>

class plDocument;
class plDocumentObject;
class plGameObjectDocument;
class plObjectAccessorBase;
struct plDocumentEvent;
struct plDocumentSaveDependencies;

/// \brief The heightfields the terrain tools edit, as tiles in memory, per heightfield component.
///
/// A tile is read from the component's height image and layer map on first use (from their transformed image data, as
/// the engine reads them), edited in memory by strokes and undo, shown in the engine process through previews
/// (plTerrainTilePreviewMsg), and written when the document that owns the component saves.
///
/// Edited tiles are written as DDS image data assets of their own, '<Scene>_Terrain/<Tile>_Height.dds' and
/// '_Layers.dds' next to the scene: one texel per vertex, 32-bit floats, read texel-centred. A heightfield that reads
/// anything else (a PNG, a part of a larger image) is switched to its own files by its first edit, in the same undo step
/// (see Adopt()), and the files it used before are left as they are.
///
/// Tiles stay while their document is open, so undo works after the tool is left.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainTileStore
{
  PL_DECLARE_SINGLETON(plTerrainTileStore);

public:
  plTerrainTileStore();
  ~plTerrainTileStore();

  struct Tile : public plRefCounted
  {
    plUuid m_Component;
    plUuid m_Object;
    const plDocument* m_pOwner = nullptr;      ///< the document of the component (a layer of a scene, or the scene)
    plGameObjectDocument* m_pScene = nullptr;  ///< where previews are sent
    plTerrainTileData m_Data;
    plUInt8 m_uiBaseLayer = 0;                 ///< the component's default material index, the layer of new layer maps
    float m_fHeightScale = 1.0f;
    plString m_sHeightImage;                   ///< asset GUIDs as the component references them
    plString m_sLayerImage;
    plUInt64 m_uiSourceHash = 0;              ///< data before editing, or the last successfully saved revision
    bool m_bDirty = false;                     ///< changed since it was written
    bool m_bPreviewed = false;                 ///< the engine process has the whole tile
  };

  /// The tile of a heightfield component, read now if it is not loaded yet. Null (with a reason) when the component
  /// cannot be edited.
  plSharedPtr<Tile> GetTile(plGameObjectDocument* pScene, const plDocument* pOwner, const plDocumentObject* pComponent, plString& out_sProblem);

  /// The tile when it is loaded.
  plSharedPtr<Tile> FindTile(const plUuid& component) const;

  /// Writes a region into a loaded tile (undo, redo), marks it unsaved and previews it. False when the tile is not loaded.
  bool ApplyRegion(const plUuid& component, const plTerrainTileRegion& region);

  /// Sends the edited part of the tile to the engine process (the whole tile the first time).
  void SendPreview(Tile& ref_tile, const plTerrainDirtyRect& rect);

  /// Sends every unsaved tile of the scene again, e.g. after the engine process restarted.
  void SendAllPreviews(plGameObjectDocument* pScene);

  /// Makes the component read its tile from tool-written files, creating them with the tile's current data: called in
  /// the transaction of the first edit of a tile, through \a pAccessor (the owning document's), so it is part of that
  /// undo step. Does nothing for tiles already on their files.
  plStatus Adopt(Tile& ref_tile, plObjectAccessorBase* pAccessor, const plDocumentObject* pComponent);

  /// Writes the unsaved tiles of a document and transforms their image data assets.
  plStatus SaveTiles(const plDocument* pOwner);

  /// The number of tiles of the scene (any of its layers) with unsaved edits.
  plUInt32 GetUnsavedCount(const plGameObjectDocument* pScene) const;

  /// The tile folder of a scene: '<scene folder>/<scene name>_Terrain'.
  static plString GetTileFolder(const plDocument* pScene);

  /// Whether an image file is one the tool wrote (and may rewrite).
  static bool IsToolFile(plStringView sFile);

  /// The source file of an image data asset (from its asset document), absolute; empty if it cannot be found.
  static plString GetImageInputFile(plStringView sAssetGuid);

  /// Creates (or updates) an image data asset for a DDS file and returns its GUID as a string.
  static plStatus CreateImageDataAsset(plStringView sDdsFile, plString& out_sAssetGuid);

private:
  plStatus ReadTile(Tile& ref_tile, const plDocumentObject* pComponent, plString& out_sProblem);
#if __has_include(<ToolsFoundation/Document/DocumentSaveDependencies.h>)
  void CollectSaveDependencies(plDocumentSaveDependencies& ref_save);
#else
  void DocumentEventHandler(const plDocumentEvent& e);
#endif
  void DocumentManagerEventHandler(const plDocumentManager::Event& e);

  plHashTable<plUuid, plSharedPtr<Tile>> m_Tiles;
};
