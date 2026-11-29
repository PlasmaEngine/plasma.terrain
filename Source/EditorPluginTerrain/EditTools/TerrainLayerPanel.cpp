#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/DocumentWindow/EngineViewWidget.h>
#include <EditorFramework/EngineShell/EngineViewPanel.h>
#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <EditorPluginTerrain/EditTools/TerrainEditUi.h>
#include <EditorFramework/Assets/EngineAssetPicker.h>
#include <EditorPluginTerrain/EditTools/TerrainLayerPanel.h>
#include <GuiFoundation/UIServices/UIServices.h>
#include <EditorUi/Content.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Tiles.h>
#include <EditorUi/Widgets.h>
#include <GameUiPlugin/Components/UiMessages.h>
#include <GameUiPlugin/Elements/UiElements.h>

namespace
{
  constexpr float s_fCardWidth = 180.0f;
  constexpr float s_fCardLineHeight = 18.0f;
  constexpr float s_fCardOffset = 18.0f;

  using plTerrainEditUi::Place;

  plUiText* Label(plUiElement* pParent, plStringView sText, float x, float y, float fWidth, float fHeight, plColorGammaUB color, plUInt32 uiFontSize)
  {
    plUiText* pText = plEditorUi::Text(pParent, sText);
    Place(pText, x, y, fWidth, fHeight);
    pText->m_uiFontSize = uiFontSize;
    pText->m_Color = color;
    pText->m_Overflow = plUiTextOverflow::Ellipsis;
    return pText;
  }

  class plEditorUiTerrainLayerContent : public plEditorUiContent
  {
  public:
    explicit plEditorUiTerrainLayerContent(plStringView sName)
      : plEditorUiContent(sName)
    {
    }

    plDelegate<void(plStringView)> m_OnElement;
    plDelegate<void()> m_OnUpdate;

  protected:
    void OnUiEvent(const plMsgUiEvent& event) override
    {
      const plStringView sId = event.m_sIdentifier.GetView();
      if (sId.StartsWith("Layers.") && m_OnElement.IsValid())
        m_OnElement(sId);
    }

    void OnUiUpdate() override
    {
      if (m_OnUpdate.IsValid())
        m_OnUpdate();
    }
  };

  /// "4 %" for a share, "<1 %" for a trace of a layer, so painted layers never read as 0 %.
  plString FormatShare(float fShare)
  {
    if (fShare > 0.0f && fShare < 0.005f)
      return "<1 %";
    return plTerrainEditUi::FormatPercent(fShare);
  }

  /// The colour a built-in brush's row shows, as the brush ring is drawn in the views.
  plColorGammaUB BrushSwatch(plTerrainBrushOp::Enum kind)
  {
    switch (kind)
    {
      case plTerrainBrushOp::Raise:
        return plColorGammaUB(96, 170, 96);
      case plTerrainBrushOp::Lower:
        return plColorGammaUB(214, 140, 72);
      case plTerrainBrushOp::Smooth:
        return plColorGammaUB(80, 176, 196);
      case plTerrainBrushOp::Flatten:
        return plColorGammaUB(206, 186, 84);
      case plTerrainBrushOp::Noise:
        return plColorGammaUB(150, 150, 170);
      case plTerrainBrushOp::Pattern:
        return plColorGammaUB(130, 160, 210);
      case plTerrainBrushOp::Erode:
        return plColorGammaUB(170, 128, 90);
      default:
        return plColorGammaUB(128, 128, 128);
    }
  }

  bool ParseIndex(plStringView sElement, plStringView sPrefix, plUInt8& out_uiIndex)
  {
    if (!sElement.StartsWith(sPrefix))
      return false;

    plStringView sNumber = sElement;
    sNumber.Shrink(sPrefix.GetElementCount(), 0);
    plUInt32 uiIndex = 0;
    if (plConversionUtils::StringToUInt(sNumber, uiIndex).Failed() || uiIndex > 255)
      return false;

    out_uiIndex = static_cast<plUInt8>(uiIndex);
    return true;
  }
} // namespace

float plTerrainLayerPanel::GetWidth(const plTerrainEditContext& context)
{
  const plTerrainEditTab::Enum tab = context.GetSettings().m_Tab;
  if (!context.IsEditing() || (tab != plTerrainEditTab::Paint && tab != plTerrainEditTab::Sculpt))
    return 0.0f;

  return context.IsSidePanelCollapsed() ? plTerrainSidePanel::TabWidth : plTerrainSidePanel::PanelWidth;
}

plTerrainLayerPanel::plTerrainLayerPanel(plEngineViewWidget* pView, plTerrainEditContext* pContext)
  : m_pView(pView)
  , m_pContext(pContext)
{
  plTerrainEditContext::s_Events.AddEventHandler(plMakeDelegate(&plTerrainLayerPanel::TerrainEditEventHandler, this));
  m_ViewSubscription = m_pView->m_Destroying.AddEventHandler(plMakeDelegate(&plTerrainLayerPanel::ViewDestroyingHandler, this));

  m_Timers.Start(plTime::MakeFromMilliseconds(100), [this]()
    { Poll(); }, true);

  FollowPanel();
  Rebuild();
}

plTerrainLayerPanel::~plTerrainLayerPanel()
{
  m_Timers.StopAll();
  Detach();

  if (m_pView != nullptr)
    m_pView->m_Destroying.RemoveEventHandler(m_ViewSubscription);

  plTerrainEditContext::s_Events.RemoveEventHandler(plMakeDelegate(&plTerrainLayerPanel::TerrainEditEventHandler, this));
}

void plTerrainLayerPanel::ViewDestroyingHandler(plEngineViewWidget& ref_view)
{
  PL_IGNORE_UNUSED(ref_view);

  Detach();
  m_pView = nullptr;
  m_ViewSubscription = 0;
}

bool plTerrainLayerPanel::FollowPanel()
{
  plEditorUiEngineViewPanel* pPanel = m_pView != nullptr ? plEditorUiEngineViewPanel::FindForView(m_pView) : nullptr;
  if (pPanel == m_pPanel)
    return m_pPanel != nullptr;

  m_pPanel = pPanel;
  m_pContent = nullptr;
  m_pCard = nullptr;
  m_pRing = nullptr;
  m_pLegend = nullptr;
  m_sLayout.Clear();
  m_sCardLayout.Clear();
  m_sRingLayout.Clear();
  m_sLegendLayout.Clear();

  if (m_pPanel == nullptr)
    return false;

  plEditorUiTerrainLayerContent* pContent = PL_DEFAULT_NEW(plEditorUiTerrainLayerContent, "Terrain.LayerPanel");
  pContent->m_OnElement = [this](plStringView sElement)
  {
    m_Timers.Start(plTime::MakeZero(), [this, sElement = plString(sElement)]()
      { Activate(sElement); });
  };
  pContent->m_OnUpdate = [this]()
  {
    ReadSliders(m_pContent, m_PanelSliders);
    ReadBrushSettings();
  };
  m_pContent = m_pPanel->AddChild(plUniquePtr<plEditorUiContent>(pContent, plFoundation::GetDefaultAllocator()));

  plEditorUiTerrainLayerContent* pCard = PL_DEFAULT_NEW(plEditorUiTerrainLayerContent, "Terrain.UnderBrush");
  m_pCard = m_pPanel->AddChild(plUniquePtr<plEditorUiContent>(pCard, plFoundation::GetDefaultAllocator()));

  plEditorUiTerrainLayerContent* pRing = PL_DEFAULT_NEW(plEditorUiTerrainLayerContent, "Terrain.LayerRing");
  pRing->m_OnElement = pContent->m_OnElement;
  pRing->m_OnUpdate = [this]()
  { ReadSliders(m_pRing, m_RingSliders); };
  m_pRing = m_pPanel->AddChild(plUniquePtr<plEditorUiContent>(pRing, plFoundation::GetDefaultAllocator()));

  plEditorUiTerrainLayerContent* pLegend = PL_DEFAULT_NEW(plEditorUiTerrainLayerContent, "Terrain.PaintKeys");
  m_pLegend = m_pPanel->AddChild(plUniquePtr<plEditorUiContent>(pLegend, plFoundation::GetDefaultAllocator()));

  m_PanelSliders = ShownSliders();
  m_RingSliders = ShownSliders();
  return true;
}

void plTerrainLayerPanel::Detach()
{
  if (m_pPanel != nullptr && m_pView != nullptr && plEditorUiEngineViewPanel::FindForView(m_pView) == m_pPanel)
  {
    if (m_pContent != nullptr)
      m_pPanel->RemoveChild(m_pContent);
    if (m_pCard != nullptr)
      m_pPanel->RemoveChild(m_pCard);
    if (m_pRing != nullptr)
      m_pPanel->RemoveChild(m_pRing);
    if (m_pLegend != nullptr)
      m_pPanel->RemoveChild(m_pLegend);
  }

  m_pPanel = nullptr;
  m_pContent = nullptr;
  m_pCard = nullptr;
  m_pRing = nullptr;
  m_pLegend = nullptr;
}

void plTerrainLayerPanel::Activate(plStringView sElement)
{
  plUInt8 uiLayer = 0;
  if (sElement == "Layers.Collapse")
  {
    m_pContext->SetSidePanelCollapsed(true);
  }
  else if (sElement == "Layers.Expand")
  {
    m_pContext->SetSidePanelCollapsed(false);
  }
  else if (sElement.StartsWith("Layers.Brush_"))
  {
    plHybridArray<plTerrainEditContext::BrushRow, 16> rows;
    m_pContext->GetBrushRows(rows);
    plUInt8 uiRow = 0;
    if (ParseIndex(sElement, "Layers.Brush_", uiRow) && uiRow < rows.GetCount())
    {
      const plStatus used = m_pContext->UseBrush(rows[uiRow]);
      if (used.Failed())
        plLog::Warning("Terrain: {}", used.m_sMessage);
    }
  }
  else if (sElement == "Layers.NewBrush")
  {
    plString sAsset;
    const plStatus saved = m_pContext->SaveBrushAsNew(sAsset);
    if (saved.Failed())
      plLog::Warning("Terrain: the brush was not saved: {}", saved.m_sMessage);
  }
  else if (sElement == "Layers.SaveBrush")
  {
    const plStatus saved = m_pContext->SaveBrushToAsset();
    if (saved.Failed())
      plLog::Warning("Terrain: the brush was not saved: {}", saved.m_sMessage);
  }
  else if (sElement == "Layers.AddLayer")
  {
    plEngineAssetPicker::Result picked;
    if (plEngineAssetPicker::PickAsset(nullptr, plUuid(), "CompatibleAsset_Texture_2D", picked, "Texture for the new terrain layer"))
    {
      plUInt8 uiNew = 0;
      const plStatus added = m_pContext->AddLayer(picked.m_Guid, uiNew);
      if (added.Failed())
        plEditorUiServices::MessageBoxWarning(plFmt("The layer was not added: {}", added.m_sMessage));
    }
  }
  else if (sElement == "Layers.OpenMaterial")
  {
    m_pContext->OpenMaterial().LogFailure();
  }
  else if (ParseIndex(sElement, "Layers.OpenLayer_", uiLayer))
  {
    const plStatus opened = m_pContext->OpenLayerTexture(uiLayer);
    if (opened.Failed())
      plEditorUiServices::MessageBoxWarning(plFmt("{}", opened.m_sMessage));
  }
  else if (ParseIndex(sElement, "Layers.DeleteLayer_", uiLayer))
  {
    const plTerrainLayerInfo info = m_pContext->GetLayerInfo(uiLayer);
    const plEditorUiMessageButton::Enum answer = plEditorUiServices::MessageBoxQuestion(
      plFmt("Delete the layer '{}'?\n\nEvery tile's ground painted with it shows the base layer again; Ctrl+Z brings the paint back.{}", info.m_sName,
        m_pContext->IsMaterialInProject() ? "\nIts slot in the terrain material is freed (that part is not undone)." : ""),
      plEditorUiMessageButton::Yes | plEditorUiMessageButton::Cancel, plEditorUiMessageButton::Cancel);
    if (answer == plEditorUiMessageButton::Yes)
    {
      const plStatus removed = m_pContext->RemoveLayer(uiLayer);
      if (removed.Failed())
        plEditorUiServices::MessageBoxWarning(plFmt("{}", removed.m_sMessage));
    }
  }
  else if (sElement.StartsWith("Layers.Choice_"))
  {
    plStringView sId = sElement;
    sId.Shrink(14, 0);
    m_pContext->CycleBrushChoice(sId);
  }
  else if (ParseIndex(sElement, "Layers.RingPick_", uiLayer))
  {
    m_pContext->PickRingLayer(uiLayer);
  }
  else if (ParseIndex(sElement, "Layers.Lock_", uiLayer))
  {
    m_pContext->SetLayerLocked(uiLayer, !m_pContext->IsLayerLocked(uiLayer));
  }
  else if (ParseIndex(sElement, "Layers.Row_", uiLayer))
  {
    m_pContext->SetLayer(uiLayer);
    m_pContext->SetOp(plTerrainBrushOp::Paint);
  }
}

void plTerrainLayerPanel::TerrainEditEventHandler(const plTerrainEditEvent& e)
{
  if (e.m_pContext != m_pContext)
    return;

  if (e.m_bHoverOnly)
  {
    PlaceCard();
    return;
  }

  // a slider drag only changes numbers: rebuilding would take the slider away from under the mouse
  if (ComputeLayout() != m_sLayout)
    Rebuild();
  else
  {
    WriteSliders(m_pContent, m_PanelSliders);
    WriteBrushSettings();
  }

  RebuildCard();
  RebuildRing();
  RebuildLegend();
  WriteSliders(m_pRing, m_RingSliders);
}

void plTerrainLayerPanel::Poll()
{
  const plEditorUiContent* pShown = m_pContent;
  if (FollowPanel() && m_pContent != pShown)
  {
    Rebuild();
    RebuildCard();
    RebuildRing();
    RebuildLegend();
    return;
  }

  // the coverage changes with strokes and the height with the view
  if (m_pContent != nullptr && ComputeLayout() != m_sLayout)
    Rebuild();

  RebuildLegend();
}

void plTerrainLayerPanel::ReadSliders(plEditorUiContent* pContent, ShownSliders& ref_shown)
{
  if (pContent == nullptr || !pContent->IsReady() || !m_pContext->IsEditing() || ref_shown.m_fRadius < 0.0f)
    return;

  auto& board = pContent->GetSurface()->GetBlackboard();
  const float fRadius = board.GetEntryValue("Layers.RadiusSlider", ref_shown.m_fRadius).ConvertTo<float>();
  const float fStrength = board.GetEntryValue("Layers.StrengthSlider", ref_shown.m_fStrength).ConvertTo<float>();
  const float fFalloff = board.GetEntryValue("Layers.SoftnessSlider", ref_shown.m_fFalloff).ConvertTo<float>();

  if (fRadius != ref_shown.m_fRadius)
  {
    ref_shown.m_fRadius = fRadius;
    m_pContext->SetRadius(plTerrainEditUi::SliderToRadius(fRadius));
  }
  if (fStrength != ref_shown.m_fStrength)
  {
    ref_shown.m_fStrength = fStrength;
    m_pContext->SetStrength(fStrength);
  }
  if (fFalloff != ref_shown.m_fFalloff)
  {
    ref_shown.m_fFalloff = fFalloff;
    m_pContext->SetFalloff(fFalloff);
  }
}

void plTerrainLayerPanel::WriteSliders(plEditorUiContent* pContent, ShownSliders& ref_shown)
{
  if (pContent == nullptr || !pContent->IsReady())
    return;

  const plTerrainEditSettings& settings = m_pContext->GetSettings();
  auto& board = pContent->GetSurface()->GetBlackboard();

  ref_shown.m_fRadius = plTerrainEditUi::RadiusToSlider(settings.m_fRadius);
  ref_shown.m_fStrength = settings.m_fStrength;
  ref_shown.m_fFalloff = settings.m_fFalloff;

  board.SetEntryValue("Layers.RadiusSlider", ref_shown.m_fRadius);
  board.SetEntryValue("Layers.StrengthSlider", ref_shown.m_fStrength);
  board.SetEntryValue("Layers.SoftnessSlider", ref_shown.m_fFalloff);
  board.SetEntryValue("Layers.RadiusText", plTerrainEditUi::FormatRadius(settings.m_fRadius));
  board.SetEntryValue("Layers.StrengthText", plTerrainEditUi::FormatPercent(settings.m_fStrength));
  board.SetEntryValue("Layers.SoftnessText", plTerrainEditUi::FormatPercent(settings.m_fFalloff));
}

bool plTerrainLayerPanel::FilterRingPointer(const plEditorUiPointerEvent& e)
{
  if (e.m_Type != plEditorUiPointerEvent::Type::Wheel || e.m_fWheel == 0.0f)
    return false;

  // the wheel over a slider steps it: fine, or coarse with Shift
  const bool bCoarse = e.HasModifier(plEditorUiPointerEvent::Shift);
  const float fSteps = e.m_fWheel > 0.0f ? 1.0f : -1.0f;
  const plTerrainEditSettings& s = m_pContext->GetSettings();

  if (e.m_sElement == "Layers.RadiusSlider")
    m_pContext->SetRadius(s.m_fRadius * plMath::Pow(bCoarse ? 1.25f : 1.05f, fSteps));
  else if (e.m_sElement == "Layers.StrengthSlider")
    m_pContext->SetStrength(s.m_fStrength + (bCoarse ? 0.1f : 0.02f) * fSteps);
  else if (e.m_sElement == "Layers.SoftnessSlider")
    m_pContext->SetFalloff(s.m_fFalloff + (bCoarse ? 0.1f : 0.02f) * fSteps);
  else
    return false;

  return true;
}

plString plTerrainLayerPanel::ComputeLayout() const
{
  const plTerrainEditSettings& s = m_pContext->GetSettings();

  plStringBuilder sLayout;
  sLayout.SetFormat("{}|{}|{}|{}|{}|{}|{}|{}|{}|", m_pContext->IsEditing(), (int)s.m_Tab, (int)s.m_PaintOp, (int)s.m_SculptOp, s.m_uiLayer, s.m_uiLockedLayers, m_pContext->GetBaseLayer(), m_pContext->IsSidePanelCollapsed(), s.m_sBrushAsset);
  sLayout.AppendFormat("{}|{}|", m_pContext->GetMaterial(), m_pContext->IsMaterialInProject());

  plHybridArray<plTerrainEditContext::BrushSetting, 8> settings;
  plTerrainEditContext::GetBrushSettings(s.GetOp(), settings);
  for (const plTerrainEditContext::BrushSetting& setting : settings)
  {
    if (setting.m_bChoice)
      sLayout.AppendFormat("{}={};", setting.m_szId, m_pContext->GetBrushSettingText(setting.m_szId));
  }

  if (s.m_Tab == plTerrainEditTab::Sculpt)
  {
    plHybridArray<plTerrainEditContext::BrushRow, 16> rows;
    m_pContext->GetBrushRows(rows);
    for (const plTerrainEditContext::BrushRow& row : rows)
      sLayout.AppendFormat("{}:{};", row.m_sAsset, row.m_sName);
  }

  if (m_pView != nullptr)
    sLayout.AppendFormat("{}|", plMath::RoundToInt(m_pView->GetViewportSize().y));

  plHybridArray<plUInt8, 32> layers;
  m_pContext->GetPanelLayers(layers);
  layers.PushBack(m_pContext->GetBaseLayer());
  for (plUInt8 uiLayer : layers)
  {
    const plTerrainLayerInfo info = m_pContext->GetLayerInfo(uiLayer);
    sLayout.AppendFormat("{}:{}:{}:{};", uiLayer, info.m_sName, info.m_sTexture, FormatShare(m_pContext->GetLayerShare(uiLayer)));
  }

  return sLayout;
}

void plTerrainLayerPanel::FillDesc(plTerrainSidePanelDesc& out_desc, plTerrainSidePanelRow& out_active) const
{
  const plTerrainEditSettings& s = m_pContext->GetSettings();

  if (s.m_Tab == plTerrainEditTab::Sculpt)
  {
    // the Brushes panel: the built-in brushes, then the project's Terrain Brush assets
    plHybridArray<plTerrainEditContext::BrushRow, 16> rows;
    m_pContext->GetBrushRows(rows);

    out_desc.m_sTitle = "Brushes";
    out_desc.m_sCollapseElement = "Layers.Collapse";
    plStringBuilder sCount;
    sCount.SetFormat(rows.GetCount() == 1 ? "{} brush" : "{} brushes", rows.GetCount());
    out_desc.m_sCount = sCount;

    for (plUInt32 i = 0; i < rows.GetCount(); ++i)
    {
      const plTerrainEditContext::BrushRow& brush = rows[i];
      plTerrainSidePanelRow& row = out_desc.m_Rows.ExpandAndGetRef();
      plStringBuilder sElement, sTip;
      sElement.SetFormat("Layers.Brush_{}", i);
      row.m_sElement = sElement;
      row.m_sName = brush.m_sName;
      row.m_sDetail = brush.m_sAsset.IsEmpty() ? "Built in" : "Terrain Brush asset";
      row.m_sThumbnailFile = brush.m_sThumbnail;
      row.m_Swatch = BrushSwatch(brush.m_Kind);
      row.m_uiKey = i < 8 ? i + 1 : 0;
      row.m_bActive = m_pContext->IsBrushRowActive(brush);
      if (row.m_uiKey > 0)
        sTip.SetFormat("Sculpt with {} (key {})", brush.m_sName, row.m_uiKey);
      else
        sTip.SetFormat("Sculpt with {}", brush.m_sName);
      row.m_sTooltip = sTip;
      if (row.m_bActive)
        out_active = row;
    }

    plTerrainSidePanelSetting& add = out_desc.m_Actions.ExpandAndGetRef();
    add.m_sLabel = "+ New brush";
    add.m_sElement = "Layers.NewBrush";
    add.m_sTooltip = "Save the brush as it is now as a new Terrain Brush asset";
    if (!s.m_sBrushAsset.IsEmpty())
    {
      plTerrainSidePanelSetting& save = out_desc.m_Actions.ExpandAndGetRef();
      save.m_sLabel = "Save to asset";
      save.m_sElement = "Layers.SaveBrush";
      save.m_sTooltip = "Write the brush's settings into its Terrain Brush asset";
    }

    out_desc.m_sNote = "Click a brush or press 1 to 8. Hold Space for the ring. Changes stay in the mode until Save to asset.";
  }
  else
  {
    // the Layers panel
    plHybridArray<plUInt8, 32> layers;
    m_pContext->GetPanelLayers(layers);
    const plUInt8 uiBase = m_pContext->GetBaseLayer();

    out_desc.m_sTitle = "Layers";
    out_desc.m_sCollapseElement = "Layers.Collapse";
    plStringBuilder sCount;
    sCount.SetFormat(layers.GetCount() + 1 == 1 ? "{} layer" : "{} layers", layers.GetCount() + 1);
    out_desc.m_sCount = sCount;

    auto layerRow = [&](plUInt8 uiLayer, plUInt32 uiKey, bool bBase) -> plTerrainSidePanelRow
    {
      const plTerrainLayerInfo info = m_pContext->GetLayerInfo(uiLayer);
      const float fShare = m_pContext->GetLayerShare(uiLayer);

      plTerrainSidePanelRow row;
      plStringBuilder s1, s2;
      row.m_sName = info.m_sName;
      row.m_sThumbnailFile = info.m_sThumbnail;
      row.m_Swatch = info.m_Swatch;
      row.m_uiKey = uiKey;
      row.m_fBar = fShare;
      if (bBase)
      {
        s1.SetFormat("Base \xC2\xB7 unpainted ground \xC2\xB7 {}", FormatShare(fShare));
        row.m_sDetail = s1;
        return row;
      }

      row.m_bActive = uiLayer == s.m_uiLayer && s.m_PaintOp == plTerrainBrushOp::Paint;
      s1.SetFormat("Slot {} \xC2\xB7 {}", uiLayer, FormatShare(fShare));
      row.m_sDetail = s1;
      s1.SetFormat("Layers.Row_{}", uiLayer);
      row.m_sElement = s1;
      if (uiKey > 0)
        s2.SetFormat("Paint {} (slot {}, key {})", info.m_sName, uiLayer, uiKey);
      else
        s2.SetFormat("Paint {} (slot {})", info.m_sName, uiLayer);
      row.m_sTooltip = s2;

      if (!info.m_sTexture.IsEmpty())
      {
        s1.SetFormat("Layers.OpenLayer_{}", uiLayer);
        row.m_sOpenElement = s1;
        s2.SetFormat("Open the texture asset of {}", info.m_sName);
        row.m_sOpenTooltip = s2;
      }
      s1.SetFormat("Layers.DeleteLayer_{}", uiLayer);
      row.m_sDeleteElement = s1;
      s2.SetFormat(m_pContext->IsMaterialInProject() ? "Delete {}: its ground shows the base layer again (undo brings the paint back) and its slot is freed" : "Delete {} from the tiles: its ground shows the base layer again (undo brings it back)", info.m_sName);
      row.m_sDeleteTooltip = s2;

      row.m_bLocked = m_pContext->IsLayerLocked(uiLayer);
      s1.SetFormat("Layers.Lock_{}", uiLayer);
      row.m_sLockElement = s1;
      s2.SetFormat(row.m_bLocked ? "{} is locked: painting other layers keeps its weight. Click to unlock" : "Lock {}: painting other layers keeps its weight", info.m_sName);
      row.m_sLockTooltip = s2;
      return row;
    };

    for (plUInt32 i = 0; i < layers.GetCount(); ++i)
      out_desc.m_Rows.PushBack(layerRow(layers[i], i < 8 ? i + 1 : 0, false));
    out_desc.m_FooterRows.PushBack(layerRow(uiBase, 0, true));

    out_active = layerRow(s.m_PaintOp == plTerrainBrushOp::Erase ? uiBase : s.m_uiLayer, 0, false);

    plTerrainSidePanelSetting& add = out_desc.m_Actions.ExpandAndGetRef();
    add.m_sLabel = "+ Add layer";
    add.m_sElement = "Layers.AddLayer";
    add.m_sTooltip = m_pContext->IsMaterialInProject() ? "Pick a texture for a new layer in the next free slot"
                                                       : "Pick a texture for a new layer. The terrain first gets a material of its own next to the scene; the package's stays as it is";
    plTerrainSidePanelSetting& open = out_desc.m_Actions.ExpandAndGetRef();
    open.m_sLabel = "Open material";
    open.m_sElement = "Layers.OpenMaterial";
    open.m_sTooltip = "Open the terrain material, with its texture arrays and layer slots";
    out_desc.m_sNote = "Click a row or press 1 to 8 to paint with it. A locked layer keeps its weight while you paint others.";
  }

  // the brush's own settings
  plHybridArray<plTerrainEditContext::BrushSetting, 8> settings;
  plTerrainEditContext::GetBrushSettings(s.GetOp(), settings);
  for (const plTerrainEditContext::BrushSetting& setting : settings)
  {
    plTerrainSidePanelSetting& row = out_desc.m_Settings.ExpandAndGetRef();
    row.m_sLabel = setting.m_szLabel;
    row.m_sTooltip = setting.m_szTooltip;
    row.m_bChoice = setting.m_bChoice;
    plStringBuilder sElement;
    if (setting.m_bChoice)
    {
      sElement.SetFormat("Layers.Choice_{}", setting.m_szId);
      row.m_sValueText = m_pContext->GetBrushSettingText(setting.m_szId);
    }
    else
    {
      sElement.SetFormat("Layers.Set_{}", setting.m_szId);
      plStringBuilder sText;
      sText.SetFormat("Layers.SetText_{}", setting.m_szId);
      row.m_sValueText = sText;
    }
    row.m_sElement = sElement;
  }
}

void plTerrainLayerPanel::Rebuild()
{
  if (m_pContent == nullptr || !m_pContent->IsReady())
    return;

  m_sLayout = ComputeLayout();

  const float fWidth = GetWidth(*m_pContext);
  const plVec2 vView = m_pView != nullptr ? m_pView->GetViewportSize() : plVec2(1024.0f, 768.0f);
  if (fWidth <= 0.0f || vView.x < fWidth + 120.0f)
  {
    m_pPanel->SetOverlayChild(*m_pContent, plRectFloat(0, 0, 0, 0), {});
    return;
  }

  auto& board = m_pContent->GetSurface()->GetBlackboard();
  const plTerrainEditSettings& s = m_pContext->GetSettings();

  plTerrainSidePanelDesc desc;
  plTerrainSidePanelRow active;
  FillDesc(desc, active);

  plUiPanel* pRoot = nullptr;
  if (m_pContext->IsSidePanelCollapsed())
  {
    plStringBuilder sTip;
    if (s.m_Tab == plTerrainEditTab::Sculpt)
      sTip.SetFormat("Sculpting with {}. Show the brushes panel (remembered)", active.m_sName);
    else
      sTip.SetFormat("{} {}. Show the layer panel (remembered)", s.m_PaintOp == plTerrainBrushOp::Erase ? "Erasing to" : "Painting", active.m_sName);
    pRoot = plTerrainSidePanel::BuildTab("Layers.Expand", desc.m_sTitle, sTip, active, vView, board);
  }
  else
  {
    m_ShownSettings.Clear();
    pRoot = plTerrainSidePanel::Build(desc, vView, board);
  }

  m_pContent->SetDocument(plEditorUi::Finish(pRoot));
  WriteSliders(m_pContent, m_PanelSliders);
  WriteBrushSettings();

  const plRectFloat rect(vView.x - fWidth, 0.0f, fWidth, vView.y);
  const plRectFloat cover(0.0f, 0.0f, fWidth, vView.y);
  m_pPanel->SetOverlayChild(*m_pContent, rect, plArrayPtr<const plRectFloat>(&cover, 1));
}

void plTerrainLayerPanel::WriteBrushSettings()
{
  if (m_pContent == nullptr || !m_pContent->IsReady())
    return;

  auto& board = m_pContent->GetSurface()->GetBlackboard();
  plHybridArray<plTerrainEditContext::BrushSetting, 8> settings;
  plTerrainEditContext::GetBrushSettings(m_pContext->GetSettings().GetOp(), settings);

  plStringBuilder sEntry;
  for (const plTerrainEditContext::BrushSetting& setting : settings)
  {
    if (setting.m_bChoice)
      continue;

    const float fValue = m_pContext->GetBrushSettingValue(setting.m_szId);
    m_ShownSettings[setting.m_szId] = fValue;
    sEntry.SetFormat("Layers.Set_{}", setting.m_szId);
    board.SetEntryValue(sEntry, fValue);
    sEntry.SetFormat("Layers.SetText_{}", setting.m_szId);
    board.SetEntryValue(sEntry, m_pContext->GetBrushSettingText(setting.m_szId));
  }
}

void plTerrainLayerPanel::ReadBrushSettings()
{
  if (m_pContent == nullptr || !m_pContent->IsReady() || !m_pContext->IsEditing())
    return;

  auto& board = m_pContent->GetSurface()->GetBlackboard();
  plStringBuilder sEntry;
  for (auto it = m_ShownSettings.GetIterator(); it.IsValid(); ++it)
  {
    sEntry.SetFormat("Layers.Set_{}", it.Key());
    const float fValue = board.GetEntryValue(plTempHashedString(sEntry.GetView()), it.Value()).ConvertTo<float>();
    if (fValue != it.Value())
    {
      it.Value() = fValue;
      m_pContext->SetBrushSettingValue(it.Key(), fValue);
    }
  }
}

void plTerrainLayerPanel::RebuildCard()
{
  using namespace plEditorUi;

  if (m_pCard == nullptr || !m_pCard->IsReady())
    return;

  plHybridArray<plUInt8, 3> layers;
  plHybridArray<float, 3> shares;
  bool bHole = false;
  m_pContext->GetUnderBrush(layers, shares, bHole);

  const bool bShow = GetWidth(*m_pContext) > 0.0f && (bHole || !layers.IsEmpty());

  plStringBuilder sLayout;
  sLayout.SetFormat("{}|{}|", bShow, bHole);
  for (plUInt32 i = 0; i < layers.GetCount(); ++i)
    sLayout.AppendFormat("{}:{}:{};", layers[i], m_pContext->GetLayerInfo(layers[i]).m_sName, plMath::RoundToInt(shares[i] * 100.0f));

  if (sLayout != m_sCardLayout)
  {
    m_sCardLayout = sLayout;

    const plUInt32 uiLines = bHole ? 1 : layers.GetCount();
    m_vCardSize = bShow ? plVec2(s_fCardWidth, 8.0f + 16.0f + uiLines * s_fCardLineHeight + 6.0f) : plVec2::MakeZero();

    plUiPanel* pRoot = Panel();
    pRoot->m_Color = Background();
    pRoot->m_fBorderWidth = 1.0f;
    pRoot->m_BorderColor = Line();
    pRoot->m_vCornerRadius = plVec4(6);

    Label(pRoot, "Under the brush", 8.0f, 6.0f, s_fCardWidth - 16.0f, 16.0f, Dim(), FontSize - 3);

    float y = 6.0f + 16.0f;
    if (bHole)
    {
      Label(pRoot, "A hole: no ground here", 8.0f, y, s_fCardWidth - 16.0f, s_fCardLineHeight, Foreground(), FontSize - 2);
    }

    for (plUInt32 i = 0; i < layers.GetCount(); ++i)
    {
      const plTerrainLayerInfo info = m_pContext->GetLayerInfo(layers[i]);

      plUiPanel* pSwatch = Panel(pRoot);
      Place(pSwatch, 8.0f, y + (s_fCardLineHeight - 10.0f) * 0.5f, 10.0f, 10.0f);
      pSwatch->m_Color = info.m_Swatch;
      pSwatch->m_vCornerRadius = plVec4(2);
      pSwatch->m_bContentEdge = true;

      Label(pRoot, info.m_sName, 24.0f, y, s_fCardWidth - 24.0f - 48.0f, s_fCardLineHeight, Foreground(), FontSize - 2);

      plUiText* pPercent = Label(pRoot, plTerrainEditUi::FormatPercent(shares[i]), s_fCardWidth - 8.0f - 40.0f, y, 40.0f, s_fCardLineHeight, Muted(), FontSize - 2);
      pPercent->m_hFont = GetCodeFont();
      pPercent->m_HAlign = plUiTextHAlign::Right;

      y += s_fCardLineHeight;
    }

    m_pCard->SetDocument(Finish(pRoot));
  }

  PlaceCard();
}

void plTerrainLayerPanel::PlaceCard()
{
  if (m_pCard == nullptr || m_pPanel == nullptr || m_pView == nullptr)
    return;

  // only over the view the cursor is in, beside it so it never sits under the cursor
  const bool bHere = m_pContext->GetHoverView() == m_pView && m_vCardSize.x > 0.0f && GetWidth(*m_pContext) > 0.0f && !m_pContext->IsRingOpen();
  if (!bHere)
  {
    m_pPanel->SetOverlayChild(*m_pCard, plRectFloat(0, 0, 0, 0), {});
    return;
  }

  const plVec2 vView = m_pView->GetViewportSize();
  const float fRight = vView.x - GetWidth(*m_pContext);
  const plVec2 vMouse = m_pContext->GetMousePosition();

  float x = vMouse.x + s_fCardOffset;
  float y = vMouse.y + s_fCardOffset;
  if (x + m_vCardSize.x > fRight - 4.0f)
    x = vMouse.x - s_fCardOffset - m_vCardSize.x;
  if (y + m_vCardSize.y > vView.y - 4.0f)
    y = vMouse.y - s_fCardOffset - m_vCardSize.y;

  const plRectFloat cover(0.0f, 0.0f, m_vCardSize.x, m_vCardSize.y);
  m_pPanel->SetOverlayChild(*m_pCard, plRectFloat(plMath::Max(0.0f, x), plMath::Max(0.0f, y), m_vCardSize.x, m_vCardSize.y), plArrayPtr<const plRectFloat>(&cover, 1));
}

void plTerrainLayerPanel::RebuildRing()
{
  using namespace plEditorUi;

  if (m_pRing == nullptr || !m_pRing->IsReady() || m_pPanel == nullptr)
    return;

  const bool bShow = m_pContext->GetRingView() == m_pView && m_pView != nullptr;
  if (!bShow)
  {
    if (!m_sRingLayout.IsEmpty())
    {
      m_sRingLayout.Clear();
      m_pPanel->SetOverlayChild(*m_pRing, plRectFloat(0, 0, 0, 0), {});
    }
    return;
  }

  const plTerrainEditSettings& s = m_pContext->GetSettings();
  const plUInt8 uiBase = m_pContext->GetBaseLayer();
  const bool bErase = s.m_PaintOp == plTerrainBrushOp::Erase;
  const plUInt8 uiActive = bErase ? uiBase : s.m_uiLayer;
  const bool bBrushes = s.m_Tab == plTerrainEditTab::Sculpt;

  plHybridArray<plUInt8, 12> layers;
  m_pContext->GetRingLayers(layers);

  // what each entry shows: a layer in the Paint tab, a brush in the Sculpt tab
  struct RingItem
  {
    plString m_sName;
    plString m_sLabel;
    plString m_sTexture;
    plString m_sTooltip;
    plColorGammaUB m_Swatch;
    bool m_bActive = false;
  };
  plHybridArray<RingItem, 12> items;
  plString sActiveName;
  {
    plHybridArray<plTerrainEditContext::BrushRow, 16> brushes;
    if (bBrushes)
      m_pContext->GetBrushRows(brushes);

    plStringBuilder sTip;
    for (plUInt8 uiEntry : layers)
    {
      RingItem& item = items.ExpandAndGetRef();
      if (bBrushes)
      {
        const plTerrainEditContext::BrushRow& brush = brushes[uiEntry];
        item.m_sName = brush.m_sName;
        item.m_sLabel = brush.m_sName;
        item.m_sTexture = brush.m_sThumbnail;
        item.m_Swatch = BrushSwatch(brush.m_Kind);
        item.m_bActive = m_pContext->IsBrushRowActive(brush);
        sTip.SetFormat("Sculpt with {}", brush.m_sName);
      }
      else
      {
        const plTerrainLayerInfo info = m_pContext->GetLayerInfo(uiEntry);
        item.m_sName = info.m_sName;
        item.m_sLabel = uiEntry == uiBase ? plString("Base") : info.m_sName;
        item.m_sTexture = info.m_sThumbnail;
        item.m_Swatch = info.m_Swatch;
        item.m_bActive = uiEntry == uiActive;
        if (uiEntry == uiBase)
          sTip.SetFormat("Erase to {}, the base layer", info.m_sName);
        else
          sTip.SetFormat("Paint {} (slot {})", info.m_sName, uiEntry);
      }
      item.m_sTooltip = sTip;
      if (item.m_bActive)
        sActiveName = (!bBrushes && bErase) ? plString(plStringBuilder("Erase to ", item.m_sName)) : item.m_sName;
    }
  }

  const plVec2 vCenter = m_pContext->GetRingCenter();

  plStringBuilder sLayout;
  sLayout.SetFormat("{}|{}|{}|", plArgF(vCenter.x, 0), plArgF(vCenter.y, 0), sActiveName);
  for (const RingItem& item : items)
    sLayout.AppendFormat("{}:{}:{};", item.m_sName, item.m_sTexture, item.m_bActive);

  if (sLayout == m_sRingLayout)
    return;
  m_sRingLayout = sLayout;

  auto& board = m_pRing->GetSurface()->GetBlackboard();

  // the overlay is a square around the ring; only the entries and the centre cover the view
  constexpr float fSize = plTerrainEditContext::s_fRingEntrySize;
  const float fReach = plTerrainEditContext::s_fRingRadius + fSize * 0.5f + 4.0f;
  const float fSide = 2.0f * fReach;
  const plVec2 vLocalCenter(fReach, fReach);

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = plColorGammaUB(0, 0, 0, 0);

  plHybridArray<plRectFloat, 16> cover;

  for (plUInt32 i = 0; i < layers.GetCount(); ++i)
  {
    const plUInt8 uiLayer = layers[i];
    const RingItem& item = items[i];
    const bool bActive = item.m_bActive;
    const plVec2 vEntry = vLocalCenter + plTerrainEditContext::GetRingEntryOffset(i, layers.GetCount());
    const float x = vEntry.x - fSize * 0.5f;
    const float y = vEntry.y - fSize * 0.5f;

    plStringBuilder sName, sThumb;
    sName.SetFormat("Layers.RingPick_{}", uiLayer);
    sThumb.SetFormat("Layers.RingThumb_{}", uiLayer);

    // the button's own colour is the entry's rim: the accent on the active layer, white under the cursor
    plUiButton* pEntry = Button(pRoot, {}, sName);
    pEntry->ClearChildren();
    Place(pEntry, x, y, fSize, fSize);
    pEntry->m_hStyle = GetGhostStyle();
    pEntry->m_Color = bActive ? Accent() : Border();
    pEntry->m_HoverColor = Foreground();
    pEntry->m_PressedColor = Foreground();
    pEntry->m_vCornerRadius = plVec4(fSize * 0.5f);
    if (bActive)
    {
      pEntry->m_fShadowSize = 6.0f;
      pEntry->m_vShadowOffset = plVec2::MakeZero();
      pEntry->m_ShadowColor = plColorGammaUB(Accent().r, Accent().g, Accent().b, 90);
    }

    plUiPanel* pFace = Panel(pEntry);
    Place(pFace, 2.0f, 2.0f, fSize - 4.0f, fSize - 4.0f);
    pFace->m_Color = item.m_Swatch;
    pFace->m_vCornerRadius = plVec4((fSize - 4.0f) * 0.5f);
    pFace->m_bClipChildren = true;

    const plString sThumbnail = item.m_sTexture.IsEmpty() ? plString() : plEditorUiThumbnailCache::Get(item.m_sTexture);
    if (!sThumbnail.IsEmpty())
    {
      board.SetEntryValue(sThumb, sThumbnail);
      plUiBoundImage* pImage = PL_DEFAULT_NEW(plUiBoundImage);
      pImage->m_BrushMode = plUiBrushMode::Image;
      pImage->m_sTextureBinding = sThumb;
      pImage->m_vCornerRadius = plVec4((fSize - 4.0f) * 0.5f);
      pFace->m_Children.PushBack(pImage);
      Place(pImage, 0.0f, 0.0f, fSize - 4.0f, fSize - 4.0f);
    }

    plUiText* pLabel = Label(pFace, item.m_sLabel, 2.0f, fSize - 4.0f - 15.0f, fSize - 8.0f, 12.0f, plColorGammaUB(255, 255, 255), MinFontSize - 1);
    pLabel->m_HAlign = plUiTextHAlign::Center;
    pLabel->m_fOutlineWidth = 1.5f;
    pLabel->m_OutlineColor = plColorGammaUB(0, 0, 0, 200);

    SetToolTip(board, sName, item.m_sTooltip);

    cover.PushBack(plRectFloat(x, y, fSize, fSize));
  }

  // the centre: what the brush paints now and the brush's sliders, which the panel's follow
  {
    constexpr float fWidth = 168.0f;
    constexpr float fSliderRow = 20.0f;
    constexpr float fHeight = 8.0f + 20.0f + 3 * fSliderRow + 4.0f + 13.0f + 6.0f;
    const float x = vLocalCenter.x - fWidth * 0.5f;
    const float y = vLocalCenter.y - fHeight * 0.5f;

    plUiPanel* pCentre = Panel(pRoot);
    Place(pCentre, x, y, fWidth, fHeight);
    pCentre->m_Color = Background();
    pCentre->m_fBorderWidth = 1.0f;
    pCentre->m_BorderColor = Line();
    pCentre->m_vCornerRadius = plVec4(10);

    plUiText* pName = Label(pCentre, sActiveName, 10.0f, 7.0f, fWidth - 20.0f, 18.0f, Foreground(), FontSize - 1);
    pName->m_hFont = GetStrongFont();
    pName->m_HAlign = plUiTextHAlign::Center;

    struct SliderDesc
    {
      const char* m_szLabel;
      const char* m_szValue;
      const char* m_szText;
      const char* m_szTooltip;
    };

    const SliderDesc sliders[] = {
      {"Radius", "Layers.RadiusSlider", "Layers.RadiusText", "Drag, or scroll for fine steps (Shift: coarse); [ and ]"},
      {"Strength", "Layers.StrengthSlider", "Layers.StrengthText", "Drag, or scroll for fine steps (Shift: coarse); Shift+[ and Shift+]"},
      {"Softness", "Layers.SoftnessSlider", "Layers.SoftnessText", "Drag, or scroll for fine steps (Shift: coarse); Ctrl+[ and Ctrl+]"},
    };

    constexpr float fLabelWidth = 48.0f;
    constexpr float fValueWidth = 34.0f;
    constexpr float fTrackWidth = fWidth - 20.0f - fLabelWidth - fValueWidth - 12.0f;

    float fRowY = 8.0f + 20.0f;
    for (const SliderDesc& desc : sliders)
    {
      Label(pCentre, desc.m_szLabel, 10.0f, fRowY, fLabelWidth, fSliderRow, Muted(), MinFontSize + 1);

      plUiSlider* pSlider = PL_DEFAULT_NEW(plUiSlider);
      pCentre->m_Children.PushBack(pSlider);
      pSlider->m_sName = desc.m_szValue;
      Place(pSlider, 10.0f + fLabelWidth + 6.0f, fRowY + fSliderRow * 0.5f - 4.0f, fTrackWidth, 8.0f);
      pSlider->m_fMin = 0.0f;
      pSlider->m_fMax = 1.0f;
      pSlider->m_sValueBinding = desc.m_szValue;
      pSlider->m_Color = Raised();
      pSlider->m_FillColor = Accent();
      pSlider->m_HandleColor = Foreground();
      pSlider->m_vCornerRadius = plVec4(4);
      SetToolTip(board, desc.m_szValue, desc.m_szTooltip);

      plUiText* pValue = Text(pCentre, "", desc.m_szText);
      Place(pValue, fWidth - 10.0f - fValueWidth, fRowY, fValueWidth, fSliderRow);
      pValue->m_hFont = GetCodeFont();
      pValue->m_uiFontSize = MinFontSize + 1;
      pValue->m_Color = Foreground();
      pValue->m_HAlign = plUiTextHAlign::Right;

      fRowY += fSliderRow;
    }

    plUiText* pHint = Label(pCentre, "Let go of Space on a layer \xC2\xB7 Esc cancels", 6.0f, fRowY + 4.0f, fWidth - 12.0f, 13.0f, Dim(), MinFontSize);
    pHint->m_HAlign = plUiTextHAlign::Center;

    cover.PushBack(plRectFloat(x, y, fWidth, fHeight));
  }

  m_pRing->GetSurface()->m_PointerFilter = plMakeDelegate(&plTerrainLayerPanel::FilterRingPointer, this);
  m_pRing->SetDocument(Finish(pRoot));
  WriteSliders(m_pRing, m_RingSliders);
  m_pPanel->SetOverlayChild(*m_pRing, plRectFloat(vCenter.x - fReach, vCenter.y - fReach, fSide, fSide), cover);
}

void plTerrainLayerPanel::RebuildLegend()
{
  using namespace plEditorUi;

  if (m_pLegend == nullptr || !m_pLegend->IsReady() || m_pPanel == nullptr || m_pView == nullptr)
    return;

  // the Paint tab's keys, in the view's bottom-left corner beside the panel
  const plVec2 vView = m_pView->GetViewportSize();
  const bool bShow = GetWidth(*m_pContext) > 0.0f && vView.x > GetWidth(*m_pContext) + 420.0f && vView.y > 200.0f;

  plStringBuilder sLayout;
  sLayout.SetFormat("{}|{}|", bShow, plMath::RoundToInt(vView.y));
  if (sLayout == m_sLegendLayout)
    return;
  m_sLegendLayout = sLayout;

  if (!bShow)
  {
    m_pPanel->SetOverlayChild(*m_pLegend, plRectFloat(0, 0, 0, 0), {});
    return;
  }

  struct Entry
  {
    const char* m_Keys[2];
    plUInt32 m_uiKeys;
    const char* m_szLabel;
  };

  const Entry entries[] = {
    {{"1", "8"}, 2, "layer"},
    {{"Space", nullptr}, 1, "hold: ring"},
    {{"[", "]"}, 2, "radius"},
    {{"Ctrl", nullptr}, 1, "drag erases"},
    {{"Alt", nullptr}, 1, "camera"},
  };

  constexpr float fHeight = 26.0f;
  constexpr plUInt32 uiFontSize = FontSize - 2;

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = Background();
  pRoot->m_fBorderWidth = 1.0f;
  pRoot->m_BorderColor = Line();
  pRoot->m_vCornerRadius = plVec4(6);

  float x = 8.0f;
  for (plUInt32 e = 0; e < PL_ARRAY_SIZE(entries); ++e)
  {
    const Entry& entry = entries[e];
    if (e > 0)
    {
      Label(pRoot, "\xC2\xB7", x, 0.0f, 10.0f, fHeight, Dim(), uiFontSize);
      x += 12.0f;
    }

    for (plUInt32 k = 0; k < entry.m_uiKeys; ++k)
    {
      // 1 to 8 is a range; [ and ] are two keys
      if (k > 0)
      {
        Label(pRoot, entry.m_Keys[0][0] == '1' ? "\xE2\x80\x93" : " ", x, 0.0f, 8.0f, fHeight, Dim(), uiFontSize);
        x += 8.0f;
      }

      x += plTerrainEditUi::BuildKeyCap(pRoot, entry.m_Keys[k], x, (fHeight - plTerrainEditUi::KeyHeight) * 0.5f);
    }

    const float fLabel = plMath::Ceil(MeasureText(entry.m_szLabel, uiFontSize)) + 2.0f;
    Label(pRoot, entry.m_szLabel, x + 5.0f, 0.0f, fLabel, fHeight, Muted(), uiFontSize);
    x += 5.0f + fLabel + 4.0f;
  }

  const float fWidth = x + 4.0f;
  m_pLegend->SetDocument(Finish(pRoot));

  const plRectFloat cover(0.0f, 0.0f, fWidth, fHeight);
  m_pPanel->SetOverlayChild(*m_pLegend, plRectFloat(10.0f, vView.y - 10.0f - fHeight, fWidth, fHeight), plArrayPtr<const plRectFloat>(&cover, 1));
}
