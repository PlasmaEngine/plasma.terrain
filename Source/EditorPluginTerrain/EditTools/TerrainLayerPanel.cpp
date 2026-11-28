#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/DocumentWindow/EngineViewWidget.h>
#include <EditorFramework/EngineShell/EngineViewPanel.h>
#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <EditorPluginTerrain/EditTools/TerrainLayerPanel.h>
#include <EditorUi/Content.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Tiles.h>
#include <EditorUi/Widgets.h>
#include <GameUiPlugin/Components/UiMessages.h>
#include <GameUiPlugin/Elements/UiElements.h>

namespace
{
  constexpr float s_fPanelWidth = 264.0f;
  constexpr float s_fTabWidth = 30.0f;
  constexpr float s_fTabThumbSize = 22.0f;
  constexpr float s_fHeaderHeight = 30.0f;
  constexpr float s_fRowsPadding = 6.0f;
  constexpr float s_fRowHeight = 52.0f;
  constexpr float s_fRowGap = 2.0f;
  constexpr float s_fRowPadding = 6.0f;
  constexpr float s_fKeyColumn = 18.0f;
  constexpr float s_fThumbSize = 40.0f;
  constexpr float s_fLockSize = 24.0f;
  constexpr float s_fColumnGap = 8.0f;
  constexpr float s_fBaseGap = 4.0f;
  constexpr float s_fSliderRowHeight = 28.0f;
  constexpr float s_fNoteHeight = 40.0f;
  constexpr float s_fKeyHeight = 16.0f;
  constexpr plUInt32 s_uiKeyRows = 8;

  constexpr float s_fCardWidth = 180.0f;
  constexpr float s_fCardLineHeight = 18.0f;
  constexpr float s_fCardOffset = 18.0f;

  void Place(plUiElement* pElement, float x, float y, float fWidth, float fHeight)
  {
    pElement->m_vAnchorMin = pElement->m_vAnchorMax = plVec2::MakeZero();
    pElement->m_vOffsets = plVec4(x, y, fWidth, fHeight);
  }

  plUiText* Label(plUiElement* pParent, plStringView sText, float x, float y, float fWidth, float fHeight, plColorGammaUB color, plUInt32 uiFontSize)
  {
    plUiText* pText = plEditorUi::Text(pParent, sText);
    Place(pText, x, y, fWidth, fHeight);
    pText->m_uiFontSize = uiFontSize;
    pText->m_Color = color;
    pText->m_Overflow = plUiTextOverflow::Ellipsis;
    return pText;
  }

  void BuildKeyCap(plUiElement* pParent, plStringView sKey, float x, float y)
  {
    using namespace plEditorUi;

    const float fWidth = plMath::Ceil(MeasureCodeText(sKey, MinFontSize)) + 8.0f;

    plUiPanel* pEdge = Panel(pParent);
    Place(pEdge, x + (s_fKeyColumn - fWidth) * 0.5f, y, fWidth, s_fKeyHeight);
    pEdge->m_Color = Border();
    pEdge->m_vCornerRadius = plVec4(3);

    plUiPanel* pFace = Panel(pEdge);
    Place(pFace, 1.0f, 1.0f, fWidth - 2.0f, s_fKeyHeight - 3.0f);
    pFace->m_Color = Surface();
    pFace->m_vCornerRadius = plVec4(2);

    plUiText* pText = Text(pEdge, sKey);
    Place(pText, 0.0f, 0.0f, fWidth, s_fKeyHeight - 1.0f);
    pText->m_hFont = GetCodeFont();
    pText->m_uiFontSize = MinFontSize;
    pText->m_Color = Dim();
    pText->m_HAlign = plUiTextHAlign::Center;
  }

  /// The layer's texture over its colour: the colour shows while the image loads, and for layers without one.
  void BuildThumbnail(plUiElement* pParent, const plTerrainLayerInfo& info, float x, float y, float fSize, plBlackboard& ref_board, plStringView sBinding)
  {
    using namespace plEditorUi;

    plUiPanel* pSwatch = Panel(pParent);
    Place(pSwatch, x, y, fSize, fSize);
    pSwatch->m_Color = info.m_Swatch;
    pSwatch->m_vCornerRadius = plVec4(4);
    pSwatch->m_fBorderWidth = 1.0f;
    pSwatch->m_BorderColor = Line();
    pSwatch->m_bContentEdge = true;

    const plString sThumbnail = info.m_sTexture.IsEmpty() ? plString() : plEditorUiThumbnailCache::Get(info.m_sTexture);
    if (sThumbnail.IsEmpty())
      return;

    ref_board.SetEntryValue(sBinding, sThumbnail);

    plUiBoundImage* pImage = PL_DEFAULT_NEW(plUiBoundImage);
    pImage->m_BrushMode = plUiBrushMode::Image;
    pImage->m_sTextureBinding = sBinding;
    pImage->m_Color = plColorGammaUB(255, 255, 255, 255);
    pImage->m_vCornerRadius = plVec4(4);
    pSwatch->m_Children.PushBack(pImage);
    Place(pImage, 0.0f, 0.0f, fSize, fSize);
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

  // the radius slider is logarithmic: fine control for small brushes
  float RadiusToSlider(float fRadius)
  {
    const float fMin = plTerrainEditSettings::s_fMinRadius;
    const float fMax = plTerrainEditSettings::s_fMaxRadius;
    return plMath::Clamp(plMath::Ln(fRadius / fMin) / plMath::Ln(fMax / fMin), 0.0f, 1.0f);
  }

  float SliderToRadius(float fValue)
  {
    const float fMin = plTerrainEditSettings::s_fMinRadius;
    const float fMax = plTerrainEditSettings::s_fMaxRadius;
    return fMin * plMath::Pow(fMax / fMin, plMath::Clamp(fValue, 0.0f, 1.0f));
  }

  plString FormatRadius(float fRadius)
  {
    plStringBuilder s;
    s.SetFormat("{} m", plArgF(fRadius, fRadius < 10.0f ? 1 : 0));
    return s;
  }

  plString FormatPercent(float fValue)
  {
    plStringBuilder s;
    s.SetFormat("{} %", plMath::RoundToInt(fValue * 100.0f));
    return s;
  }

  /// "4 %" for a share, "<1 %" for a trace of a layer, so painted layers never read as 0 %.
  plString FormatShare(float fShare)
  {
    if (fShare > 0.0f && fShare < 0.005f)
      return "<1 %";
    return FormatPercent(fShare);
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
  if (!context.IsEditing() || context.GetSettings().m_Tab != plTerrainEditTab::Paint)
    return 0.0f;

  return context.GetSettings().m_bLayerPanelCollapsed ? s_fTabWidth : s_fPanelWidth;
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
  { ReadSliders(m_pContent, m_PanelSliders); };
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
    m_pContext->SetLayerPanelCollapsed(true);
  }
  else if (sElement == "Layers.Expand")
  {
    m_pContext->SetLayerPanelCollapsed(false);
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
    WriteSliders(m_pContent, m_PanelSliders);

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
    m_pContext->SetRadius(SliderToRadius(fRadius));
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

  ref_shown.m_fRadius = RadiusToSlider(settings.m_fRadius);
  ref_shown.m_fStrength = settings.m_fStrength;
  ref_shown.m_fFalloff = settings.m_fFalloff;

  board.SetEntryValue("Layers.RadiusSlider", ref_shown.m_fRadius);
  board.SetEntryValue("Layers.StrengthSlider", ref_shown.m_fStrength);
  board.SetEntryValue("Layers.SoftnessSlider", ref_shown.m_fFalloff);
  board.SetEntryValue("Layers.RadiusText", FormatRadius(settings.m_fRadius));
  board.SetEntryValue("Layers.StrengthText", FormatPercent(settings.m_fStrength));
  board.SetEntryValue("Layers.SoftnessText", FormatPercent(settings.m_fFalloff));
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
  sLayout.SetFormat("{}|{}|{}|{}|{}|{}|{}|", m_pContext->IsEditing(), (int)s.m_Tab, (int)s.m_PaintOp, s.m_uiLayer, s.m_uiLockedLayers, m_pContext->GetBaseLayer(), s.m_bLayerPanelCollapsed);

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

void plTerrainLayerPanel::Rebuild()
{
  using namespace plEditorUi;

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
  const plUInt8 uiBase = m_pContext->GetBaseLayer();

  if (s.m_bLayerPanelCollapsed)
  {
    BuildTab(vView);
    return;
  }

  plHybridArray<plUInt8, 32> layers;
  m_pContext->GetPanelLayers(layers);

  // as many rows as fit above the brush sliders; the base row always shows
  const float fBrushHeight = 1.0f + s_fHeaderHeight + 3 * s_fSliderRowHeight + s_fNoteHeight;
  const float fRowsSpace = vView.y - s_fHeaderHeight - 2.0f * s_fRowsPadding - fBrushHeight - s_fBaseGap - s_fRowHeight;
  const plUInt32 uiFit = static_cast<plUInt32>(plMath::Max(0.0f, (fRowsSpace + s_fRowGap) / (s_fRowHeight + s_fRowGap)));
  const plUInt32 uiShown = plMath::Min(uiFit, layers.GetCount());

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = Background();
  pRoot->m_fBorderWidth = 1.0f;
  pRoot->m_BorderColor = Line();

  // header: "Layers" and the count
  {
    Label(pRoot, "Layers", 12.0f, 0.0f, 120.0f, s_fHeaderHeight, Muted(), FontSize - 1);

    plStringBuilder sCount;
    sCount.SetFormat(layers.GetCount() + 1 == 1 ? "{} layer" : "{} layers", layers.GetCount() + 1);
    plUiText* pCount = Label(pRoot, sCount, fWidth - 40.0f - 120.0f, 0.0f, 120.0f, s_fHeaderHeight, Dim(), FontSize - 2);
    pCount->m_HAlign = plUiTextHAlign::Right;

    // » collapses the panel to a tab at the view's edge
    plUiButton* pCollapse = Button(pRoot, "\xC2\xBB", "Layers.Collapse");
    Place(pCollapse, fWidth - 8.0f - 24.0f, (s_fHeaderHeight - 22.0f) * 0.5f, 24.0f, 22.0f);
    pCollapse->m_hStyle = GetGhostStyle();
    pCollapse->m_Color = plColorGammaUB(0, 0, 0, 0);
    pCollapse->m_HoverColor = Raised();
    pCollapse->m_PressedColor = Raised();
    pCollapse->m_vCornerRadius = plVec4(4);
    SetToolTip(board, "Layers.Collapse", "Collapse to a tab (remembered)");

    plUiPanel* pLine = Panel(pRoot);
    Place(pLine, 0.0f, s_fHeaderHeight - 1.0f, fWidth, 1.0f);
    pLine->m_Color = Line();
  }

  const float fRowWidth = fWidth - 2.0f * s_fRowsPadding;
  const float fNameX = s_fRowPadding + s_fKeyColumn + s_fColumnGap + s_fThumbSize + s_fColumnGap;

  auto buildRow = [&](plUInt8 uiLayer, plUInt32 uiKey, float y, bool bBase)
  {
    const plTerrainLayerInfo info = m_pContext->GetLayerInfo(uiLayer);
    const bool bActive = !bBase && uiLayer == s.m_uiLayer && s.m_PaintOp == plTerrainBrushOp::Paint;
    const bool bLocked = !bBase && m_pContext->IsLayerLocked(uiLayer);
    const float fShare = m_pContext->GetLayerShare(uiLayer);

    plStringBuilder sRow, sLock, sThumb, sTip;
    sRow.SetFormat("Layers.Row_{}", uiLayer);
    sLock.SetFormat("Layers.Lock_{}", uiLayer);
    sThumb.SetFormat("Layers.Thumb_{}", uiLayer);

    // the base row is not a button: it is painted with Erase (Ctrl)
    plUiElement* pRow = nullptr;
    if (bBase)
    {
      plUiPanel* pPanel = Panel(pRoot);
      pPanel->m_Color = plColorGammaUB(0, 0, 0, 0);
      pRow = pPanel;
    }
    else
    {
      plUiButton* pButton = Button(pRoot, {}, sRow);
      pButton->ClearChildren();
      pButton->m_Color = bActive ? Selection() : plColorGammaUB(0, 0, 0, 0);
      pButton->m_HoverColor = bActive ? Selection() : Raised();
      pButton->m_PressedColor = pButton->m_HoverColor;
      pButton->m_vCornerRadius = plVec4(5);
      pButton->m_hStyle = GetGhostStyle();
      if (bActive)
      {
        pButton->m_fBorderWidth = 1.0f;
        pButton->m_BorderColor = Accent();
      }
      pRow = pButton;

      if (uiKey > 0)
        sTip.SetFormat("Paint {} (slot {}, key {})", info.m_sName, uiLayer, uiKey);
      else
        sTip.SetFormat("Paint {} (slot {})", info.m_sName, uiLayer);
      SetToolTip(board, sRow, sTip);
    }
    Place(pRow, s_fRowsPadding, y, fRowWidth, s_fRowHeight);

    if (uiKey > 0)
    {
      plStringBuilder sKey;
      sKey.SetFormat("{}", uiKey);
      BuildKeyCap(pRow, sKey, s_fRowPadding, (s_fRowHeight - s_fKeyHeight) * 0.5f);
    }

    BuildThumbnail(pRow, info, s_fRowPadding + s_fKeyColumn + s_fColumnGap, (s_fRowHeight - s_fThumbSize) * 0.5f, s_fThumbSize, board, sThumb);

    const float fNameWidth = fRowWidth - fNameX - s_fColumnGap - s_fLockSize - s_fRowPadding;
    plUiText* pName = Label(pRow, info.m_sName, fNameX, 7.0f, fNameWidth, 18.0f, bActive ? Foreground() : plColorGammaUB(Foreground().r, Foreground().g, Foreground().b, 220), FontSize);
    pName->m_hFont = GetStrongFont();

    plStringBuilder sDetail;
    if (bBase)
      sDetail.SetFormat("Base \xC2\xB7 unpainted ground \xC2\xB7 {}", FormatShare(fShare));
    else
      sDetail.SetFormat("Slot {} \xC2\xB7 {}", uiLayer, FormatShare(fShare));
    Label(pRow, sDetail, fNameX, 25.0f, fNameWidth + (bBase ? s_fLockSize + s_fColumnGap : 0.0f), 14.0f, Muted(), FontSize - 2);

    // coverage bar
    plUiPanel* pTrack = Panel(pRow);
    Place(pTrack, fNameX, 42.0f, fNameWidth, 3.0f);
    pTrack->m_Color = Raised();
    pTrack->m_vCornerRadius = plVec4(1.5f);
    if (fShare > 0.0f)
    {
      plUiPanel* pFill = Panel(pTrack);
      Place(pFill, 0.0f, 0.0f, plMath::Max(2.0f, fNameWidth * plMath::Min(fShare, 1.0f)), 3.0f);
      pFill->m_Color = Accent();
      pFill->m_vCornerRadius = plVec4(1.5f);
    }

    if (!bBase)
    {
      // a sibling over the row's right end, so the lock is its own button
      plUiButton* pLock = IconButton(pRoot, bLocked ? Icon::Locked : Icon::Unlocked, sLock);
      Place(pLock, s_fRowsPadding + fRowWidth - s_fRowPadding - s_fLockSize, y + (s_fRowHeight - s_fLockSize) * 0.5f, s_fLockSize, s_fLockSize);
      for (plUiElement* pChild : pLock->m_Children)
      {
        if (plUiVisualElement* pVisual = plDynamicCast<plUiVisualElement*>(pChild))
          pVisual->m_Color = bLocked ? Accent() : Dim();
      }

      sTip.SetFormat(bLocked ? "{} is locked: painting other layers keeps its weight. Click to unlock" : "Lock {}: painting other layers keeps its weight", info.m_sName);
      SetToolTip(board, sLock, sTip);
    }
  };

  float y = s_fHeaderHeight + s_fRowsPadding;
  for (plUInt32 i = 0; i < uiShown; ++i)
  {
    buildRow(layers[i], i < s_uiKeyRows ? i + 1 : 0, y, false);
    y += s_fRowHeight + s_fRowGap;
  }

  if (uiShown < layers.GetCount())
  {
    plStringBuilder sMore;
    sMore.SetFormat("{} more layers do not fit", layers.GetCount() - uiShown);
    Label(pRoot, sMore, s_fRowsPadding + s_fRowPadding, y, fRowWidth, 16.0f, Dim(), FontSize - 2);
    y += 16.0f;
  }

  // the base layer last, under a line
  {
    plUiPanel* pLine = Panel(pRoot);
    Place(pLine, s_fRowsPadding, y + s_fBaseGap * 0.5f, fRowWidth, 1.0f);
    pLine->m_Color = Line();
    y += s_fBaseGap;
    buildRow(uiBase, 0, y, true);
    y += s_fRowHeight + s_fRowsPadding;
  }

  // the brush
  {
    plUiPanel* pLine = Panel(pRoot);
    Place(pLine, 0.0f, y, fWidth, 1.0f);
    pLine->m_Color = Line();
    y += 1.0f;

    Label(pRoot, "Brush", 12.0f, y, 120.0f, s_fHeaderHeight, Muted(), FontSize - 1);
    y += s_fHeaderHeight;

    struct SliderDesc
    {
      const char* m_szLabel;
      const char* m_szValue;
      const char* m_szText;
      const char* m_szTooltip;
    };

    const SliderDesc sliders[] = {
      {"Radius", "Layers.RadiusSlider", "Layers.RadiusText", "The brush radius in metres ([ and ], Ctrl+wheel)"},
      {"Strength", "Layers.StrengthSlider", "Layers.StrengthText", "How much one dab paints (Shift+[ and Shift+], Shift+wheel)"},
      {"Softness", "Layers.SoftnessSlider", "Layers.SoftnessText", "0 % paints the whole circle fully; 100 % fades from the centre to the edge"},
    };

    constexpr float fLabelWidth = 64.0f;
    constexpr float fValueWidth = 44.0f;
    const float fSliderWidth = fWidth - 24.0f - fLabelWidth - fValueWidth - 16.0f;

    for (const SliderDesc& desc : sliders)
    {
      Label(pRoot, desc.m_szLabel, 12.0f, y, fLabelWidth, s_fSliderRowHeight, Muted(), FontSize - 1);

      plUiSlider* pSlider = PL_DEFAULT_NEW(plUiSlider);
      pRoot->m_Children.PushBack(pSlider);
      pSlider->m_sName = desc.m_szValue;
      Place(pSlider, 12.0f + fLabelWidth + 8.0f, y + s_fSliderRowHeight * 0.5f - 4.0f, fSliderWidth, 8.0f);
      pSlider->m_fMin = 0.0f;
      pSlider->m_fMax = 1.0f;
      pSlider->m_sValueBinding = desc.m_szValue;
      pSlider->m_Color = Raised();
      pSlider->m_FillColor = Accent();
      pSlider->m_HandleColor = Foreground();
      pSlider->m_vCornerRadius = plVec4(4);
      SetToolTip(board, desc.m_szValue, desc.m_szTooltip);

      plUiText* pValue = Text(pRoot, "", desc.m_szText);
      Place(pValue, fWidth - 12.0f - fValueWidth, y, fValueWidth, s_fSliderRowHeight);
      pValue->m_hFont = GetCodeFont();
      pValue->m_uiFontSize = FontSize - 2;
      pValue->m_Color = Foreground();
      pValue->m_HAlign = plUiTextHAlign::Right;

      y += s_fSliderRowHeight;
    }

    plUiText* pNote = Label(pRoot, "Click a row or press 1 to 8 to paint with it. A locked layer keeps its weight while you paint others.", 12.0f, y + 4.0f, fWidth - 24.0f, s_fNoteHeight - 8.0f, Dim(), FontSize - 2);
    pNote->m_bWrap = true;
    pNote->m_Overflow = plUiTextOverflow::Clip;
  }

  m_pContent->SetDocument(Finish(pRoot));
  WriteSliders(m_pContent, m_PanelSliders);

  const plRectFloat rect(vView.x - fWidth, 0.0f, fWidth, vView.y);
  const plRectFloat cover(0.0f, 0.0f, fWidth, vView.y);
  m_pPanel->SetOverlayChild(*m_pContent, rect, plArrayPtr<const plRectFloat>(&cover, 1));
}

void plTerrainLayerPanel::BuildTab(const plVec2& vView)
{
  using namespace plEditorUi;

  auto& board = m_pContent->GetSurface()->GetBlackboard();
  const plTerrainEditSettings& s = m_pContext->GetSettings();
  const bool bErase = s.m_PaintOp == plTerrainBrushOp::Erase;
  const plTerrainLayerInfo active = m_pContext->GetLayerInfo(bErase ? m_pContext->GetBaseLayer() : s.m_uiLayer);

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = Background();
  pRoot->m_fBorderWidth = 1.0f;
  pRoot->m_BorderColor = Line();

  // the whole tab brings the panel back
  plUiButton* pTab = Button(pRoot, {}, "Layers.Expand");
  pTab->ClearChildren();
  Place(pTab, 0.0f, 0.0f, s_fTabWidth, vView.y);
  pTab->m_hStyle = GetGhostStyle();
  pTab->m_Color = plColorGammaUB(0, 0, 0, 0);
  pTab->m_HoverColor = Raised();
  pTab->m_PressedColor = Raised();

  plStringBuilder sTip;
  sTip.SetFormat("{} {}. Show the layer panel (remembered)", bErase ? "Erasing to" : "Painting", active.m_sName);
  SetToolTip(board, "Layers.Expand", sTip);

  plUiText* pExpand = Label(pTab, "\xC2\xAB", 3.0f, 6.0f, 24.0f, 22.0f, Muted(), FontSize + 1);
  pExpand->m_HAlign = plUiTextHAlign::Center;
  pExpand->m_Overflow = plUiTextOverflow::Overflow;

  // the active layer's texture, outlined in the accent
  const float fThumbX = (s_fTabWidth - s_fTabThumbSize) * 0.5f;
  plUiPanel* pFrame = Panel(pTab);
  Place(pFrame, fThumbX - 1.0f, 35.0f, s_fTabThumbSize + 2.0f, s_fTabThumbSize + 2.0f);
  pFrame->m_Color = Accent();
  pFrame->m_vCornerRadius = plVec4(5);
  BuildThumbnail(pFrame, active, 1.0f, 1.0f, s_fTabThumbSize, board, "Layers.TabThumb");

  // "Layers", reading upwards
  constexpr float fLabelWidth = 60.0f;
  plUiText* pLabel = Label(pTab, "Layers", (s_fTabWidth - fLabelWidth) * 0.5f, 35.0f + s_fTabThumbSize + 14.0f + fLabelWidth * 0.5f - 8.0f, fLabelWidth, 16.0f, Muted(), FontSize - 2);
  pLabel->m_HAlign = plUiTextHAlign::Center;
  pLabel->m_vTransformRotation.z = -90.0f;

  m_pContent->SetDocument(Finish(pRoot));

  const plRectFloat rect(vView.x - s_fTabWidth, 0.0f, s_fTabWidth, vView.y);
  const plRectFloat cover(0.0f, 0.0f, s_fTabWidth, vView.y);
  m_pPanel->SetOverlayChild(*m_pContent, rect, plArrayPtr<const plRectFloat>(&cover, 1));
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

      plUiText* pPercent = Label(pRoot, FormatPercent(shares[i]), s_fCardWidth - 8.0f - 40.0f, y, 40.0f, s_fCardLineHeight, Muted(), FontSize - 2);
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

  plHybridArray<plUInt8, 12> layers;
  m_pContext->GetRingLayers(layers);

  const plVec2 vCenter = m_pContext->GetRingCenter();

  plStringBuilder sLayout;
  sLayout.SetFormat("{}|{}|{}|{}|", plArgF(vCenter.x, 0), plArgF(vCenter.y, 0), uiActive, bErase);
  for (plUInt8 uiLayer : layers)
  {
    const plTerrainLayerInfo info = m_pContext->GetLayerInfo(uiLayer);
    sLayout.AppendFormat("{}:{}:{};", uiLayer, info.m_sName, info.m_sTexture);
  }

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
    const plTerrainLayerInfo info = m_pContext->GetLayerInfo(uiLayer);
    const bool bActive = uiLayer == uiActive;
    const plVec2 vEntry = vLocalCenter + plTerrainEditContext::GetRingEntryOffset(i, layers.GetCount());
    const float x = vEntry.x - fSize * 0.5f;
    const float y = vEntry.y - fSize * 0.5f;

    plStringBuilder sName, sThumb, sTip;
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
    pFace->m_Color = info.m_Swatch;
    pFace->m_vCornerRadius = plVec4((fSize - 4.0f) * 0.5f);
    pFace->m_bClipChildren = true;

    const plString sThumbnail = info.m_sTexture.IsEmpty() ? plString() : plEditorUiThumbnailCache::Get(info.m_sTexture);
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

    plUiText* pLabel = Label(pFace, uiLayer == uiBase ? plStringView("Base") : info.m_sName.GetView(), 2.0f, fSize - 4.0f - 15.0f, fSize - 8.0f, 12.0f, plColorGammaUB(255, 255, 255), MinFontSize - 1);
    pLabel->m_HAlign = plUiTextHAlign::Center;
    pLabel->m_fOutlineWidth = 1.5f;
    pLabel->m_OutlineColor = plColorGammaUB(0, 0, 0, 200);

    if (uiLayer == uiBase)
      sTip.SetFormat("Erase to {}, the base layer", info.m_sName);
    else
      sTip.SetFormat("Paint {} (slot {})", info.m_sName, uiLayer);
    SetToolTip(board, sName, sTip);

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

    const plTerrainLayerInfo active = m_pContext->GetLayerInfo(uiActive);
    plStringBuilder sActive;
    sActive.SetFormat(bErase ? "Erase to {}" : "{}", active.m_sName);
    plUiText* pName = Label(pCentre, sActive, 10.0f, 7.0f, fWidth - 20.0f, 18.0f, Foreground(), FontSize - 1);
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

      const float fKey = plMath::Ceil(MeasureCodeText(entry.m_Keys[k], MinFontSize)) + 8.0f;
      BuildKeyCap(pRoot, entry.m_Keys[k], x + (fKey - s_fKeyColumn) * 0.5f, (fHeight - s_fKeyHeight) * 0.5f);
      x += fKey;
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
