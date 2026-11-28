#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <Foundation/Strings/String.h>

class plTerrainBrushPreset;

/// \brief Small thumbnail images for the Terrain mode's panels and ring, written once into the temp folder
/// (PlasmaTerrain/Thumbnails) and found again by name; the panels show them through plEditorUiThumbnailCache.
namespace plTerrainThumbnails
{
  /// A 64 px copy of an image file (a layer's texture), remade when the file changes. Empty when it cannot be read.
  PL_EDITORPLUGINTERRAIN_DLL plString ForImage(plStringView sImageFile);

  /// The brush's disc (plTerrainBrushAssetDocument::DrawThumbnail), under a name that changes with sKey.
  PL_EDITORPLUGINTERRAIN_DLL plString ForBrush(const plTerrainBrushPreset& preset, plStringView sKey);
} // namespace plTerrainThumbnails
