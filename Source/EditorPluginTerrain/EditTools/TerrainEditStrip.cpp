#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/DocumentWindow/EngineViewWidget.h>
#include <EditorFramework/EngineShell/EngineViewPanel.h>
#include <EditorPluginTerrain/Dialogs/TerrainDialogs.h>
#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <EditorPluginTerrain/EditTools/TerrainEditStrip.h>
#include <EditorPluginTerrain/EditTools/TerrainLayerPanel.h>
#include <EditorUi/Content.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Widgets.h>
#include <GameUiPlugin/Components/UiMessages.h>
#include <GameUiPlugin/Elements/UiElements.h>

namespace
{
  constexpr float s_fStripMargin = 10.0f;

  constexpr float s_fPillPadding = 3.0f;
  constexpr float s_fChipHeight = 24.0f;
  constexpr float s_fPillHeight = s_fChipHeight + 2 * s_fPillPadding;
  constexpr float s_fChipGap = 2.0f;
  constexpr float s_fSeparatorWidth = 9.0f;
  constexpr float s_fKeyHeight = 16.0f;
  constexpr float s_fRowGap = 4.0f;
  constexpr float s_fSliderRowHeight = 26.0f;
  constexpr float s_fSliderWidth = 120.0f;
  constexpr float s_fInfoHeight = 20.0f;
  constexpr plUInt32 s_uiChipFontSize = plEditorUi::FontSize - 1;
  constexpr plUInt32 s_uiKeyFontSize = plEditorUi::MinFontSize;
  constexpr plUInt32 s_uiInfoFontSize = plEditorUi::FontSize - 2;
  constexpr plUInt32 s_uiCoverageChips = 6;

  struct Chip
  {
    plString m_sName;
    plString m_sLabel;
    plString m_sKey;
    plString m_sTooltip;
    bool m_bActive = false;
    bool m_bSeparatorBefore = false;
    bool m_bSwatch = false;          ///< a paint layer chip: a square of the layer's colour before the label
    plColorGammaUB m_Swatch;
  };

  constexpr float s_fSwatchSize = 12.0f;

  void Place(plUiElement* pElement, float x, float y, float fWidth, float fHeight)
  {
    pElement->m_vAnchorMin = pElement->m_vAnchorMax = plVec2::MakeZero();
    pElement->m_vOffsets = plVec4(x, y, fWidth, fHeight);
  }

  float GetKeyWidth(plStringView sKey)
  {
    return plMath::Ceil(plEditorUi::MeasureCodeText(sKey, s_uiKeyFontSize)) + 10.0f;
  }

  float GetChipWidth(const Chip& chip)
  {
    const float fLabel = chip.m_sLabel.IsEmpty() ? 0.0f : plMath::Ceil(plEditorUi::MeasureText(chip.m_sLabel, s_uiChipFontSize));
    return 8.0f + (chip.m_bSwatch ? s_fSwatchSize + 6.0f : 0.0f) + fLabel + (chip.m_sKey.IsEmpty() ? 0.0f : 6.0f + GetKeyWidth(chip.m_sKey)) + 8.0f;
  }

  void BuildKeyCap(plUiElement* pParent, plStringView sKey, float x, float y)
  {
    using namespace plEditorUi;

    const float fWidth = GetKeyWidth(sKey);

    plUiPanel* pEdge = Panel(pParent);
    Place(pEdge, x, y, fWidth, s_fKeyHeight);
    pEdge->m_Color = Border();
    pEdge->m_vCornerRadius = plVec4(3);

    plUiPanel* pFace = Panel(pEdge);
    Place(pFace, 1.0f, 1.0f, fWidth - 2.0f, s_fKeyHeight - 3.0f);
    pFace->m_Color = Surface();
    pFace->m_vCornerRadius = plVec4(2);

    plUiText* pText = Text(pEdge, sKey);
    Place(pText, 0.0f, 0.0f, fWidth, s_fKeyHeight - 1.0f);
    pText->m_hFont = GetCodeFont();
    pText->m_uiFontSize = s_uiKeyFontSize;
    pText->m_Color = Dim();
    pText->m_HAlign = plUiTextHAlign::Center;
  }

  void BuildChip(plUiElement* pParent, const Chip& chip, float x, float fWidth, plBlackboard& ref_board)
  {
    using namespace plEditorUi;

    plUiButton* pButton = Button(pParent, {}, chip.m_sName);
    pButton->ClearChildren();
    Place(pButton, x, s_fPillPadding, fWidth, s_fChipHeight);
    pButton->m_Color = chip.m_bActive ? Selection() : plColorGammaUB(0, 0, 0, 0);
    pButton->m_HoverColor = chip.m_bActive ? Selection() : Raised();
    pButton->m_PressedColor = pButton->m_HoverColor;
    pButton->m_vCornerRadius = plVec4(4);
    pButton->m_hStyle = GetGhostStyle();

    if (chip.m_bActive)
    {
      plUiPanel* pEdge = Panel(pButton);
      Place(pEdge, 2.0f, s_fChipHeight - 2.0f, fWidth - 4.0f, 2.0f);
      pEdge->m_Color = Accent();
    }

    float fX = 8.0f;
    if (chip.m_bSwatch)
    {
      plUiPanel* pSwatch = Panel(pButton);
      Place(pSwatch, fX, (s_fChipHeight - s_fSwatchSize) * 0.5f, s_fSwatchSize, s_fSwatchSize);
      pSwatch->m_Color = chip.m_Swatch;
      pSwatch->m_vCornerRadius = plVec4(3);
      pSwatch->m_fBorderWidth = 1.0f;
      pSwatch->m_BorderColor = Line();
      fX += s_fSwatchSize + 6.0f;
    }

    if (!chip.m_sLabel.IsEmpty())
    {
      const float fLabel = plMath::Ceil(MeasureText(chip.m_sLabel, s_uiChipFontSize));
      plUiText* pText = Text(pButton, chip.m_sLabel);
      Place(pText, fX, 0.0f, fLabel + 2.0f, s_fChipHeight);
      pText->m_uiFontSize = s_uiChipFontSize;
      pText->m_Color = chip.m_bActive ? Foreground() : Muted();
      fX += fLabel;
    }

    if (!chip.m_sKey.IsEmpty())
      BuildKeyCap(pButton, chip.m_sKey, fX + 6.0f, (s_fChipHeight - s_fKeyHeight) * 0.5f);

    SetToolTip(ref_board, chip.m_sName, chip.m_sTooltip);
  }

  class plEditorUiTerrainStrip : public plEditorUiContent
  {
  public:
    plEditorUiTerrainStrip()
      : plEditorUiContent("Terrain.EditStrip")
    {
    }

    plDelegate<void(plStringView)> m_OnChip;
    plDelegate<void()> m_OnUpdate;

  protected:
    void OnUiEvent(const plMsgUiEvent& event) override
    {
      const plStringView sId = event.m_sIdentifier.GetView();
      if (sId.StartsWith("Strip.") && m_OnChip.IsValid())
        m_OnChip(sId);
    }

    void OnUiUpdate() override
    {
      if (m_OnUpdate.IsValid())
        m_OnUpdate();
    }
  };

  Chip& AddChip(plDynamicArray<Chip>& ref_chips, plStringView sName, plStringView sLabel, plStringView sKey, plStringView sTooltip, bool bActive, bool bSeparatorBefore = false)
  {
    Chip& chip = ref_chips.ExpandAndGetRef();
    chip.m_sName = plStringBuilder("Strip.", sName);
    chip.m_sLabel = sLabel;
    chip.m_sKey = sKey;
    chip.m_sTooltip = sTooltip;
    chip.m_bActive = bActive;
    chip.m_bSeparatorBefore = bSeparatorBefore;
    return chip;
  }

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
    s.SetFormat("{} m", plArgF(fRadius, fRadius < 10.0f ? 2 : 1));
    return s;
  }

  plString FormatPercent(float fValue)
  {
    plStringBuilder s;
    s.SetFormat("{} %", plMath::RoundToInt(fValue * 100.0f));
    return s;
  }
} // namespace

plTerrainEditStrip::plTerrainEditStrip(plEngineViewWidget* pView, plTerrainEditContext* pContext)
  : m_pView(pView)
  , m_pContext(pContext)
{
  plTerrainEditContext::s_Events.AddEventHandler(plMakeDelegate(&plTerrainEditStrip::TerrainEditEventHandler, this));
  m_ViewSubscription = m_pView->m_Destroying.AddEventHandler(plMakeDelegate(&plTerrainEditStrip::ViewDestroyingHandler, this));

  m_Timers.Start(plTime::MakeFromMilliseconds(100), [this]()
    { Poll(); }, true);

  FollowPanel();
  Rebuild();
}

plTerrainEditStrip::~plTerrainEditStrip()
{
  m_Timers.StopAll();
  Detach();

  if (m_pView != nullptr)
    m_pView->m_Destroying.RemoveEventHandler(m_ViewSubscription);

  plTerrainEditContext::s_Events.RemoveEventHandler(plMakeDelegate(&plTerrainEditStrip::TerrainEditEventHandler, this));
}

void plTerrainEditStrip::ViewDestroyingHandler(plEngineViewWidget& ref_view)
{
  PL_IGNORE_UNUSED(ref_view);

  Detach();
  m_pView = nullptr;
  m_ViewSubscription = 0;
}

bool plTerrainEditStrip::FollowPanel()
{
  plEditorUiEngineViewPanel* pPanel = m_pView != nullptr ? plEditorUiEngineViewPanel::FindForView(m_pView) : nullptr;
  if (pPanel == m_pPanel)
    return m_pPanel != nullptr;

  m_pPanel = pPanel;
  m_pContent = nullptr;

  if (m_pPanel == nullptr)
    return false;

  plEditorUiTerrainStrip* pContent = PL_DEFAULT_NEW(plEditorUiTerrainStrip);
  pContent->m_OnChip = [this](plStringView sChip)
  {
    m_Timers.Start(plTime::MakeZero(), [this, sChip = plString(sChip)]()
      { ActivateChip(sChip); });
  };
  pContent->m_OnUpdate = [this]()
  { ReadSliders(); };

  m_pContent = m_pPanel->AddChild(plUniquePtr<plEditorUiContent>(pContent, plFoundation::GetDefaultAllocator()));
  m_fShownRadius = m_fShownStrength = m_fShownFalloff = -1.0f;
  return true;
}

void plTerrainEditStrip::Detach()
{
  if (m_pPanel != nullptr && m_pContent != nullptr && m_pView != nullptr && plEditorUiEngineViewPanel::FindForView(m_pView) == m_pPanel)
    m_pPanel->RemoveChild(m_pContent);

  m_pPanel = nullptr;
  m_pContent = nullptr;
}

void plTerrainEditStrip::ActivateChip(plStringView sChip)
{
  const plTerrainEditSettings& s = m_pContext->GetSettings();

  if (sChip == "Strip.Sculpt")
    m_pContext->SetTab(plTerrainEditTab::Sculpt);
  else if (sChip == "Strip.Paint")
    m_pContext->SetTab(plTerrainEditTab::Paint);
  else if (sChip == "Strip.Holes")
    m_pContext->SetTab(plTerrainEditTab::Holes);
  else if (sChip == "Strip.Tiles")
    m_pContext->SetTab(plTerrainEditTab::Tiles);
  else if (sChip == "Strip.Raise")
    m_pContext->SetOp(plTerrainBrushOp::Raise);
  else if (sChip == "Strip.Lower")
    m_pContext->SetOp(plTerrainBrushOp::Lower);
  else if (sChip == "Strip.Smooth")
    m_pContext->SetOp(plTerrainBrushOp::Smooth);
  else if (sChip == "Strip.Flatten")
    m_pContext->SetOp(plTerrainBrushOp::Flatten);
  else if (sChip == "Strip.Noise")
    m_pContext->SetOp(plTerrainBrushOp::Noise);
  else if (sChip == "Strip.PaintLayer")
    m_pContext->SetOp(plTerrainBrushOp::Paint);
  else if (sChip == "Strip.Erase")
    m_pContext->SetOp(plTerrainBrushOp::Erase);
  else if (sChip == "Strip.Cut")
    m_pContext->SetOp(plTerrainBrushOp::Hole);
  else if (sChip == "Strip.Fill")
    m_pContext->SetOp(plTerrainBrushOp::FillHole);
  else if (sChip == "Strip.LayerDown")
    m_pContext->SetLayer(s.m_uiLayer > 0 ? s.m_uiLayer - 1 : 0);
  else if (sChip == "Strip.LayerUp")
    m_pContext->SetLayer(s.m_uiLayer < 31 ? s.m_uiLayer + 1 : 31);
  else if (sChip.StartsWith("Strip.Layer_"))
  {
    plUInt32 uiLayer = 0;
    plStringView sNumber = sChip;
    sNumber.Shrink(12, 0);
    if (plConversionUtils::StringToUInt(sNumber, uiLayer).Succeeded())
      m_pContext->SetLayer(static_cast<plUInt8>(uiLayer));
  }
  else if (sChip == "Strip.NoiseFiner")
    m_pContext->SetNoiseScale(s.m_fNoiseScale / 1.5f);
  else if (sChip == "Strip.NoiseCoarser")
    m_pContext->SetNoiseScale(s.m_fNoiseScale * 1.5f);
  else if (sChip == "Strip.ClearTarget")
    m_pContext->ClearFlattenTarget();
  else if (sChip == "Strip.New")
    plTerrainDialogs::NewTerrain(m_pContext->GetDocument());
  else if (sChip == "Strip.Import")
    plTerrainDialogs::ImportHeightmap(m_pContext->GetDocument());
  else if (sChip == "Strip.Export")
    plTerrainDialogs::ExportHeightmap(m_pContext->GetDocument());
  else if (sChip == "Strip.Done")
    m_pContext->m_ExitRequested.Broadcast(*m_pContext);

  Rebuild();
}

void plTerrainEditStrip::TerrainEditEventHandler(const plTerrainEditEvent& e)
{
  if (e.m_pContext != m_pContext || e.m_bHoverOnly)
    return;

  // a slider drag only changes numbers: rebuilding would take the slider away from under the mouse
  const plTerrainEditSettings& s = m_pContext->GetSettings();
  plStringBuilder sLayout;
  sLayout.SetFormat("{}|{}|{}|{}|{}|{}|{}|{}|", m_pContext->IsEditing(), (int)s.m_Tab, (int)s.m_SculptOp, (int)s.m_PaintOp, (int)s.m_HoleOp, s.m_uiLayer, plArgF(s.m_fNoiseScale, 1), m_pContext->HasFlattenTarget());
  sLayout.Append(m_pContext->GetInfoText());

  if (sLayout == m_sLayout && m_pContent != nullptr)
  {
    WriteSliders();
    return;
  }

  m_sLayout = sLayout;
  Rebuild();
}

void plTerrainEditStrip::Poll()
{
  m_pContext->Update();

  const plEditorUiContent* pShown = m_pContent;
  if (FollowPanel() && m_pContent != pShown)
  {
    Rebuild();
    return;
  }

  if (m_pView != nullptr && m_pContent != nullptr && plMath::Abs(GetAvailableWidth() - m_fBuiltWidth) > 0.5f)
    Rebuild();
}

float plTerrainEditStrip::GetAvailableWidth() const
{
  if (m_pView == nullptr)
    return 4096.0f;

  // left of the layer panel
  return plMath::Max(m_pView->GetViewportSize().x - 2.0f * s_fStripMargin - plTerrainLayerPanel::GetWidth(*m_pContext), 240.0f);
}

void plTerrainEditStrip::ReadSliders()
{
  if (m_pContent == nullptr || !m_pContent->IsReady() || !m_pContext->IsEditing() || m_fShownRadius < 0.0f)
    return;

  auto& board = m_pContent->GetSurface()->GetBlackboard();
  const float fRadius = board.GetEntryValue("Terrain.RadiusSlider", m_fShownRadius).ConvertTo<float>();
  const float fStrength = board.GetEntryValue("Terrain.StrengthSlider", m_fShownStrength).ConvertTo<float>();
  const float fFalloff = board.GetEntryValue("Terrain.FalloffSlider", m_fShownFalloff).ConvertTo<float>();

  if (fRadius != m_fShownRadius)
  {
    m_fShownRadius = fRadius;
    m_pContext->SetRadius(SliderToRadius(fRadius));
  }
  if (fStrength != m_fShownStrength)
  {
    m_fShownStrength = fStrength;
    m_pContext->SetStrength(fStrength);
  }
  if (fFalloff != m_fShownFalloff)
  {
    m_fShownFalloff = fFalloff;
    m_pContext->SetFalloff(fFalloff);
  }
}

void plTerrainEditStrip::WriteSliders()
{
  if (m_pContent == nullptr || !m_pContent->IsReady())
    return;

  const plTerrainEditSettings& settings = m_pContext->GetSettings();
  auto& board = m_pContent->GetSurface()->GetBlackboard();

  m_fShownRadius = RadiusToSlider(settings.m_fRadius);
  m_fShownStrength = settings.m_fStrength;
  m_fShownFalloff = settings.m_fFalloff;

  board.SetEntryValue("Terrain.RadiusSlider", m_fShownRadius);
  board.SetEntryValue("Terrain.StrengthSlider", m_fShownStrength);
  board.SetEntryValue("Terrain.FalloffSlider", m_fShownFalloff);
  board.SetEntryValue("Terrain.RadiusText", FormatRadius(settings.m_fRadius));
  board.SetEntryValue("Terrain.StrengthText", FormatPercent(settings.m_fStrength));
  board.SetEntryValue("Terrain.FalloffText", FormatPercent(settings.m_fFalloff));
}

void plTerrainEditStrip::Rebuild()
{
  using namespace plEditorUi;

  if (m_pContent == nullptr || !m_pContent->IsReady() || !m_pContext->IsEditing())
    return;

  auto& board = m_pContent->GetSurface()->GetBlackboard();
  const plTerrainEditSettings& s = m_pContext->GetSettings();

  plHybridArray<Chip, 32> chips;
  AddChip(chips, "Sculpt", "Sculpt", "Q", "Shape the ground (Q)", s.m_Tab == plTerrainEditTab::Sculpt);
  AddChip(chips, "Paint", "Paint", "W", "Paint the terrain material's layers (W)", s.m_Tab == plTerrainEditTab::Paint);
  AddChip(chips, "Holes", "Holes", "E", "Cut holes through the ground and its collision (E)", s.m_Tab == plTerrainEditTab::Holes);
  AddChip(chips, "Tiles", "Tiles", "R", "Extend the terrain (R): click a free square beside it to add a tile like its neighbour", s.m_Tab == plTerrainEditTab::Tiles);

  if (s.m_Tab == plTerrainEditTab::Sculpt)
  {
    AddChip(chips, "Raise", "Raise", "1", "Raise the ground (1); Ctrl lowers", s.m_SculptOp == plTerrainBrushOp::Raise, true);
    AddChip(chips, "Lower", "Lower", "2", "Lower the ground (2); Ctrl raises", s.m_SculptOp == plTerrainBrushOp::Lower);
    AddChip(chips, "Smooth", "Smooth", "3", "Even out bumps (3); Shift while sculpting", s.m_SculptOp == plTerrainBrushOp::Smooth);
    AddChip(chips, "Flatten", "Flatten", "4", "Pull the ground to one height (4): where the stroke starts, or Ctrl+click to pick it", s.m_SculptOp == plTerrainBrushOp::Flatten);
    AddChip(chips, "Noise", "Noise", "5", "Add natural roughness (5), seamless across tiles", s.m_SculptOp == plTerrainBrushOp::Noise);

    if (s.m_SculptOp == plTerrainBrushOp::Flatten && m_pContext->HasFlattenTarget())
    {
      plStringBuilder sLabel;
      sLabel.SetFormat("Target {} m  \xC3\x97", plArgF(m_pContext->GetFlattenTarget(), 1));
      AddChip(chips, "ClearTarget", sLabel, {}, "Forget the picked height: strokes flatten to where they start", true, true);
    }

    if (s.m_SculptOp == plTerrainBrushOp::Noise)
    {
      plStringBuilder sLabel;
      sLabel.SetFormat("{} m", plArgF(s.m_fNoiseScale, 0));
      AddChip(chips, "NoiseFiner", "\xE2\x88\x92", {}, "Finer noise", false, true);
      AddChip(chips, "NoiseScale", sLabel, {}, "The size of the noise's features", false);
      AddChip(chips, "NoiseCoarser", "+", {}, "Coarser noise", false);
    }
  }
  else if (s.m_Tab == plTerrainEditTab::Paint)
  {
    AddChip(chips, "PaintLayer", "Paint", "1", "Add the layer (1); Ctrl erases", s.m_PaintOp == plTerrainBrushOp::Paint, true);
    AddChip(chips, "Erase", "Erase", "2", "Take layers back to the tile's base layer (2); Ctrl paints", s.m_PaintOp == plTerrainBrushOp::Erase);

    // the layer Paint adds, by name and colour; the strip's font has no arrow glyphs, so plain < and >
    const plTerrainLayerInfo active = m_pContext->GetLayerInfo(s.m_uiLayer);
    const plUInt8 uiBase = m_pContext->GetBaseLayer();
    plStringBuilder sTip;
    sTip.SetFormat("The layer Paint adds: {} (layer {} of the terrain material){}", active.m_sName, s.m_uiLayer, s.m_uiLayer == uiBase ? ", the tiles' base layer" : "");
    AddChip(chips, "LayerDown", "<", {}, "The previous layer of the terrain material", false, true);
    Chip& shown = AddChip(chips, "LayerShown", active.m_sName, {}, sTip, true);
    shown.m_bSwatch = true;
    shown.m_Swatch = active.m_Swatch;
    AddChip(chips, "LayerUp", ">", {}, "The next layer of the terrain material", false);

    // the layers already on the tiles, to pick from
    plHybridArray<plUInt8, 8> layers;
    plHybridArray<float, 8> shares;
    m_pContext->GetLayerCoverage(layers, shares, s_uiCoverageChips);
    for (plUInt32 i = 0; i < layers.GetCount(); ++i)
    {
      const plTerrainLayerInfo info = m_pContext->GetLayerInfo(layers[i]);
      plStringBuilder sName, sLabel;
      sName.SetFormat("Layer_{}", layers[i]);
      sLabel.SetFormat("{}{} {} %", info.m_sName, layers[i] == uiBase ? " (base)" : "", plArgF(shares[i] * 100.0f, 0));
      sTip.SetFormat("{} (layer {}) covers {} % of the tiles{}; click to paint it", info.m_sName, layers[i], plArgF(shares[i] * 100.0f, 1), layers[i] == uiBase ? ", the base layer unpainted ground shows" : "");
      Chip& chip = AddChip(chips, sName, sLabel, {}, sTip, layers[i] == s.m_uiLayer, i == 0);
      chip.m_bSwatch = true;
      chip.m_Swatch = info.m_Swatch;
    }
  }
  else if (s.m_Tab == plTerrainEditTab::Holes)
  {
    AddChip(chips, "Cut", "Cut", "1", "Cut a hole (1): no ground and no collision; Ctrl fills", s.m_HoleOp == plTerrainBrushOp::Hole, true);
    AddChip(chips, "Fill", "Fill", "2", "Close holes (2), bringing their layers back; Ctrl cuts", s.m_HoleOp == plTerrainBrushOp::FillHole);
  }

  AddChip(chips, "New", "New terrain", {}, "Add a grid of heightfield tiles (one per cell in a world partition)", false, true);
  AddChip(chips, "Import", "Import", {}, "Import a heightmap (16-bit PNG, TIFF, EXR, DDS or RAW r16) as tiles", false);
  AddChip(chips, "Export", "Export", {}, "Write the tiles in view to one heightmap (RAW r16 or DDS)", false);
  AddChip(chips, "Done", "Done", "Esc", "Leave the Terrain mode (Esc)", false, true);

  const float fAvailable = GetAvailableWidth();
  m_fBuiltWidth = fAvailable;

  struct Row
  {
    plUInt32 m_uiFirst = 0;
    plUInt32 m_uiEnd = 0;
    float m_fWidth = 0.0f;
  };

  auto rowWidth = [&](plUInt32 uiFirst, plUInt32 uiEnd)
  {
    float fRowWidth = 2.0f * s_fPillPadding;
    for (plUInt32 i = uiFirst; i < uiEnd; ++i)
    {
      if (i > uiFirst)
        fRowWidth += chips[i].m_bSeparatorBefore ? s_fSeparatorWidth : s_fChipGap;
      fRowWidth += GetChipWidth(chips[i]);
    }
    return fRowWidth;
  };

  plHybridArray<Row, 4> rows;
  {
    Row row;
    for (plUInt32 i = 0; i < chips.GetCount(); ++i)
    {
      if (i > row.m_uiFirst && rowWidth(row.m_uiFirst, i + 1) > fAvailable)
      {
        plUInt32 uiBreak = i;
        while (uiBreak > row.m_uiFirst + 1 && !chips[uiBreak].m_bSeparatorBefore)
          --uiBreak;
        if (uiBreak == row.m_uiFirst + 1 && !chips[uiBreak].m_bSeparatorBefore)
          uiBreak = i;

        row.m_uiEnd = uiBreak;
        row.m_fWidth = rowWidth(row.m_uiFirst, row.m_uiEnd);
        rows.PushBack(row);
        row.m_uiFirst = uiBreak;
      }
    }
    row.m_uiEnd = chips.GetCount();
    row.m_fWidth = rowWidth(row.m_uiFirst, row.m_uiEnd);
    rows.PushBack(row);
  }

  constexpr float fLabelWidth = 58.0f;
  constexpr float fValueWidth = 52.0f;
  constexpr float fSliderBlock = fLabelWidth + s_fSliderWidth + 6.0f + fValueWidth;
  constexpr float fSliderGap = 12.0f;
  // the Paint tab's layer panel has the brush sliders
  const bool bSliders = plTerrainLayerPanel::GetWidth(*m_pContext) <= 0.0f;
  const plUInt32 uiSlidersPerRow = plMath::Clamp(static_cast<plUInt32>((fAvailable - 16.0f + fSliderGap) / (fSliderBlock + fSliderGap)), 1u, 3u);
  const plUInt32 uiSliderRows = bSliders ? (3 + uiSlidersPerRow - 1) / uiSlidersPerRow : 0;
  const float fSlidersWidth = bSliders ? uiSlidersPerRow * fSliderBlock + (uiSlidersPerRow - 1) * fSliderGap + 16.0f : 0.0f;

  const plString& sInfo = m_pContext->GetInfoText();
  const float fInfoWidth = sInfo.IsEmpty() ? 0.0f : plMath::Min(plMath::Ceil(MeasureCodeText(sInfo, s_uiInfoFontSize)) + 16.0f, fAvailable);

  const float fChipsHeight = rows.GetCount() * s_fPillHeight + (rows.GetCount() - 1) * s_fRowGap;
  const float fSlidersY = fChipsHeight + s_fRowGap;
  const float fSlidersHeight = uiSliderRows * s_fSliderRowHeight;
  const float fInfoY = bSliders ? fSlidersY + fSlidersHeight + s_fRowGap : fSlidersY;

  float fWidth = plMath::Max(fSlidersWidth, fInfoWidth);
  for (const Row& row : rows)
    fWidth = plMath::Max(fWidth, row.m_fWidth);
  const float fHeight = fInfoY + (sInfo.IsEmpty() ? 0.0f : s_fInfoHeight);

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = Background();

  plHybridArray<plRectFloat, 8> cover;

  for (plUInt32 r = 0; r < rows.GetCount(); ++r)
  {
    const Row& row = rows[r];
    const float fRowY = r * (s_fPillHeight + s_fRowGap);

    plUiPanel* pPill = Panel(pRoot);
    Place(pPill, 0.0f, fRowY, row.m_fWidth, s_fPillHeight);
    pPill->m_Color = Background();
    pPill->m_fBorderWidth = 1.0f;
    pPill->m_BorderColor = Line();
    pPill->m_vCornerRadius = plVec4(6);
    cover.PushBack(plRectFloat(0.0f, fRowY, row.m_fWidth, s_fPillHeight));

    float x = s_fPillPadding;
    for (plUInt32 i = row.m_uiFirst; i < row.m_uiEnd; ++i)
    {
      if (i > row.m_uiFirst && chips[i].m_bSeparatorBefore)
      {
        plUiPanel* pSeparator = Panel(pPill);
        Place(pSeparator, x + 4.0f, s_fPillPadding + 5.0f, 1.0f, s_fChipHeight - 10.0f);
        pSeparator->m_Color = Line();
        x += s_fSeparatorWidth;
      }
      else if (i > row.m_uiFirst)
      {
        x += s_fChipGap;
      }

      const float fChip = GetChipWidth(chips[i]);
      BuildChip(pPill, chips[i], x, fChip, board);
      x += fChip;
    }
  }

  struct SliderDesc
  {
    const char* m_szLabel;
    const char* m_szValue;
    const char* m_szText;
    const char* m_szTooltip;
  };

  const SliderDesc sliders[] = {
    {"Radius", "Terrain.RadiusSlider", "Terrain.RadiusText", "The brush radius in metres ([ and ], Ctrl+wheel)"},
    {"Strength", "Terrain.StrengthSlider", "Terrain.StrengthText", "How much one dab changes the ground (Shift+[ and Shift+], Shift+wheel)"},
    {"Falloff", "Terrain.FalloffSlider", "Terrain.FalloffText", "0 % changes the whole circle fully; 100 % fades from the centre to the edge"},
  };

  plUiPanel* pSliders = nullptr;
  if (bSliders)
  {
    pSliders = Panel(pRoot);
    Place(pSliders, 0.0f, fSlidersY, fSlidersWidth, fSlidersHeight);
    pSliders->m_Color = Background();
    pSliders->m_fBorderWidth = 1.0f;
    pSliders->m_BorderColor = Line();
    pSliders->m_vCornerRadius = plVec4(6);
    cover.PushBack(plRectFloat(0.0f, fSlidersY, fSlidersWidth, fSlidersHeight));
  }

  for (plUInt32 k = 0; k < (bSliders ? PL_ARRAY_SIZE(sliders) : 0u); ++k)
  {
    const SliderDesc& desc = sliders[k];
    const float sx = 8.0f + (k % uiSlidersPerRow) * (fSliderBlock + fSliderGap);
    const float sy = (k / uiSlidersPerRow) * s_fSliderRowHeight;

    plUiText* pLabel = Text(pSliders, desc.m_szLabel);
    Place(pLabel, sx, sy, fLabelWidth, s_fSliderRowHeight);
    pLabel->m_uiFontSize = s_uiChipFontSize;
    pLabel->m_Color = Muted();

    plUiSlider* pSlider = PL_DEFAULT_NEW(plUiSlider);
    pSliders->m_Children.PushBack(pSlider);
    pSlider->m_sName = desc.m_szValue;
    Place(pSlider, sx + fLabelWidth, sy + s_fSliderRowHeight * 0.5f - 4.0f, s_fSliderWidth, 8.0f);
    pSlider->m_fMin = 0.0f;
    pSlider->m_fMax = 1.0f;
    pSlider->m_sValueBinding = desc.m_szValue;
    pSlider->m_Color = Raised();
    pSlider->m_FillColor = Accent();
    pSlider->m_HandleColor = Foreground();
    pSlider->m_vCornerRadius = plVec4(4);
    SetToolTip(board, desc.m_szValue, desc.m_szTooltip);

    plUiText* pValue = Text(pSliders, "", desc.m_szText);
    Place(pValue, sx + fLabelWidth + s_fSliderWidth + 6.0f, sy, fValueWidth, s_fSliderRowHeight);
    pValue->m_hFont = GetCodeFont();
    pValue->m_uiFontSize = s_uiInfoFontSize;
    pValue->m_Color = Foreground();
  }

  if (!sInfo.IsEmpty())
  {
    plUiPanel* pInfo = Panel(pRoot);
    Place(pInfo, 0.0f, fInfoY, fInfoWidth, s_fInfoHeight);
    pInfo->m_Color = Background();
    pInfo->m_vCornerRadius = plVec4(4);
    cover.PushBack(plRectFloat(0.0f, fInfoY, fInfoWidth, s_fInfoHeight));

    plUiText* pText = Text(pInfo, sInfo);
    Place(pText, 8.0f, 0.0f, fInfoWidth - 16.0f, s_fInfoHeight);
    pText->m_hFont = GetCodeFont();
    pText->m_uiFontSize = s_uiInfoFontSize;
    pText->m_Color = Foreground();
  }

  m_pContent->SetDocument(Finish(pRoot));
  WriteSliders();

  m_pPanel->SetOverlayChild(*m_pContent, plRectFloat(s_fStripMargin, s_fStripMargin, fWidth, fHeight), cover);
}
