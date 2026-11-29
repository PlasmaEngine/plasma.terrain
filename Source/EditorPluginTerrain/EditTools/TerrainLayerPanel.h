#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <EditorPluginTerrain/EditTools/TerrainSidePanel.h>
#include <EditorUi/Runtime.h>
#include <Foundation/Containers/Map.h>

class plEditorUiContent;
class plEditorUiEngineViewPanel;
class plEngineViewWidget;
class plTerrainEditContext;
struct plTerrainEditEvent;
struct plEditorUiPointerEvent;

/// \brief The Terrain mode's side panel, docked along a viewport's right edge and drawn by the engine UI over the view:
/// the Layers panel in the Paint tab and the Brushes panel in the Sculpt tab, both built by plTerrainSidePanel.
///
/// Brushes: the built-in brushes and the project's Terrain Brush assets with their thumbnails and keys 1 to 8, "+ New
/// brush" and "Save to asset", and the active brush's own settings above Radius, Strength and Softness.
///
/// Layers:
///
/// One row per paint layer (plTerrainEditContext::GetPanelLayers()), in slot order: its key (1 to 8), the layer's
/// texture as a thumbnail (its colour when the material names no image), its name, slot and coverage, and a lock that
/// keeps its weight while other layers are painted. The base layer is the last row: what unpainted ground shows, never
/// locked. A click on a row paints with that layer. Under the rows, the brush's Radius, Strength and Softness.
///
/// » in the header collapses the panel to a 30 px tab at the view's edge that shows the active layer; « or a click on
/// the tab brings it back. Which way it was left is remembered (plTerrainEditSettings::m_bLayerPanelCollapsed, m_bBrushPanelCollapsed).
///
/// A card follows the cursor over the terrain with the layers under the brush, strongest first.
///
/// While Space is held (plTerrainEditContext::OpenRing()), the quick-pick ring shows around the brush in the view it
/// opened in: the layers' textures on a circle, the base layer at the top and the active one outlined; its centre has
/// the brush's sliders. A one-line legend of the Paint tab's keys sits in the view's bottom-left corner.
///
/// One panel follows each view of the window while the mode is active; it shows in the Paint tab only.
class plTerrainLayerPanel
{
  PL_DISALLOW_COPY_AND_ASSIGN(plTerrainLayerPanel);

public:
  plTerrainLayerPanel(plEngineViewWidget* pView, plTerrainEditContext* pContext);
  ~plTerrainLayerPanel();

  /// How much of a view's right edge the panel takes in the context's state, in logical units (0 outside the Paint tab).
  static float GetWidth(const plTerrainEditContext& context);

  /// Does what clicking the element does ("Layers.<name>").
  void Activate(plStringView sElement);

private:
  void TerrainEditEventHandler(const plTerrainEditEvent& e);
  void ViewDestroyingHandler(plEngineViewWidget& ref_view);
  void Poll();
  /// The slider values a content shows, to tell its own drags from the context's changes.
  struct ShownSliders
  {
    float m_fRadius = -1.0f;
    float m_fStrength = -1.0f;
    float m_fFalloff = -1.0f;
  };

  void ReadSliders(plEditorUiContent* pContent, ShownSliders& ref_shown);
  void WriteSliders(plEditorUiContent* pContent, ShownSliders& ref_shown);
  bool FilterRingPointer(const plEditorUiPointerEvent& e);

  bool FollowPanel();
  void Detach();
  plString ComputeLayout() const;
  void Rebuild();
  void FillDesc(plTerrainSidePanelDesc& out_desc, plTerrainSidePanelRow& out_active) const;
  void WriteBrushSettings();
  void ReadBrushSettings();
  void RebuildCard();
  void PlaceCard();
  void RebuildRing();
  void RebuildLegend();

  plEngineViewWidget* m_pView = nullptr;
  plTerrainEditContext* m_pContext = nullptr;
  plEditorUiEngineViewPanel* m_pPanel = nullptr;
  plEditorUiContent* m_pContent = nullptr;
  plEditorUiContent* m_pCard = nullptr;
  plEditorUiContent* m_pRing = nullptr;
  plEditorUiContent* m_pLegend = nullptr;
  plEventSubscriptionID m_ViewSubscription = 0;
  plEditorUiTimerGroup m_Timers;

  plMap<plString, float> m_ShownSettings; ///< the brush settings' slider values the panel shows
  ShownSliders m_PanelSliders;
  ShownSliders m_RingSliders;

  plString m_sLayout;
  plString m_sCardLayout;
  plString m_sRingLayout;
  plString m_sLegendLayout;
  plVec2 m_vCardSize = plVec2::MakeZero();
};
