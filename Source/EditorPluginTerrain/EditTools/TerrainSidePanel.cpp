#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorPluginTerrain/EditTools/TerrainEditUi.h>
#include <EditorPluginTerrain/EditTools/TerrainSidePanel.h>
#include <EditorUi/Tiles.h>
#include <EditorUi/Widgets.h>
#include <Core/Utils/Blackboard.h>
#include <GameUiPlugin/Elements/UiElements.h>

// named rather than anonymous: unity builds merge the anonymous namespaces of the panel files
namespace plTerrainSidePanelDetail
{
  constexpr float SideHeaderHeight = 30.0f;
  constexpr float RowsPadding = 6.0f;
  constexpr float SideRowHeight = 52.0f;
  constexpr float SideRowGap = 2.0f;
  constexpr float RowPadding = 6.0f;
  constexpr float KeyColumn = 18.0f;
  constexpr float ThumbSize = 40.0f;
  constexpr float LockSize = 24.0f;
  constexpr float ColumnGap = 8.0f;
  constexpr float FooterGap = 4.0f;
  constexpr float SliderRowHeight = 28.0f;
  constexpr float ActionHeight = 26.0f;
  constexpr float NoteHeight = 40.0f;
  constexpr float TabThumbSize = 22.0f;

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

  plUiButton* GhostButton(plUiElement* pParent, plStringView sLabel, plStringView sElement, float x, float y, float fWidth, float fHeight)
  {
    using namespace plEditorUi;
    plUiButton* pButton = Button(pParent, sLabel, sElement);
    Place(pButton, x, y, fWidth, fHeight);
    pButton->m_hStyle = GetGhostStyle();
    pButton->m_Color = plColorGammaUB(0, 0, 0, 0);
    pButton->m_HoverColor = Raised();
    pButton->m_PressedColor = Raised();
    pButton->m_vCornerRadius = plVec4(4);
    return pButton;
  }

  void Slider(plUiElement* pParent, plStringView sLabel, plStringView sValue, plStringView sText, plStringView sTooltip, float y, float fWidth, plBlackboard& ref_board)
  {
    using namespace plEditorUi;

    constexpr float fLabelWidth = 64.0f;
    constexpr float fValueWidth = 50.0f;
    const float fSliderWidth = fWidth - 24.0f - fLabelWidth - fValueWidth - 16.0f;

    Label(pParent, sLabel, 12.0f, y, fLabelWidth, SliderRowHeight, Muted(), FontSize - 1);

    plUiSlider* pSlider = PL_DEFAULT_NEW(plUiSlider);
    pParent->m_Children.PushBack(pSlider);
    pSlider->m_sName = sValue;
    Place(pSlider, 12.0f + fLabelWidth + 8.0f, y + SliderRowHeight * 0.5f - 4.0f, fSliderWidth, 8.0f);
    pSlider->m_fMin = 0.0f;
    pSlider->m_fMax = 1.0f;
    pSlider->m_sValueBinding = sValue;
    pSlider->m_Color = Raised();
    pSlider->m_FillColor = Accent();
    pSlider->m_HandleColor = Foreground();
    pSlider->m_vCornerRadius = plVec4(4);
    SetToolTip(ref_board, sValue, sTooltip);

    plUiText* pValue = Text(pParent, "", sText);
    Place(pValue, fWidth - 12.0f - fValueWidth, y, fValueWidth, SliderRowHeight);
    pValue->m_hFont = GetCodeFont();
    pValue->m_uiFontSize = FontSize - 2;
    pValue->m_Color = Foreground();
    pValue->m_HAlign = plUiTextHAlign::Right;
  }

  void Choice(plUiElement* pParent, const plTerrainSidePanelSetting& setting, float y, float fWidth, plBlackboard& ref_board)
  {
    using namespace plEditorUi;

    constexpr float fLabelWidth = 64.0f;
    Label(pParent, setting.m_sLabel, 12.0f, y, fLabelWidth, SliderRowHeight, Muted(), FontSize - 1);

    // the value as a button: a click takes the next one
    plUiButton* pButton = Button(pParent, {}, setting.m_sElement);
    pButton->ClearChildren();
    Place(pButton, 12.0f + fLabelWidth + 8.0f, y + 3.0f, fWidth - 24.0f - fLabelWidth - 8.0f, SliderRowHeight - 6.0f);
    pButton->m_hStyle = GetGhostStyle();
    pButton->m_Color = Raised();
    pButton->m_HoverColor = Selection();
    pButton->m_PressedColor = Selection();
    pButton->m_vCornerRadius = plVec4(4);

    plUiText* pValue = Label(pButton, setting.m_sValueText, 8.0f, 0.0f, fWidth - 24.0f - fLabelWidth - 24.0f, SliderRowHeight - 6.0f, Foreground(), FontSize - 2);
    PL_IGNORE_UNUSED(pValue);
    SetToolTip(ref_board, setting.m_sElement, setting.m_sTooltip);
  }

  void Row(plUiElement* pRoot, const plTerrainSidePanelRow& row, float y, float fWidth, plBlackboard& ref_board)
  {
    using namespace plEditorUi;

    const float fRowWidth = fWidth - 2.0f * RowsPadding;
    const float fNameX = RowPadding + KeyColumn + ColumnGap + ThumbSize + ColumnGap;
    const bool bLock = !row.m_sLockElement.IsEmpty();
    const plUInt32 uiButtons = (bLock ? 1 : 0) + (row.m_sDeleteElement.IsEmpty() ? 0 : 1) + (row.m_sOpenElement.IsEmpty() ? 0 : 1);

    plUiElement* pRow = nullptr;
    if (row.m_sElement.IsEmpty())
    {
      plUiPanel* pPanel = Panel(pRoot);
      pPanel->m_Color = plColorGammaUB(0, 0, 0, 0);
      pRow = pPanel;
    }
    else
    {
      plUiButton* pButton = Button(pRoot, {}, row.m_sElement);
      pButton->ClearChildren();
      pButton->m_Color = row.m_bActive ? Selection() : plColorGammaUB(0, 0, 0, 0);
      pButton->m_HoverColor = row.m_bActive ? Selection() : Raised();
      pButton->m_PressedColor = pButton->m_HoverColor;
      pButton->m_vCornerRadius = plVec4(5);
      pButton->m_hStyle = GetGhostStyle();
      if (row.m_bActive)
      {
        pButton->m_fBorderWidth = 1.0f;
        pButton->m_BorderColor = Accent();
      }
      pRow = pButton;
      SetToolTip(ref_board, row.m_sElement, row.m_sTooltip);
    }
    Place(pRow, RowsPadding, y, fRowWidth, SideRowHeight);

    if (row.m_uiKey > 0)
    {
      plStringBuilder sKey;
      sKey.SetFormat("{}", row.m_uiKey);
      plTerrainEditUi::BuildKeyCap(pRow, sKey, RowPadding + (KeyColumn - plTerrainEditUi::GetKeyCapWidth(sKey)) * 0.5f, (SideRowHeight - plTerrainEditUi::KeyHeight) * 0.5f);
    }

    plStringBuilder sThumb(row.m_sElement.IsEmpty() ? plStringView("Side.Footer") : row.m_sElement.GetView(), ".Thumb");
    plTerrainSidePanel::BuildThumbnail(pRow, row, RowPadding + KeyColumn + ColumnGap, (SideRowHeight - ThumbSize) * 0.5f, ThumbSize, ref_board, sThumb);

    const float fNameWidth = fRowWidth - fNameX - RowPadding - (uiButtons > 0 ? ColumnGap + uiButtons * LockSize : 0.0f);
    const plColorGammaUB nameColor = row.m_bActive ? Foreground() : plColorGammaUB(Foreground().r, Foreground().g, Foreground().b, 220);
    plUiText* pName = Label(pRow, row.m_sName, fNameX, row.m_fBar >= 0.0f ? 7.0f : 9.0f, fNameWidth, 18.0f, nameColor, FontSize);
    pName->m_hFont = GetStrongFont();
    Label(pRow, row.m_sDetail, fNameX, row.m_fBar >= 0.0f ? 25.0f : 28.0f, fNameWidth, 14.0f, Muted(), FontSize - 2);

    if (row.m_fBar >= 0.0f)
    {
      plUiPanel* pTrack = Panel(pRow);
      Place(pTrack, fNameX, 42.0f, fNameWidth, 3.0f);
      pTrack->m_Color = Raised();
      pTrack->m_vCornerRadius = plVec4(1.5f);
      if (row.m_fBar > 0.0f)
      {
        plUiPanel* pFill = Panel(pTrack);
        Place(pFill, 0.0f, 0.0f, plMath::Max(2.0f, fNameWidth * plMath::Min(row.m_fBar, 1.0f)), 3.0f);
        pFill->m_Color = Accent();
        pFill->m_vCornerRadius = plVec4(1.5f);
      }
    }

    // the row's buttons are siblings over its right end, so each is its own button: open, delete, lock
    float fButtonX = RowsPadding + fRowWidth - RowPadding - uiButtons * LockSize;
    auto rowButton = [&](Icon icon, plStringView sElement, plStringView sTooltip, plColorGammaUB color)
    {
      plUiButton* pButton = IconButton(pRoot, icon, sElement);
      Place(pButton, fButtonX, y + (SideRowHeight - LockSize) * 0.5f, LockSize, LockSize);
      for (plUiElement* pChild : pButton->m_Children)
      {
        if (plUiVisualElement* pVisual = plDynamicCast<plUiVisualElement*>(pChild))
          pVisual->m_Color = color;
      }
      SetToolTip(ref_board, sElement, sTooltip);
      fButtonX += LockSize;
    };

    if (!row.m_sOpenElement.IsEmpty())
      rowButton(Icon::Open, row.m_sOpenElement, row.m_sOpenTooltip, Dim());
    if (!row.m_sDeleteElement.IsEmpty())
      rowButton(Icon::Remove, row.m_sDeleteElement, row.m_sDeleteTooltip, Dim());
    if (bLock)
      rowButton(row.m_bLocked ? Icon::Locked : Icon::Unlocked, row.m_sLockElement, row.m_sLockTooltip, row.m_bLocked ? Accent() : Dim());
  }
} // namespace plTerrainSidePanelDetail

void plTerrainSidePanel::BuildThumbnail(plUiElement* pParent, const plTerrainSidePanelRow& row, float x, float y, float fSize, plBlackboard& ref_board, plStringView sBinding)
{
  using namespace plEditorUi;
  using plTerrainEditUi::Place;

  plUiPanel* pSwatch = Panel(pParent);
  Place(pSwatch, x, y, fSize, fSize);
  pSwatch->m_Color = row.m_Swatch;
  pSwatch->m_vCornerRadius = plVec4(4);
  pSwatch->m_fBorderWidth = 1.0f;
  pSwatch->m_BorderColor = Line();
  pSwatch->m_bContentEdge = true;

  const plString sThumbnail = row.m_sThumbnailFile.IsEmpty() ? plString() : plEditorUiThumbnailCache::Get(row.m_sThumbnailFile);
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

plUiPanel* plTerrainSidePanel::Build(const plTerrainSidePanelDesc& desc, const plVec2& vView, plBlackboard& ref_board)
{
  using namespace plEditorUi;
  using namespace plTerrainSidePanelDetail;

  const float fWidth = PanelWidth;

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = Background();
  pRoot->m_fBorderWidth = 1.0f;
  pRoot->m_BorderColor = Line();

  // header: the title, the count and »
  Label(pRoot, desc.m_sTitle, 12.0f, 0.0f, 120.0f, SideHeaderHeight, Muted(), FontSize - 1);
  plUiText* pCount = Label(pRoot, desc.m_sCount, fWidth - 40.0f - 120.0f, 0.0f, 120.0f, SideHeaderHeight, Dim(), FontSize - 2);
  pCount->m_HAlign = plUiTextHAlign::Right;
  GhostButton(pRoot, "\xC2\xBB", desc.m_sCollapseElement, fWidth - 8.0f - 24.0f, (SideHeaderHeight - 22.0f) * 0.5f, 24.0f, 22.0f);
  SetToolTip(ref_board, desc.m_sCollapseElement, "Collapse to a tab (remembered)");
  {
    plUiPanel* pLine = Panel(pRoot);
    Place(pLine, 0.0f, SideHeaderHeight - 1.0f, fWidth, 1.0f);
    pLine->m_Color = Line();
  }

  // the rows scroll (mouse wheel) in the space above the Brush section; the footer rows always show
  const float fBrushHeight = 1.0f + SideHeaderHeight + (desc.m_Settings.GetCount() + 3) * SliderRowHeight + NoteHeight;
  const float fActions = desc.m_Actions.IsEmpty() ? 0.0f : ActionHeight + SideRowGap;
  const float fFooter = desc.m_FooterRows.GetCount() * (SideRowHeight + SideRowGap) + (desc.m_FooterRows.IsEmpty() ? 0.0f : FooterGap);
  const float fRowsSpace = plMath::Max(SideRowHeight, vView.y - SideHeaderHeight - 2.0f * RowsPadding - fBrushHeight - fFooter - fActions);
  const float fRowsHeight = desc.m_Rows.GetCount() * (SideRowHeight + SideRowGap);
  const bool bScrolls = fRowsHeight > fRowsSpace;
  const float fListHeight = plMath::Min(fRowsHeight, fRowsSpace);

  float y = SideHeaderHeight + RowsPadding;
  if (!desc.m_Rows.IsEmpty())
  {
    plUiScrollView* pList = PL_DEFAULT_NEW(plUiScrollView);
    pRoot->m_Children.PushBack(pList);
    pList->m_sName = plStringBuilder("Side.Rows.", desc.m_sTitle);
    Place(pList, 0.0f, y, fWidth, fListHeight);
    pList->m_fSpacing = SideRowGap;
    pList->m_fScrollSpeed = SideRowHeight + SideRowGap;
    pList->m_bShowScrollbar = bScrolls;
    pList->m_Color = plColorGammaUB(0, 0, 0, 0);

    const float fRowWidth = bScrolls ? fWidth - ScrollbarGutter + RowsPadding : fWidth;
    for (const plTerrainSidePanelRow& row : desc.m_Rows)
    {
      // each row in its own box, so its lock sits beside it inside the list
      plUiPanel* pBox = Panel(pList);
      pBox->m_vOffsets.w = SideRowHeight;
      pBox->m_Color = plColorGammaUB(0, 0, 0, 0);
      Row(pBox, row, 0.0f, fRowWidth, ref_board);
    }
    y += fListHeight;
  }

  if (!desc.m_FooterRows.IsEmpty())
  {
    plUiPanel* pLine = Panel(pRoot);
    Place(pLine, RowsPadding, y + FooterGap * 0.5f, fWidth - 2.0f * RowsPadding, 1.0f);
    pLine->m_Color = Line();
    y += FooterGap;
    for (const plTerrainSidePanelRow& row : desc.m_FooterRows)
    {
      Row(pRoot, row, y, fWidth, ref_board);
      y += SideRowHeight + SideRowGap;
    }
  }

  // action buttons in one row
  if (!desc.m_Actions.IsEmpty())
  {
    const float fButtonWidth = (fWidth - 2.0f * RowsPadding - (desc.m_Actions.GetCount() - 1) * 4.0f) / desc.m_Actions.GetCount();
    float x = RowsPadding;
    for (const plTerrainSidePanelSetting& action : desc.m_Actions)
    {
      plUiButton* pButton = TextButton(pRoot, action.m_sLabel, action.m_sElement);
      Place(pButton, x, y, fButtonWidth, ActionHeight);
      SetToolTip(ref_board, action.m_sElement, action.m_sTooltip);
      x += fButtonWidth + 4.0f;
    }
    y += ActionHeight + SideRowGap;
  }
  y += RowsPadding;

  // the Brush section: the brush's own settings, then the shared sliders
  {
    plUiPanel* pLine = Panel(pRoot);
    Place(pLine, 0.0f, y, fWidth, 1.0f);
    pLine->m_Color = Line();
    y += 1.0f;

    Label(pRoot, "Brush", 12.0f, y, 120.0f, SideHeaderHeight, Muted(), FontSize - 1);
    y += SideHeaderHeight;

    for (const plTerrainSidePanelSetting& setting : desc.m_Settings)
    {
      if (setting.m_bChoice)
        Choice(pRoot, setting, y, fWidth, ref_board);
      else
        Slider(pRoot, setting.m_sLabel, setting.m_sElement, setting.m_sValueText, setting.m_sTooltip, y, fWidth, ref_board);
      y += SliderRowHeight;
    }

    Slider(pRoot, "Radius", "Layers.RadiusSlider", "Layers.RadiusText", "The brush radius in metres ([ and ], Ctrl+wheel)", y, fWidth, ref_board);
    y += SliderRowHeight;
    Slider(pRoot, "Strength", "Layers.StrengthSlider", "Layers.StrengthText", "How much one dab changes the ground or paints (Shift+[ and Shift+], Shift+wheel)", y, fWidth, ref_board);
    y += SliderRowHeight;
    Slider(pRoot, "Softness", "Layers.SoftnessSlider", "Layers.SoftnessText", "0 % works the whole circle fully; 100 % fades from the centre to the edge (Ctrl+[ and Ctrl+])", y, fWidth, ref_board);
    y += SliderRowHeight;

    plUiText* pNote = Label(pRoot, desc.m_sNote, 12.0f, y + 4.0f, fWidth - 24.0f, NoteHeight - 8.0f, Dim(), FontSize - 2);
    pNote->m_bWrap = true;
    pNote->m_Overflow = plUiTextOverflow::Clip;
  }

  return pRoot;
}

plUiPanel* plTerrainSidePanel::BuildTab(plStringView sExpandElement, plStringView sTitle, plStringView sTooltip, const plTerrainSidePanelRow& active, const plVec2& vView, plBlackboard& ref_board)
{
  using namespace plEditorUi;
  using namespace plTerrainSidePanelDetail;

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = Background();
  pRoot->m_fBorderWidth = 1.0f;
  pRoot->m_BorderColor = Line();

  // the whole tab brings the panel back
  plUiButton* pTab = Button(pRoot, {}, sExpandElement);
  pTab->ClearChildren();
  Place(pTab, 0.0f, 0.0f, TabWidth, vView.y);
  pTab->m_hStyle = GetGhostStyle();
  pTab->m_Color = plColorGammaUB(0, 0, 0, 0);
  pTab->m_HoverColor = Raised();
  pTab->m_PressedColor = Raised();
  SetToolTip(ref_board, sExpandElement, sTooltip);

  plUiText* pExpand = Label(pTab, "\xC2\xAB", 3.0f, 6.0f, 24.0f, 22.0f, Muted(), FontSize + 1);
  pExpand->m_HAlign = plUiTextHAlign::Center;
  pExpand->m_Overflow = plUiTextOverflow::Overflow;

  // the active row's thumbnail, outlined in the accent
  const float fThumbX = (TabWidth - TabThumbSize) * 0.5f;
  plUiPanel* pFrame = Panel(pTab);
  Place(pFrame, fThumbX - 1.0f, 35.0f, TabThumbSize + 2.0f, TabThumbSize + 2.0f);
  pFrame->m_Color = Accent();
  pFrame->m_vCornerRadius = plVec4(5);
  BuildThumbnail(pFrame, active, 1.0f, 1.0f, TabThumbSize, ref_board, "Side.TabThumb");

  // the title, reading upwards
  constexpr float fLabelWidth = 60.0f;
  plUiText* pLabel = Label(pTab, sTitle, (TabWidth - fLabelWidth) * 0.5f, 35.0f + TabThumbSize + 14.0f + fLabelWidth * 0.5f - 8.0f, fLabelWidth, 16.0f, Muted(), FontSize - 2);
  pLabel->m_HAlign = plUiTextHAlign::Center;
  pLabel->m_vTransformRotation.z = -90.0f;

  return pRoot;
}
