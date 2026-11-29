#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <Foundation/Math/Color8UNorm.h>
#include <Foundation/Strings/String.h>
#include <Foundation/Types/UniquePtr.h>

/// \brief How the Terrain mode shows one paint layer: its name and a colour to recognise it by.
struct plTerrainLayerInfo
{
  plUInt8 m_uiIndex = 0;   ///< what the tiles' layer maps store
  plString m_sName;        ///< e.g. "Dirt 03"; "Layer 5" when the material says nothing about the layer
  plColorGammaUB m_Swatch; ///< the layer's average colour, or a fixed colour per index
  plString m_sTexture;     ///< the image the name and swatch come from; empty for the fallback
  plString m_sThumbnail;   ///< a small copy of that image for the panels (plTerrainThumbnails); empty for the fallback
};

/// \brief The paint layers of a terrain material, as the Terrain mode lists them.
///
/// The strip, the info line and the MCP tools ask this, never the material, so the layers can come from another kind of
/// material later (the material layer stack of PR #176) without touching them.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainLayerSource
{
public:
  virtual ~plTerrainLayerSource() = default;

  /// How many layer indices the material can show (32 for the slot material).
  virtual plUInt32 GetLayerCount() const = 0;

  virtual plTerrainLayerInfo GetLayer(plUInt8 uiIndex) const = 0;

  /// The source for a heightfield's material (an asset GUID or path; empty for none).
  static plUniquePtr<plTerrainLayerSource> Create(plStringView sMaterial);
};
