#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <TerrainPlugin/Editing/TerrainBrushPreset.h>

/// \brief The pattern a brush preset names: a built-in shape, or the grey values of a 2D texture asset's source image
/// (its alpha when the image has one, else its luminance), at most 512 texels across. Texture patterns are read once
/// per file and kept until the file changes.
///
/// Returns false when the brush names a texture that cannot be read; out_pattern is a built-in Cells pattern then.
PL_EDITORPLUGINTERRAIN_DLL bool plTerrainBuildPattern(const plTerrainBrushPreset& preset, plTerrainPattern& out_pattern);
