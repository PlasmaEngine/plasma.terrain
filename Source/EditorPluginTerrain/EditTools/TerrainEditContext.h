#pragma once

#include <EditorEngineProcessFramework/Gizmos/GizmoHandle.h>
#include <EditorFramework/Gizmos/GizmoBase.h>
#include <EditorPluginTerrain/EditTools/TerrainLayerSource.h>
#include <EditorPluginTerrain/EditTools/TerrainTileStore.h>
#include <Foundation/Time/Time.h>
#include <TerrainPlugin/Editing/TerrainBrushPreset.h>
#include <TerrainPlugin/Editing/TerrainTileSet.h>

class plGameObjectDocument;
class plEngineViewWidget;
class plDocumentObjectManager;
class plSelectionManager;
class plTerrainEditContext;
class plObjectAccessorBase;
class plPartitionEditing;
struct plDocumentObjectStructureEvent;
struct plDocumentObjectPropertyEvent;
struct plSelectionManagerEvent;
struct plCommandHistoryEvent;

/// \brief Sent when what the Terrain strip shows changes: the brush, the targets or the info line.
struct plTerrainEditEvent
{
  const plTerrainEditContext* m_pContext = nullptr;
  bool m_bHoverOnly = false; ///< only the cursor moved (the readout card follows it); nothing else changed
};

/// \brief The tab of the Terrain mode.
struct plTerrainEditTab
{
  enum Enum : plUInt8
  {
    Sculpt,
    Paint,
    Holes,
    Tiles,
  };
};

/// \brief The brush of the Terrain mode. Remembered between sessions.
struct PL_EDITORPLUGINTERRAIN_DLL plTerrainEditSettings
{
  plTerrainEditTab::Enum m_Tab = plTerrainEditTab::Sculpt;
  plTerrainBrushOp::Enum m_SculptOp = plTerrainBrushOp::Raise; ///< Raise, Lower, Smooth, Flatten, Noise, Pattern or Erode
  plTerrainBrushOp::Enum m_PaintOp = plTerrainBrushOp::Paint;  ///< Paint or Erase
  plTerrainBrushOp::Enum m_HoleOp = plTerrainBrushOp::Hole;    ///< Hole or FillHole
  float m_fRadius = 8.0f;     ///< metres
  float m_fStrength = 0.5f;   ///< 0 to 1
  float m_fFalloff = 0.5f;    ///< 0 hard to 1 soft
  float m_fNoiseScale = 16.0f; ///< metres
  plTerrainBrushPreset m_Brush; ///< the settings of the Noise, Pattern and Erode brushes and the paint pattern
  plString m_sBrushAsset;       ///< the Terrain Brush asset the brush came from; empty for the built-in brushes
  plUInt8 m_uiLayer = 1;      ///< the layer Paint adds
  plUInt32 m_uiLockedLayers = 0; ///< bit N: Paint and Erase keep layer N's weight (layers 0 to 31)
  bool m_bShowLayer = false;  ///< the info line lists the picked layer's coverage
  bool m_bLayerPanelCollapsed = false; ///< the Paint tab's layer panel is a slim tab at the view's edge
  bool m_bBrushPanelCollapsed = false; ///< the Sculpt tab's brushes panel likewise

  static constexpr float s_fMinRadius = 0.5f;
  static constexpr float s_fMaxRadius = 512.0f;

  /// The operation of the active tab.
  plTerrainBrushOp::Enum GetOp() const;

  void Load();
  void Save() const;
};

/// \brief The input of the Terrain mode: sculpts, paints and cuts holes in the heightfields in the views.
///
/// The targets are the selected heightfields (and those below selected objects), or every heightfield of the scene and
/// its loaded layers when nothing is selected. In a partitioned scene that is every tile of the loaded cells; tiles of
/// other layers are read (the brush and Smooth see them) but only edited while their layer is active.
///
/// The brush is a circle on the ground under the cursor:
/// - LMB drag applies the brush of the active tab; Ctrl inverts it (Raise and Lower, Paint and Erase, Hole and Fill),
///   Shift smooths while held. Ctrl+click with Flatten takes the height under the cursor as the target; otherwise the
///   stroke flattens to the height where it started. Alt and the other buttons stay with the camera.
/// - [ and ] change the radius, Shift+[ and Shift+] the strength, Ctrl+[ and Ctrl+] the softness; Ctrl+wheel the
///   radius, Shift+wheel the strength.
/// - 1 to 5 pick the brush of the Sculpt and Holes tabs; in the Paint tab 1 to 8 pick the layer panel's rows
///   (plTerrainLayerPanel). Q, W, E and R pick the tabs, Esc leaves.
/// - Paint and Erase keep the weight of locked layers (SetLayerLocked()).
/// - The Tiles tab (R) outlines the free grid slot under the cursor beside the tiles; a click adds a tile there (AddTile()).
///
/// While a stroke runs, each tile it touches is previewed in the engine process (plTerrainTilePreviewMsg) at most every
/// 33 ms. The end of the stroke is one undo step over every tile (plTerrainTileEditCommand); nothing is written to disk
/// until the document saves (plTerrainTileStore).
class PL_EDITORPLUGINTERRAIN_DLL plTerrainEditContext : public plGizmo
{
  PL_ADD_DYNAMIC_REFLECTION(plTerrainEditContext, plGizmo);

public:
  plTerrainEditContext();
  ~plTerrainEditContext();

  void Begin(plGameObjectDocument* pDocument);
  void End();
  bool IsEditing() const { return m_pDocument != nullptr; }
  plGameObjectDocument* GetDocument() const { return m_pDocument; }

  const plTerrainEditSettings& GetSettings() const { return m_Settings; }
  void SetTab(plTerrainEditTab::Enum tab);
  void SetOp(plTerrainBrushOp::Enum op);
  void SetRadius(float fRadius);
  void SetStrength(float fStrength);
  void SetFalloff(float fFalloff);
  void SetLayer(plUInt8 uiLayer);
  void SetNoiseScale(float fScale);

  /// Flatten's target height (world Z) for the next strokes; cleared by ClearFlattenTarget(), then strokes flatten to
  /// where they start.
  void SetFlattenTarget(float fHeight);
  void ClearFlattenTarget();
  bool HasFlattenTarget() const { return m_bHasFlattenTarget; }
  float GetFlattenTarget() const { return m_fFlattenTarget; }

  /// Adds a tile at the grid slot (in tiles from the world origin) beside the others, made like a neighbouring tile: the
  /// same size, cells, material, base layer, collision and height scale, with heights that continue the neighbours'
  /// edges, so the shared edge matches exactly. One undo step.
  plStatus AddTile(plInt32 iX, plInt32 iY);

  plUInt32 GetTargetCount() const { return m_Targets.GetCount(); }
  plUInt32 GetEditableCount() const;

  /// The name and colour of a paint layer, from the targets' material (plTerrainLayerSource).
  plTerrainLayerInfo GetLayerInfo(plUInt8 uiLayer) const;

  /// The base layer of the first editable target: what Erase paints back.
  plUInt8 GetBaseLayer() const;

  /// The layers painted on the targets, strongest first (index, share of the vertices 0 to 1), at most \a uiMax.
  void GetLayerCoverage(plDynamicArray<plUInt8>& out_layers, plDynamicArray<float>& out_shares, plUInt32 uiMax) const;

  /// The share of the targets' vertices a layer covers, 0 to 1.
  float GetLayerShare(plUInt8 uiLayer) const;

  /// The rows of the layer panel, in slot order, the base layer left out (it is the panel's last row): the layers the
  /// material names, the ones painted on the targets and the one Paint adds. Keys 1 to 8 pick the first eight.
  void GetPanelLayers(plDynamicArray<plUInt8>& out_layers) const;

  /// Locked layers keep their weight while Paint and Erase add others (layers 0 to 31; the base layer cannot be locked).
  bool IsLayerLocked(plUInt8 uiLayer) const;
  void SetLayerLocked(plUInt8 uiLayer, bool bLocked);

  /// Collapses the layer panel to a tab at the view's edge, or brings it back. Remembered between sessions.
  void SetLayerPanelCollapsed(bool bCollapsed);

  /// The side panel of the active tab (Layers in Paint, Brushes in Sculpt): collapsed to its tab or not, remembered
  /// per panel.
  bool IsSidePanelCollapsed() const { return m_Settings.m_Tab == plTerrainEditTab::Sculpt ? m_Settings.m_bBrushPanelCollapsed : m_Settings.m_bLayerPanelCollapsed; }
  void SetSidePanelCollapsed(bool bCollapsed);

  /// \name Layers and the terrain material
  ///
  /// The layers' textures live in the terrain material's texture arrays (base colour, normal). The package's default
  /// material is read-only, so the first layer added to a terrain gives it a material and arrays of its own next to the
  /// scene (<Scene>_Terrain/Terrain Layers*), which every tile then uses.
  ///@{

  /// The material the targets use (an asset GUID), and whether it belongs to the project (it can take new layers).
  plString GetMaterial() const { return m_sLayerMaterial; }
  bool IsMaterialInProject() const;

  /// Gives every target tile another material, as one undo step.
  plStatus SetMaterial(plStringView sMaterial);

  /// Adds a layer from a 2D texture asset (its source image; a "<name>_normal" image next to it becomes its normal map)
  /// in the next free slot, and makes it the layer Paint adds. Saves the material and its arrays.
  plStatus AddLayer(const plUuid& textureAsset, plUInt8& out_uiLayer);

  /// Deletes a layer: every target gives its weight to the base layer (one undo step), and the slot is freed in the
  /// terrain's own material (not undoable; the package material is left as it is).
  plStatus RemoveLayer(plUInt8 uiLayer);

  /// Opens the material, or the texture asset a layer's image belongs to, in its own window.
  plStatus OpenMaterial();
  plStatus OpenLayerTexture(plUInt8 uiLayer);
  ///@}

  /// \name Brushes
  ///
  /// The Sculpt tab's Brushes panel lists the built-in brushes (Raise to Erode) and then the project's Terrain Brush
  /// assets by name; keys 1 to 8 pick its first eight rows. Using an asset copies its settings into the mode's brush;
  /// changing them afterwards changes only the mode until SaveBrushToAsset().
  ///@{

  struct BrushRow
  {
    plTerrainBrushOp::Enum m_Kind = plTerrainBrushOp::Raise;
    plString m_sAsset;     ///< asset GUID; empty for a built-in brush
    plString m_sName;
    plString m_sThumbnail; ///< the asset's thumbnail file; empty for built-ins
  };

  void GetBrushRows(plDynamicArray<BrushRow>& out_rows) const;
  plStatus UseBrush(const BrushRow& row);

  /// The active row of GetBrushRows(): the asset in use, else the built-in brush of the sculpt op.
  bool IsBrushRowActive(const BrushRow& row) const;

  /// Saves the mode's brush as a new Terrain Brush asset in the project's "Terrain Brushes" folder.
  plStatus SaveBrushAsNew(plString& out_sAsset);

  /// Writes the mode's brush into the asset it came from.
  plStatus SaveBrushToAsset();

  /// The brush's own settings in the panel, by id: sliders (0 to 1, with their value text) and choices (cycled).
  struct BrushSetting
  {
    const char* m_szId;
    const char* m_szLabel;
    bool m_bChoice = false;
    const char* m_szTooltip;
  };
  static void GetBrushSettings(plTerrainBrushOp::Enum kind, plDynamicArray<BrushSetting>& out_settings);
  float GetBrushSettingValue(plStringView sId) const;
  plString GetBrushSettingText(plStringView sId) const;
  void SetBrushSettingValue(plStringView sId, float fValue);
  void CycleBrushChoice(plStringView sId);

  /// Replaces the brush's own settings (Radius, Strength and Softness stay the mode's).
  void SetBrush(const plTerrainBrushPreset& brush);

  /// The pattern the brush uses (built when its pattern settings change).
  const plTerrainPattern& GetBrushPattern() const;
  ///@}

  /// \name The quick-pick ring
  ///
  /// Holding Space in the Paint tab opens a ring of the layers around the brush (plTerrainLayerPanel draws it): the
  /// base layer at the top, the panel's rows clockwise after it. Releasing Space over a layer picks it; over the centre
  /// or outside, the layer stays. A click on a layer picks it and keeps the ring open, and so do 1 to 8. Esc closes it
  /// and takes back the brush changes made while it was open.
  ///@{

  bool IsRingOpen() const { return m_bRingOpen; }
  plEngineViewWidget* GetRingView() const { return m_bRingOpen ? m_pRingView : nullptr; }
  plVec2 GetRingCenter() const { return m_vRingCenter; } ///< logical units of the ring's view

  /// The ring's entries in order, clockwise from the top. Paint tab: layers, the base layer first, then
  /// GetPanelLayers(). Sculpt tab: indices into GetBrushRows(). PickRingLayer() takes the same values.
  void GetRingLayers(plDynamicArray<plUInt8>& out_layers) const;

  /// The ring entry at a position in the ring's view, -1 over the centre or outside.
  plInt32 FindRingEntry(const plVec2& vViewPosition) const;

  /// Where entry uiEntry of uiCount sits, relative to the ring's centre.
  static plVec2 GetRingEntryOffset(plUInt32 uiEntry, plUInt32 uiCount);

  /// Opens the ring around the brush in the view the cursor is over; false where there is no brush.
  bool OpenRing();

  /// Opens the ring at a position of a view (logical units), for automation; false outside the Paint tab.
  bool OpenRingAt(plEngineViewWidget* pView, const plVec2& vPosition);

  /// Paints with a ring entry's layer (Erase for the base layer). The ring stays open.
  void PickRingLayer(plUInt8 uiLayer);

  /// bPickUnderCursor picks the entry under the cursor first; bRevert takes back the brush changes made in the ring.
  void CloseRing(bool bPickUnderCursor, bool bRevert);

  static constexpr float s_fRingRadius = 125.0f;   ///< from the centre to the entries' centres, logical units
  static constexpr float s_fRingEntrySize = 56.0f; ///< the entries' diameter
  ///@}

  /// The layers at the vertex under the brush, strongest first, with their share 0 to 1. Empty off the terrain and in
  /// a hole (out_bHole).
  void GetUnderBrush(plDynamicArray<plUInt8>& out_layers, plDynamicArray<float>& out_shares, bool& out_bHole) const;

  /// The view the cursor was last over, and where in it (logical units); null when it is not over the terrain.
  plEngineViewWidget* GetHoverView() const { return m_Hover.m_bValid ? m_pHoverView : nullptr; }
  plVec2 GetMousePosition() const { return m_vMouse; }

  /// The info line of the strip: targets, what a click does, problems, the last stroke's cost.
  const plString& GetInfoText() const { return m_sInfo; }

  /// Re-reads the targets after edits made elsewhere. The strip polls it.
  void Update();

  /// Asked to leave the mode (Esc, the strip's Done chip).
  plEvent<const plTerrainEditContext&> m_ExitRequested;

  static plEvent<const plTerrainEditEvent&> s_Events;

  /// For tests and automation: one stroke through world-space points (XY; Z is taken from the terrain), as a drag
  /// along them would apply it, with the brush of the active tab. One undo step. Fails when no target is under the first
  /// point.
  plStatus PaintStroke(plArrayPtr<const plVec2> points);

  /// The height of the targets at a world XY, as the brush sees it.
  bool SampleHeight(plVec2 vPosition, float& out_fHeight) const;

  /// How long the last stroke's dabs took on the CPU, and how many there were.
  plTime GetLastStrokeTime() const { return m_LastStrokeTime; }
  plUInt32 GetLastStrokeDabs() const { return m_uiLastStrokeDabs; }

protected:
  virtual plEditorInput DoMousePressEvent(const plEditorInputEvent& e) override;
  virtual plEditorInput DoMouseReleaseEvent(const plEditorInputEvent& e) override;
  virtual plEditorInput DoMouseMoveEvent(const plEditorInputEvent& e) override;
  virtual plEditorInput DoWheelEvent(const plEditorInputEvent& e) override;
  virtual plEditorInput DoKeyPressEvent(const plEditorInputEvent& e) override;
  virtual plEditorInput DoKeyReleaseEvent(const plEditorInputEvent& e) override;
  virtual void DoFocusLost(bool bCancel) override;

  virtual void OnSetOwner(plEngineDocumentWindow* pOwnerWindow, plEngineViewWidget* pOwnerView) override;
  virtual void OnVisibleChanged(bool bVisible) override;
  virtual void OnTransformationChanged(const plTransform& transform) override;

private:
  struct Target
  {
    plUuid m_Component;
    plUuid m_Object;
    plUuid m_Cell;                       ///< the partition cell that owns it, in partition mode
    plString m_sName;
    plString m_sProblem;                 ///< why it is not edited; empty when it is
    plSharedPtr<plTerrainTileStore::Tile> m_pTile;
    plUInt32 m_uiSetIndex = plInvalidIndex;

    // stroke
    bool m_bTouched = false;
    plTerrainTileData m_Before;          ///< the tile when the stroke first reached it
    plTerrainDirtyRect m_StrokeRect;
    plTerrainDirtyRect m_PreviewRect;    ///< changed since the last preview
  };

  struct Hit
  {
    bool m_bValid = false;
    plVec3 m_vPosition = plVec3::MakeZero();
    plVec3 m_vNormal = plVec3(0, 0, 1);
  };

  // targets
  void Refresh();
  void CollectComponents(const plDocumentObject* pObject, plDynamicArray<const plDocumentObject*>& inout_components) const;
  void CollectAll(const plDocumentObjectManager* pManager, plDynamicArray<const plDocumentObject*>& inout_components) const;
  void UpdateCoverage();

  // brush
  plTerrainBrushOp::Enum GetEffectiveOp(plUInt8 uiModifiers) const;
  plTerrainBrushStamp MakeStamp(const plVec2& vCenter, plTerrainBrushOp::Enum op) const;
  Hit Raycast(const plVec2& vView) const;

  // tiles
  bool FindTileSlot(const plVec2& vView, plInt32& out_iX, plInt32& out_iY) const;
  bool IsSlotFree(plInt32 iX, plInt32 iY) const;
  const Target* GetReferenceTarget() const;
  bool CommitTarget(Target& ref_target, plObjectAccessorBase* pAccessor, plPartitionEditing* pPartition);

  // strokes
  void BeginStroke(const Hit& hit, plTerrainBrushOp::Enum op);
  void ContinueStroke(const Hit& hit);
  void EndStroke(bool bCancel);
  void Dab(const plVec2& vCenter);
  void SendPreviews(bool bForce);

  // layers
  void UpdateLayerSource();
  plString ComputeUnderBrush() const; ///< "Dirt 62 % · Grass 38 %" at the hovered vertex; empty off the terrain

  // visuals
  void UpdateBrushVisuals();
  void UpdateInfoText();
  void Broadcast(bool bHoverOnly = false);
  void Notify();

  // document events
  void Subscribe();
  void Unsubscribe();
  void StructureEventHandler(const plDocumentObjectStructureEvent& e);
  void PropertyEventHandler(const plDocumentObjectPropertyEvent& e);
  void SelectionEventHandler(const plSelectionManagerEvent& e);

  plGameObjectDocument* m_pDocument = nullptr;
  const plDocumentObjectManager* m_pObjectManager = nullptr;
  const plSelectionManager* m_pSelectionManager = nullptr;
  plTerrainEditSettings m_Settings;
  plDynamicArray<Target> m_Targets;
  plTerrainTileSet m_TileSet;
  plUniquePtr<plTerrainLayerSource> m_pLayerSource;
  plString m_sLayerMaterial; ///< the material m_pLayerSource was made for
  plString m_sUnderBrush;
  plHybridArray<plUInt8, 8> m_CoverageLayers;
  plHybridArray<float, 8> m_CoverageShares;
  plUInt32 m_uiLoadedLayers = 0;
  bool m_bDirty = false;
  bool m_bOwnEdit = false;
  bool m_bTargetAll = false; ///< Refresh() takes every heightfield in view, whatever is selected (AddTile())
  plString m_sInfo;

  bool m_bHasFlattenTarget = false;
  float m_fFlattenTarget = 0.0f;

  // stroke
  bool m_bStroke = false;
  plTerrainBrushOp::Enum m_StrokeOp = plTerrainBrushOp::Raise;
  float m_fStrokeTarget = 0.0f;
  plVec2 m_vLastDab = plVec2::MakeZero();
  plTime m_LastPreview;
  plTime m_StrokeTime;
  plUInt32 m_uiStrokeDabs = 0;
  plTime m_LastStrokeTime;
  plUInt32 m_uiLastStrokeDabs = 0;
  plDynamicArray<plTerrainDirtyRect> m_DabDirty;

  // brushes
  void BrushChanged();
  mutable plTerrainPattern m_BrushPattern;
  mutable plString m_sBrushPatternKey; ///< the pattern settings m_BrushPattern was built for
  plUInt32 m_uiStrokeSeed = 1;
  bool m_bStrokeInvert = false; ///< Pattern with Ctrl: the stroke cuts the pattern in
  plVec2 m_vStrokeDirection = plVec2(1, 0);

  // ring
  bool m_bRingOpen = false;
  plEngineViewWidget* m_pRingView = nullptr;
  plVec2 m_vRingCenter = plVec2::MakeZero();
  float m_fRingRadius = 0.0f;   ///< the brush when the ring opened, for Esc
  float m_fRingStrength = 0.0f;
  float m_fRingFalloff = 0.0f;

  // cursor
  plEngineViewWidget* m_pHoverView = nullptr;
  plVec2 m_vMouse = plVec2::MakeZero();
  plUInt8 m_uiModifiers = 0;
  Hit m_Hover;
  plEngineGizmoHandle m_hBrush;
  plEngineGizmoHandle m_hBrushInner;
  plEngineGizmoHandle m_hBrushOff; ///< the parts of the ring over no terrain (an unloaded cell, a gap)
  bool m_bBrushOffTerrain = false;
  plEngineGizmoHandle m_hSlot; ///< the Tiles tab: the free slot under the cursor
  bool m_bSlotValid = false;
  plInt32 m_iSlotX = 0;
  plInt32 m_iSlotY = 0;

  plEventSubscriptionID m_StructureSubscription = 0;
  plEventSubscriptionID m_PropertySubscription = 0;
  plEventSubscriptionID m_SelectionSubscription = 0;
};
