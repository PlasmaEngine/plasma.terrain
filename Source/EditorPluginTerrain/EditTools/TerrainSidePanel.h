#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <Foundation/Containers/HybridArray.h>
#include <Foundation/Math/Color8UNorm.h>
#include <Foundation/Math/Vec2.h>
#include <Foundation/Strings/String.h>

class plBlackboard;
class plUiElement;
class plUiPanel;

/// \brief One row of a Terrain side panel: a layer, a brush.
struct plTerrainSidePanelRow
{
  plString m_sElement;          ///< the row's button; empty for a row that is not clicked (the base layer)
  plString m_sName;
  plString m_sDetail;           ///< the small second line
  plString m_sTooltip;
  plString m_sThumbnailFile;    ///< an image file, drawn over the swatch; empty for the swatch alone
  plColorGammaUB m_Swatch = plColorGammaUB(128, 128, 128);
  plUInt32 m_uiKey = 0;         ///< the key that picks it, 0 for none
  float m_fBar = -1.0f;         ///< 0 to 1 under the name (a layer's coverage); below 0 for no bar
  bool m_bActive = false;

  plString m_sOpenElement;      ///< an open button (the layer's texture); empty for none
  plString m_sOpenTooltip;
  plString m_sDeleteElement;    ///< a delete button; empty for none
  plString m_sDeleteTooltip;

  plString m_sLockElement;      ///< a lock button at the row's end; empty for none
  bool m_bLocked = false;
  plString m_sLockTooltip;
};

/// \brief A setting of the panel's Brush section, above the shared Radius, Strength and Softness.
struct plTerrainSidePanelSetting
{
  plString m_sLabel;
  plString m_sElement;          ///< a slider's value entry (0 to 1), or a choice's button
  plString m_sValueText;        ///< a slider's text entry, or the choice's current value
  plString m_sTooltip;
  bool m_bChoice = false;
};

/// \brief What a Terrain side panel shows: the Layers panel of the Paint tab, the Brushes panel of the Sculpt tab.
///
/// Both look and behave the same: a header with a count and the » that collapses the panel to a tab, the rows, the
/// footer rows under a line (the base layer), action buttons, then the Brush section with the brush's own settings and
/// the shared sliders (blackboard entries Layers.RadiusSlider, Layers.StrengthSlider and Layers.SoftnessSlider with
/// their ...Text entries) and a note.
struct plTerrainSidePanelDesc
{
  plString m_sTitle;            ///< "Layers"
  plString m_sCount;            ///< "6 layers"
  plString m_sCollapseElement;
  plHybridArray<plTerrainSidePanelRow, 16> m_Rows;
  plHybridArray<plTerrainSidePanelRow, 1> m_FooterRows;
  plHybridArray<plTerrainSidePanelSetting, 2> m_Actions; ///< buttons under the rows: label and element
  plHybridArray<plTerrainSidePanelSetting, 8> m_Settings;
  plString m_sNote;
};

namespace plTerrainSidePanel
{
  constexpr float PanelWidth = 264.0f;
  constexpr float TabWidth = 30.0f;

  /// The panel's document root, sized vView.y high and PanelWidth wide.
  plUiPanel* Build(const plTerrainSidePanelDesc& desc, const plVec2& vView, plBlackboard& ref_board);

  /// The collapsed tab: « over the active row's thumbnail and the title reading upwards; the whole tab is the
  /// sExpandElement button.
  plUiPanel* BuildTab(plStringView sExpandElement, plStringView sTitle, plStringView sTooltip, const plTerrainSidePanelRow& active, const plVec2& vView, plBlackboard& ref_board);

  /// The thumbnail of a row: its image over its colour.
  void BuildThumbnail(plUiElement* pParent, const plTerrainSidePanelRow& row, float x, float y, float fSize, plBlackboard& ref_board, plStringView sBinding);
} // namespace plTerrainSidePanel
