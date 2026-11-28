#pragma once

#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <EditorUi/Widgets.h>
#include <GameUiPlugin/Elements/UiElements.h>

/// \brief What the Terrain mode's overlays (the strip, the layer panel and the ring) build their UI documents from.
namespace plTerrainEditUi
{
  /// Height of a key cap.
  constexpr float KeyHeight = 16.0f;

  /// Places an element at a rect of its parent, in logical units from the parent's top-left.
  inline void Place(plUiElement* pElement, float x, float y, float fWidth, float fHeight)
  {
    pElement->m_vAnchorMin = pElement->m_vAnchorMax = plVec2::MakeZero();
    pElement->m_vOffsets = plVec4(x, y, fWidth, fHeight);
  }

  inline float GetKeyCapWidth(plStringView sKey)
  {
    return plMath::Ceil(plEditorUi::MeasureCodeText(sKey, plEditorUi::MinFontSize)) + 10.0f;
  }

  /// A key cap ("Q", "Esc") with its top-left at x, y; returns its width.
  inline float BuildKeyCap(plUiElement* pParent, plStringView sKey, float x, float y)
  {
    using namespace plEditorUi;

    const float fWidth = GetKeyCapWidth(sKey);

    plUiPanel* pEdge = Panel(pParent);
    Place(pEdge, x, y, fWidth, KeyHeight);
    pEdge->m_Color = Border();
    pEdge->m_vCornerRadius = plVec4(3);

    plUiPanel* pFace = Panel(pEdge);
    Place(pFace, 1.0f, 1.0f, fWidth - 2.0f, KeyHeight - 3.0f);
    pFace->m_Color = Surface();
    pFace->m_vCornerRadius = plVec4(2);

    plUiText* pText = Text(pEdge, sKey);
    Place(pText, 0.0f, 0.0f, fWidth, KeyHeight - 1.0f);
    pText->m_hFont = GetCodeFont();
    pText->m_uiFontSize = MinFontSize;
    pText->m_Color = Dim();
    pText->m_HAlign = plUiTextHAlign::Center;

    return fWidth;
  }

  /// The radius sliders are logarithmic: fine control for small brushes.
  inline float RadiusToSlider(float fRadius)
  {
    const float fMin = plTerrainEditSettings::s_fMinRadius;
    const float fMax = plTerrainEditSettings::s_fMaxRadius;
    return plMath::Clamp(plMath::Ln(fRadius / fMin) / plMath::Ln(fMax / fMin), 0.0f, 1.0f);
  }

  inline float SliderToRadius(float fValue)
  {
    const float fMin = plTerrainEditSettings::s_fMinRadius;
    const float fMax = plTerrainEditSettings::s_fMaxRadius;
    return fMin * plMath::Pow(fMax / fMin, plMath::Clamp(fValue, 0.0f, 1.0f));
  }

  inline plString FormatRadius(float fRadius)
  {
    plStringBuilder s;
    s.SetFormat("{} m", plArgF(fRadius, fRadius < 10.0f ? 2 : 1));
    return s;
  }

  inline plString FormatPercent(float fValue)
  {
    plStringBuilder s;
    s.SetFormat("{} %", plMath::RoundToInt(fValue * 100.0f));
    return s;
  }
} // namespace plTerrainEditUi
