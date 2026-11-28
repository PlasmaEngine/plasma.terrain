#pragma once

#include <Foundation/Types/Uuid.h>
#include <TerrainPlugin/Editing/TerrainBrushKernels.h>

class plStreamWriter;
class plStreamReader;

/// \brief A rectangle of a tile's vertices with their heights and layers: the part of a tile an edit changed.
///
/// An undo step keeps two of these per tile it touched (before and after), and the editor sends one to the engine
/// process as a preview. Applying a region writes its vertices back into a tile of the same resolution.
///
/// Layers are whole-tile: a tile without layers gets them on its first paint. A region remembers whether its tile had
/// layers when it was captured, so applying the "before" region of that first paint takes them away again (undo runs
/// newest first, so no later paint is lost by that).
class PL_TERRAINPLUGIN_DLL plTerrainTileRegion
{
public:
  /// Copies the vertices of \a rect (clamped to the tile) out of the tile. \a uiFillLayer is the layer the tile's
  /// vertices got when it was given layers (plTerrainTileData::EnsureLayers()): applying the region to a tile without
  /// layers adds them with that layer first.
  void Capture(const plTerrainTileData& tile, const plTerrainDirtyRect& rect, plUInt8 uiFillLayer = 0);

  /// Copies the whole tile.
  void CaptureAll(const plTerrainTileData& tile, plUInt8 uiFillLayer = 0);

  /// Writes the vertices into the tile. Fails when the tile has another resolution.
  plResult Apply(plTerrainTileData& ref_tile) const;

  bool IsEmpty() const { return m_Rect.IsEmpty(); }
  const plTerrainDirtyRect& GetRect() const { return m_Rect; }
  plUInt32 GetCellsPerSide() const { return m_uiCellsPerSide; }

  /// Whether the tile had layers when the region was captured.
  bool HasLayers() const { return m_bHasLayers; }

  /// Whether the region covers every vertex of the tile.
  bool IsFullTile() const;

  /// Bytes of vertex data held.
  plUInt64 GetDataSize() const { return m_Heights.GetCount() * sizeof(float) + m_Layers.GetCount() * sizeof(plUInt64); }

  void Write(plStreamWriter& inout_stream) const;
  plResult Read(plStreamReader& inout_stream);

  bool operator==(const plTerrainTileRegion& other) const;

private:
  plUInt32 m_uiCellsPerSide = 0;
  plTerrainDirtyRect m_Rect;
  bool m_bHasLayers = false;
  plUInt8 m_uiFillLayer = 0; ///< the layer of the vertices outside the rect when Apply() adds layers
  plDynamicArray<float> m_Heights;
  plDynamicArray<plUInt64> m_Layers;
};

/// \brief What the terrain editor sends the engine process while a stroke runs, on the tool-config channel
/// (plSimpleDocumentConfigMsgToEngine with m_sWhatToDo = s_szWhatToDo and the encoded message as its plDataBuffer payload).
///
/// The engine process applies the region to the heightfield component's source override (see
/// plTerrainHeightfieldComponent::ApplyEditorRegion()) and the patch re-bakes; nothing is written to disk.
struct PL_TERRAINPLUGIN_DLL plTerrainTilePreviewMsg
{
  static constexpr const char* s_szWhatToDo = "Terrain.TilePreview";

  /// Drop the override: the component bakes from its images again.
  static constexpr const char* s_szClearWhatToDo = "Terrain.ClearPreview";

  plUuid m_Component;          ///< the editor GUID of the plTerrainHeightfieldComponent
  plTerrainTileRegion m_Region; ///< empty with s_szClearWhatToDo

  void ToBuffer(plDynamicArray<plUInt8>& out_buffer) const;
  plResult FromBuffer(plArrayPtr<const plUInt8> buffer);
};
