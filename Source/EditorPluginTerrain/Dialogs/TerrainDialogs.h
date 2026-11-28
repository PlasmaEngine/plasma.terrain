#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <Foundation/Math/Vec3.h>
#include <Foundation/Strings/String.h>
#include <Foundation/Types/ArrayPtr.h>
#include <Foundation/Types/Status.h>

class plGameObjectDocument;

/// \brief New Terrain, Import Heightmap and Export Heightmap: the dialogs, and what they do, callable without them (MCP
/// tools, tests).
///
/// In a partitioned scene every tile is one cell of the active partition, sized to the partition's cells, and is created
/// in that cell (D3). Elsewhere the tiles are root objects of the active layer. Each operation is one undo step; in a
/// partition the step is linked across the cells it touched.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainDialogs
{
public:
  struct NewTerrainDesc
  {
    plInt32 m_iFirstX = 0;     ///< the first tile on the grid of tile size (or of the partition's cells)
    plInt32 m_iFirstY = 0;
    plUInt32 m_uiTilesX = 2;
    plUInt32 m_uiTilesY = 2;
    float m_fTileSize = 128.0f; ///< metres; the partition's cell size in partition mode
    plUInt32 m_uiCells = 256;   ///< cells per tile side: 32, 64, 128, 256 or 512
    float m_fHeight = 0.0f;     ///< the tiles' Z
  };

  struct ImportDesc
  {
    plString m_sFile;           ///< 16-bit PNG, TIFF, DDS, EXR (first channel) or RAW r16
    plUInt32 m_uiRawWidth = 0;  ///< RAW only; 0 for a square file
    float m_fMinHeight = 0.0f;  ///< the image's 0 in metres
    float m_fMaxHeight = 256.0f; ///< the image's 1 in metres
    NewTerrainDesc m_Grid;      ///< where the tiles go; the map is resampled to tiles * cells + 1 samples
    bool m_bUpdateExisting = true; ///< tiles already at a grid position get the new heights (an undoable edit)
  };

  struct ExportDesc
  {
    plString m_sFile; ///< .r16 / .raw (16 bit, over the heights' range) or .dds (32-bit float metres)
  };

  /// One heightfield tile to create: an object named Tile_<x>_<y> at the position, with a heightfield component.
  struct TileDesc
  {
    plInt32 m_iX = 0; ///< on the grid of tile size; the partition cell in partition mode
    plInt32 m_iY = 0;
    plVec3 m_vPosition = plVec3::MakeZero();
    plUInt32 m_uiCells = 256;
    float m_fSize = 128.0f;
    plString m_sHeightImage; ///< empty: flat until its first edit
    float m_fHeightScale = 1.0f;
    plString m_sMaterial; ///< empty: the package's HeightfieldTerrain material
    plUInt8 m_uiBaseLayer = 0;
    bool m_bEnableCollider = true;
  };

  /// Adds the tile objects inside the caller's transaction. In partition mode each goes to its grid cell, created if needed.
  static plStatus CreateTiles(plGameObjectDocument* pDocument, plArrayPtr<const TileDesc> tiles);

  static void NewTerrain(plGameObjectDocument* pDocument);
  static void ImportHeightmap(plGameObjectDocument* pDocument);
  static void ExportHeightmap(plGameObjectDocument* pDocument);

  static plStatus CreateNewTerrain(plGameObjectDocument* pDocument, const NewTerrainDesc& desc, plString& out_sReport);
  static plStatus Import(plGameObjectDocument* pDocument, const ImportDesc& desc, plString& out_sReport);
  static plStatus Export(plGameObjectDocument* pDocument, const ExportDesc& desc, plString& out_sReport);

  /// The partition's cell size when the document is in partition mode, else 0.
  static float GetPartitionCellSize(plGameObjectDocument* pDocument);
};
