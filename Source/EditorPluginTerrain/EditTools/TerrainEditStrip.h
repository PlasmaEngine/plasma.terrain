#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <EditorUi/Runtime.h>

class plEditorUiContent;
class plEditorUiEngineViewPanel;
class plEngineViewWidget;
class plTerrainEditContext;
struct plTerrainEditEvent;

/// \brief The Terrain mode's strip in a viewport's top-left corner, drawn by the engine UI over the view: the tabs
/// (Sculpt, Paint, Holes, Tiles), the brushes of the tab with their keys, in the Paint tab the layer a stroke paints
/// with its texture, the import, export and new-terrain dialogs and Done; a row of sliders for the radius, strength
/// and falloff (in the Paint tab the layer panel has them, plTerrainLayerPanel); and the info line.
///
/// One strip follows each view of the window while the mode is active. It polls the context every 100 ms.
class plTerrainEditStrip
{
  PL_DISALLOW_COPY_AND_ASSIGN(plTerrainEditStrip);

public:
  plTerrainEditStrip(plEngineViewWidget* pView, plTerrainEditContext* pContext);
  ~plTerrainEditStrip();

  /// Does what clicking the chip does ("Strip.<name>").
  void ActivateChip(plStringView sChip);

private:
  void TerrainEditEventHandler(const plTerrainEditEvent& e);
  void ViewDestroyingHandler(plEngineViewWidget& ref_view);
  void Poll();
  void ReadSliders();
  void WriteSliders();

  bool FollowPanel();
  void Detach();
  float GetAvailableWidth() const;
  void Rebuild();

  plEngineViewWidget* m_pView = nullptr;
  plTerrainEditContext* m_pContext = nullptr;
  plEditorUiEngineViewPanel* m_pPanel = nullptr;
  plEditorUiContent* m_pContent = nullptr;
  plEventSubscriptionID m_ViewSubscription = 0;
  plEditorUiTimerGroup m_Timers;

  float m_fShownRadius = -1.0f;
  float m_fShownStrength = -1.0f;
  float m_fShownFalloff = -1.0f;

  plString m_sLayout;
  float m_fBuiltWidth = 0.0f;
};
