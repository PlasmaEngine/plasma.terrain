#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorFramework/DocumentWindow/EngineDocumentWindow.h>
#include <EditorFramework/DocumentWindow/EngineViewWidget.h>
#include <EditorPluginScene/Scene/Scene2Document.h>
#include <EditorPluginScene/WorldStreaming/PartitionEditing.h>
#include <EditorPluginTerrain/Commands/TerrainTileEditCommand.h>
#include <EditorPluginTerrain/Dialogs/TerrainDialogs.h>
#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <EditorUi/Widgets.h>
#include <Foundation/IO/MemoryStream.h>
#include <Foundation/Serialization/ReflectionSerializer.h>
#include <Foundation/IO/OpenDdlWriter.h>
#include <Foundation/Math/ColorScheme.h>
#include <Foundation/Time/Stopwatch.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <TerrainPlugin/Components/TerrainHeightfieldComponent.h>
#include <ToolsFoundation/CommandHistory/CommandHistory.h>
#include <ToolsFoundation/Object/ObjectAccessorBase.h>
#include <ToolsFoundation/Selection/SelectionManager.h>

PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainEditContext, 1, plRTTINoAllocator)
PL_END_DYNAMIC_REFLECTED_TYPE;

plEvent<const plTerrainEditEvent&> plTerrainEditContext::s_Events;

namespace
{
  constexpr plUInt32 s_uiCircleSamples = 64;
  constexpr float s_fDabSpacing = 0.2f;   ///< of the radius, between the dabs of a stroke
  constexpr float s_fAmountPerDab = 0.05f; ///< of the radius: how far Raise, Lower and Noise move a dab at full strength
  constexpr plInt64 s_iPreviewIntervalMs = 33;

  float FloatSetting(plStringView sKey, float fDefault, float fMin, float fMax)
  {
    const plString sValue = plEditorUi::LoadSetting(sKey);
    double fValue = 0.0;
    if (sValue.IsEmpty() || plConversionUtils::StringToFloat(sValue, fValue).Failed())
      return fDefault;
    return plMath::Clamp(static_cast<float>(fValue), fMin, fMax);
  }

  plInt32 IntSetting(plStringView sKey, plInt32 iDefault)
  {
    const plString sValue = plEditorUi::LoadSetting(sKey);
    plInt32 iValue = 0;
    if (sValue.IsEmpty() || plConversionUtils::StringToInt(sValue, iValue).Failed())
      return iDefault;
    return iValue;
  }

  void SaveNumber(plStringView sKey, double fValue)
  {
    plStringBuilder s;
    s.SetFormat("{}", fValue);
    plEditorUi::SaveSetting(sKey, s);
  }

  const char* GetOpVerb(plTerrainBrushOp::Enum op)
  {
    switch (op)
    {
      case plTerrainBrushOp::Raise:
        return "raise";
      case plTerrainBrushOp::Lower:
        return "lower";
      case plTerrainBrushOp::Smooth:
        return "smooth";
      case plTerrainBrushOp::Flatten:
        return "flatten";
      case plTerrainBrushOp::Noise:
        return "add noise";
      case plTerrainBrushOp::Paint:
        return "paint";
      case plTerrainBrushOp::Erase:
        return "erase";
      case plTerrainBrushOp::Hole:
        return "cut holes";
      case plTerrainBrushOp::FillHole:
        return "fill holes";
    }
    return "edit";
  }

  const char* GetUndoText(plTerrainBrushOp::Enum op)
  {
    switch (op)
    {
      case plTerrainBrushOp::Paint:
      case plTerrainBrushOp::Erase:
        return "Paint Terrain";
      case plTerrainBrushOp::Hole:
      case plTerrainBrushOp::FillHole:
        return "Terrain Holes";
      default:
        return "Sculpt Terrain";
    }
  }

  bool IsLayerOp(plTerrainBrushOp::Enum op)
  {
    return op == plTerrainBrushOp::Paint || op == plTerrainBrushOp::Erase || op == plTerrainBrushOp::Hole || op == plTerrainBrushOp::FillHole;
  }

  /// Ops that paint layers in this stroke: the layer ops, and Erode with a deposit layer.
  bool PaintsLayers(plTerrainBrushOp::Enum op, const plTerrainEditSettings& settings)
  {
    return IsLayerOp(op) || (op == plTerrainBrushOp::Erode && settings.m_Brush.m_iDepositLayer >= 0);
  }

  /// The object's global transform from its and its parents' local transform properties, so objects of any layer of
  /// the scene can be placed, whichever layer is active.
  plTransform ComputeTargetTransform(const plDocumentObject* pObject)
  {
    plTransform t = plGameObjectDocument::QueryLocalTransform(pObject);
    for (const plDocumentObject* pParent = pObject->GetParent(); pParent != nullptr && pParent->GetType() == plGetStaticRTTI<plGameObject>(); pParent = pParent->GetParent())
      t = plGameObjectDocument::QueryLocalTransform(pParent) * t;
    return t;
  }

  plScene2Document* GetScene2(plGameObjectDocument* pDocument)
  {
    return plDynamicCast<plScene2Document*>(pDocument);
  }
} // namespace

//////////////////////////////////////////////////////////////////////////
// settings

plTerrainBrushOp::Enum plTerrainEditSettings::GetOp() const
{
  switch (m_Tab)
  {
    case plTerrainEditTab::Paint:
      return m_PaintOp;
    case plTerrainEditTab::Holes:
      return m_HoleOp;
    default:
      return m_SculptOp;
  }
}

void plTerrainEditSettings::Load()
{
  m_Tab = static_cast<plTerrainEditTab::Enum>(plMath::Clamp(IntSetting("TerrainEdit.Tab", 0), 0, static_cast<plInt32>(plTerrainEditTab::Tiles)));

  const plInt32 iSculpt = IntSetting("TerrainEdit.SculptOp", plTerrainBrushOp::Raise);
  const bool bSculptOp = (iSculpt >= plTerrainBrushOp::Raise && iSculpt <= plTerrainBrushOp::Noise) || iSculpt == plTerrainBrushOp::Pattern || iSculpt == plTerrainBrushOp::Erode;
  m_SculptOp = bSculptOp ? static_cast<plTerrainBrushOp::Enum>(iSculpt) : plTerrainBrushOp::Raise;
  m_PaintOp = IntSetting("TerrainEdit.PaintOp", plTerrainBrushOp::Paint) == plTerrainBrushOp::Erase ? plTerrainBrushOp::Erase : plTerrainBrushOp::Paint;
  m_HoleOp = IntSetting("TerrainEdit.HoleOp", plTerrainBrushOp::Hole) == plTerrainBrushOp::FillHole ? plTerrainBrushOp::FillHole : plTerrainBrushOp::Hole;

  m_fRadius = FloatSetting("TerrainEdit.Radius", 8.0f, s_fMinRadius, s_fMaxRadius);
  m_fStrength = FloatSetting("TerrainEdit.Strength", 0.5f, 0.0f, 1.0f);
  m_fFalloff = FloatSetting("TerrainEdit.Falloff", 0.5f, 0.0f, 1.0f);
  m_fNoiseScale = FloatSetting("TerrainEdit.NoiseScale", 16.0f, 1.0f, 1024.0f);
  m_uiLayer = static_cast<plUInt8>(plMath::Clamp(IntSetting("TerrainEdit.Layer", 1), 0, 254));
  m_uiLockedLayers = static_cast<plUInt32>(IntSetting("TerrainEdit.LockedLayers", 0));
  m_bShowLayer = plEditorUi::LoadSetting("TerrainEdit.ShowLayer") == "1";
  m_bLayerPanelCollapsed = plEditorUi::LoadSetting("TerrainEdit.LayerPanelCollapsed") == "1";
  m_bBrushPanelCollapsed = plEditorUi::LoadSetting("TerrainEdit.BrushPanelCollapsed") == "1";
  m_sBrushAsset = plEditorUi::LoadSetting("TerrainEdit.BrushAsset");

  // the brush's own settings, as the reflection serializer wrote them
  const plString sBrush = plEditorUi::LoadSetting("TerrainEdit.Brush");
  if (!sBrush.IsEmpty())
  {
    plRawMemoryStreamReader reader(sBrush.GetData(), sBrush.GetElementCount());
    plReflectionSerializer::ReadObjectPropertiesFromDDL(reader, *plGetStaticRTTI<plTerrainBrushPreset>(), &m_Brush);
  }
}

void plTerrainEditSettings::Save() const
{
  SaveNumber("TerrainEdit.Tab", m_Tab);
  SaveNumber("TerrainEdit.SculptOp", m_SculptOp);
  SaveNumber("TerrainEdit.PaintOp", m_PaintOp);
  SaveNumber("TerrainEdit.HoleOp", m_HoleOp);
  SaveNumber("TerrainEdit.Radius", m_fRadius);
  SaveNumber("TerrainEdit.Strength", m_fStrength);
  SaveNumber("TerrainEdit.Falloff", m_fFalloff);
  SaveNumber("TerrainEdit.NoiseScale", m_fNoiseScale);
  SaveNumber("TerrainEdit.Layer", m_uiLayer);
  SaveNumber("TerrainEdit.LockedLayers", static_cast<plInt32>(m_uiLockedLayers));
  plEditorUi::SaveSetting("TerrainEdit.ShowLayer", m_bShowLayer ? "1" : "0");
  plEditorUi::SaveSetting("TerrainEdit.LayerPanelCollapsed", m_bLayerPanelCollapsed ? "1" : "0");
  plEditorUi::SaveSetting("TerrainEdit.BrushPanelCollapsed", m_bBrushPanelCollapsed ? "1" : "0");
  plEditorUi::SaveSetting("TerrainEdit.BrushAsset", m_sBrushAsset);

  plContiguousMemoryStreamStorage storage;
  plMemoryStreamWriter writer(&storage);
  plReflectionSerializer::WriteObjectToDDL(writer, plGetStaticRTTI<plTerrainBrushPreset>(), &m_Brush, false, plOpenDdlWriter::TypeStringMode::Compliant);
  plStringBuilder sBrush;
  sBrush.SetSubString_ElementCount(reinterpret_cast<const char*>(storage.GetData()), storage.GetStorageSize32());
  plEditorUi::SaveSetting("TerrainEdit.Brush", sBrush);
}

//////////////////////////////////////////////////////////////////////////
// session

plTerrainEditContext::plTerrainEditContext()
{
  const plBitflags<plGizmoFlags> lineFlags = plGizmoFlags::OnTop | plGizmoFlags::ShowInOrtho;
  m_hBrush.ConfigureHandle(this, plEngineGizmoHandleType::CustomLines, plColor::White, lineFlags);
  m_hBrushInner.ConfigureHandle(this, plEngineGizmoHandleType::CustomLines, plColor::White, lineFlags);
  m_hBrushOff.ConfigureHandle(this, plEngineGizmoHandleType::CustomLines, plColorScheme::LightUI(plColorScheme::Red), lineFlags);
  m_hSlot.ConfigureHandle(this, plEngineGizmoHandleType::CustomLines, plColorScheme::LightUI(plColorScheme::Green), lineFlags);

  m_Settings.Load();

  SetVisible(false);
  SetTransformation(plTransform::MakeIdentity());
}

plTerrainEditContext::~plTerrainEditContext()
{
  End();
  Unsubscribe();
}

void plTerrainEditContext::Begin(plGameObjectDocument* pDocument)
{
  End();

  if (pDocument == nullptr)
    return;

  m_pDocument = pDocument;
  m_Hover = Hit();

  Subscribe();
  SetVisible(true);
  Refresh();

  // edits that were not saved when the engine process last restarted
  plTerrainTileStore::GetSingleton()->SendAllPreviews(m_pDocument);
  Broadcast();
}

void plTerrainEditContext::End()
{
  if (!IsEditing())
    return;

  if (m_bStroke)
    EndStroke(true);

  Unsubscribe();

  m_Targets.Clear();
  m_TileSet.Clear();
  m_pDocument = nullptr;
  m_Hover = Hit();
  m_bRingOpen = false;
  m_pRingView = nullptr;
  m_pHoverView = nullptr;

  SetVisible(false);
  UpdateBrushVisuals();
  Broadcast();
}

void plTerrainEditContext::Update()
{
  if (!IsEditing())
    return;

  // cells streaming in and out change the targets
  if (plScene2Document* pScene = GetScene2(m_pDocument))
  {
    plHybridArray<plSceneDocument*, 32> layers;
    pScene->GetLoadedLayers(layers);
    if (layers.GetCount() != m_uiLoadedLayers)
      m_bDirty = true;
  }

  if (m_bDirty && !m_bStroke)
    Refresh();
}

void plTerrainEditContext::Broadcast(bool bHoverOnly)
{
  plTerrainEditEvent e;
  e.m_pContext = this;
  e.m_bHoverOnly = bHoverOnly;
  s_Events.Broadcast(e);
}

void plTerrainEditContext::Notify()
{
  m_Settings.Save();
  UpdateBrushVisuals();
  UpdateInfoText();
  Broadcast();
}

void plTerrainEditContext::SetTab(plTerrainEditTab::Enum tab)
{
  m_Settings.m_Tab = tab;
  m_bRingOpen = false; // its entries are the tab's
  Notify();
}

void plTerrainEditContext::SetOp(plTerrainBrushOp::Enum op)
{
  // another brush than the asset's: the Brushes panel no longer shows the asset as the one in use
  m_Settings.m_sBrushAsset.Clear();

  switch (op)
  {
    case plTerrainBrushOp::Paint:
    case plTerrainBrushOp::Erase:
      m_Settings.m_PaintOp = op;
      m_Settings.m_Tab = plTerrainEditTab::Paint;
      break;
    case plTerrainBrushOp::Hole:
    case plTerrainBrushOp::FillHole:
      m_Settings.m_HoleOp = op;
      m_Settings.m_Tab = plTerrainEditTab::Holes;
      break;
    default:
      m_Settings.m_SculptOp = op;
      m_Settings.m_Tab = plTerrainEditTab::Sculpt;
      break;
  }
  Notify();
}

void plTerrainEditContext::SetRadius(float fRadius)
{
  m_Settings.m_fRadius = plMath::Clamp(fRadius, plTerrainEditSettings::s_fMinRadius, plTerrainEditSettings::s_fMaxRadius);
  Notify();
}

void plTerrainEditContext::SetStrength(float fStrength)
{
  m_Settings.m_fStrength = plMath::Clamp(fStrength, 0.0f, 1.0f);
  Notify();
}

void plTerrainEditContext::SetFalloff(float fFalloff)
{
  m_Settings.m_fFalloff = plMath::Clamp(fFalloff, 0.0f, 1.0f);
  Notify();
}

void plTerrainEditContext::SetLayer(plUInt8 uiLayer)
{
  m_Settings.m_uiLayer = plMath::Min<plUInt8>(uiLayer, 254);
  Notify();
}

void plTerrainEditContext::SetNoiseScale(float fScale)
{
  m_Settings.m_fNoiseScale = plMath::Clamp(fScale, 1.0f, 1024.0f);
  Notify();
}

void plTerrainEditContext::SetFlattenTarget(float fHeight)
{
  m_bHasFlattenTarget = true;
  m_fFlattenTarget = fHeight;
  Notify();
}

void plTerrainEditContext::ClearFlattenTarget()
{
  m_bHasFlattenTarget = false;
  Notify();
}

plUInt32 plTerrainEditContext::GetEditableCount() const
{
  plUInt32 uiCount = 0;
  for (const Target& target : m_Targets)
    uiCount += target.m_sProblem.IsEmpty() ? 1 : 0;
  return uiCount;
}

bool plTerrainEditContext::SampleHeight(plVec2 vPosition, float& out_fHeight) const
{
  return m_TileSet.SampleHeight(vPosition, out_fHeight);
}

//////////////////////////////////////////////////////////////////////////
// targets

void plTerrainEditContext::CollectComponents(const plDocumentObject* pObject, plDynamicArray<const plDocumentObject*>& inout_components) const
{
  for (const plDocumentObject* pChild : pObject->GetChildren())
  {
    if (pChild->GetParentProperty() == "Components")
    {
      if (pChild->GetType() == plGetStaticRTTI<plTerrainHeightfieldComponent>() && !inout_components.Contains(pChild))
        inout_components.PushBack(pChild);
    }
    else if (pChild->GetParentProperty() == "Children")
    {
      CollectComponents(pChild, inout_components);
    }
  }
}

void plTerrainEditContext::CollectAll(const plDocumentObjectManager* pManager, plDynamicArray<const plDocumentObject*>& inout_components) const
{
  if (pManager != nullptr)
    CollectComponents(pManager->GetRootObject(), inout_components);
}

void plTerrainEditContext::Refresh()
{
  m_bDirty = false;

  if (!IsEditing())
    return;

  plScene2Document* pScene2 = GetScene2(m_pDocument);
  plPartitionEditing* pPartition = (pScene2 != nullptr && pScene2->IsPartitionMode()) ? pScene2->GetPartitionEditing() : nullptr;

  // every document whose objects are in the views: the scene and its loaded layers
  plHybridArray<const plDocumentObjectManager*, 32> managers;
  managers.PushBack(m_pDocument->GetObjectManager());
  if (pScene2 != nullptr)
  {
    if (!managers.Contains(pScene2->GetSceneObjectManager()))
      managers.PushBack(pScene2->GetSceneObjectManager());

    plHybridArray<plSceneDocument*, 32> layers;
    pScene2->GetLoadedLayers(layers);
    m_uiLoadedLayers = layers.GetCount();
    for (plSceneDocument* pLayer : layers)
    {
      if (!managers.Contains(pLayer->GetObjectManager()))
        managers.PushBack(pLayer->GetObjectManager());
    }
  }

  plHybridArray<const plDocumentObject*, 64> components;
  if (!m_bTargetAll)
  {
    for (const plDocumentObject* pSelected : m_pSelectionManager->GetSelection())
    {
      // a selected component stands for its object
      const plDocumentObject* pGameObject = pSelected->GetType()->IsDerivedFrom<plComponent>() ? pSelected->GetParent() : pSelected;
      if (pGameObject != nullptr)
        CollectComponents(pGameObject, components);
    }
  }

  // no heightfield selected (nothing, or a camera, a light, the ground): every heightfield in view
  if (components.IsEmpty())
  {
    for (const plDocumentObjectManager* pManager : managers)
      CollectAll(pManager, components);
  }

  plTerrainTileStore* pStore = plTerrainTileStore::GetSingleton();

  plDynamicArray<Target> targets;
  targets.Reserve(components.GetCount());
  m_TileSet.Clear();

  for (const plDocumentObject* pComponent : components)
  {
    const plDocumentObject* pObject = pComponent->GetParent();
    Target& target = targets.ExpandAndGetRef();
    target.m_Component = pComponent->GetGuid();
    target.m_Object = pObject->GetGuid();
    target.m_sName = pObject->GetTypeAccessor().GetValue("Name").ConvertTo<plString>();

    // which document owns it, and whether this mode can edit it there
    const plDocument* pOwner = nullptr;
    for (const plDocumentObjectManager* pManager : managers)
    {
      if (pManager->GetObject(target.m_Component) == pComponent)
      {
        pOwner = pManager->GetDocument();
        break;
      }
    }

    const bool bActive = m_pDocument->GetObjectManager()->GetObject(target.m_Component) == pComponent;
    if (pPartition != nullptr)
      target.m_Cell = pPartition->FindCellOfObject(pObject);

    if (!bActive && !target.m_Cell.IsValid())
      target.m_sProblem = "it is in another layer; make that layer active to edit it";

    const plTransform transform = ComputeTargetTransform(pObject);
    const plVec3 vScale = transform.m_vScale;
    const bool bUpright = transform.m_qRotation.IsEqualRotation(plQuat::MakeIdentity(), 0.001f);
    const bool bUniform = plMath::IsEqual(vScale.x, vScale.y, 0.001f) && vScale.x > 0.0f;

    if (!bUpright || !bUniform)
    {
      target.m_sProblem = "it is rotated or scaled unevenly; the tools edit axis-aligned tiles";
      continue;
    }

    plString sProblem;
    target.m_pTile = pStore->GetTile(m_pDocument, pOwner != nullptr ? pOwner : m_pDocument, pComponent, sProblem);
    if (target.m_pTile == nullptr)
    {
      target.m_sProblem = sProblem;
      continue;
    }

    const float fSize = pComponent->GetTypeAccessor().GetValue("Size").ConvertTo<float>();

    plTerrainTileSet::Tile tile;
    tile.m_pData = &target.m_pTile->m_Data;
    tile.m_vOrigin = transform.m_vPosition;
    tile.m_fGridSpacing = vScale.x * fSize / static_cast<float>(target.m_pTile->m_Data.GetCellsPerSide());
    tile.m_bEditable = target.m_sProblem.IsEmpty();
    target.m_uiSetIndex = m_TileSet.AddTile(tile);
  }

  m_Targets = std::move(targets);
  m_Hover = Hit();
  m_sUnderBrush.Clear();

  UpdateLayerSource();
  UpdateCoverage();
  UpdateBrushVisuals();
  UpdateInfoText();
  Broadcast();
}

void plTerrainEditContext::UpdateCoverage()
{
  plDynamicArray<double> coverage;
  coverage.SetCount(256, 0.0);

  double fTotal = 0.0;
  for (const Target& target : m_Targets)
  {
    if (target.m_pTile == nullptr)
      continue;
    plTerrainAddLayerCoverage(target.m_pTile->m_Data, target.m_pTile->m_uiBaseLayer, coverage);
    fTotal += target.m_pTile->m_Data.GetHeights().GetCount();
  }

  m_CoverageLayers.Clear();
  m_CoverageShares.Clear();

  if (fTotal <= 0.0)
    return;

  for (plUInt32 i = 0; i < 255; ++i)
  {
    if (coverage[i] <= 0.0)
      continue;

    m_CoverageLayers.PushBack(static_cast<plUInt8>(i));
    m_CoverageShares.PushBack(static_cast<float>(coverage[i] / fTotal));
  }

  // strongest first
  for (plUInt32 i = 1; i < m_CoverageLayers.GetCount(); ++i)
  {
    for (plUInt32 j = i; j > 0 && m_CoverageShares[j] > m_CoverageShares[j - 1]; --j)
    {
      plMath::Swap(m_CoverageShares[j], m_CoverageShares[j - 1]);
      plMath::Swap(m_CoverageLayers[j], m_CoverageLayers[j - 1]);
    }
  }
}

void plTerrainEditContext::GetLayerCoverage(plDynamicArray<plUInt8>& out_layers, plDynamicArray<float>& out_shares, plUInt32 uiMax) const
{
  out_layers.Clear();
  out_shares.Clear();
  for (plUInt32 i = 0; i < plMath::Min(uiMax, m_CoverageLayers.GetCount()); ++i)
  {
    out_layers.PushBack(m_CoverageLayers[i]);
    out_shares.PushBack(m_CoverageShares[i]);
  }
}

float plTerrainEditContext::GetLayerShare(plUInt8 uiLayer) const
{
  for (plUInt32 i = 0; i < m_CoverageLayers.GetCount(); ++i)
  {
    if (m_CoverageLayers[i] == uiLayer)
      return m_CoverageShares[i];
  }
  return 0.0f;
}

void plTerrainEditContext::GetPanelLayers(plDynamicArray<plUInt8>& out_layers) const
{
  out_layers.Clear();

  const plUInt8 uiBase = GetBaseLayer();
  const plUInt32 uiCount = m_pLayerSource != nullptr ? m_pLayerSource->GetLayerCount() : 32;

  bool bAnyNamed = false;
  plUInt8 uiFirstFree = 255;
  for (plUInt32 i = 0; i < uiCount; ++i)
  {
    const plUInt8 uiLayer = static_cast<plUInt8>(i);
    if (uiLayer == uiBase)
      continue;

    const bool bNamed = m_pLayerSource != nullptr && !m_pLayerSource->GetLayer(uiLayer).m_sTexture.IsEmpty();
    bAnyNamed |= bNamed;

    if (bNamed || GetLayerShare(uiLayer) > 0.0f || uiLayer == m_Settings.m_uiLayer)
      out_layers.PushBack(uiLayer);
    else if (uiFirstFree == 255)
      uiFirstFree = uiLayer;
  }

  // a material that names no layers still offers an unpainted one, so there is always a new layer to start
  if (!bAnyNamed && uiFirstFree != 255)
  {
    out_layers.PushBack(uiFirstFree);
    out_layers.Sort();
  }
}

bool plTerrainEditContext::IsLayerLocked(plUInt8 uiLayer) const
{
  return uiLayer < 32 && uiLayer != GetBaseLayer() && (m_Settings.m_uiLockedLayers & (1u << uiLayer)) != 0;
}

void plTerrainEditContext::SetLayerLocked(plUInt8 uiLayer, bool bLocked)
{
  if (uiLayer >= 32)
    return;

  if (bLocked)
    m_Settings.m_uiLockedLayers |= (1u << uiLayer);
  else
    m_Settings.m_uiLockedLayers &= ~(1u << uiLayer);
  Notify();
}

void plTerrainEditContext::SetLayerPanelCollapsed(bool bCollapsed)
{
  m_Settings.m_bLayerPanelCollapsed = bCollapsed;
  Notify();
}

void plTerrainEditContext::SetSidePanelCollapsed(bool bCollapsed)
{
  if (m_Settings.m_Tab == plTerrainEditTab::Sculpt)
    m_Settings.m_bBrushPanelCollapsed = bCollapsed;
  else
    m_Settings.m_bLayerPanelCollapsed = bCollapsed;
  Notify();
}

//////////////////////////////////////////////////////////////////////////
// ring

void plTerrainEditContext::GetRingLayers(plDynamicArray<plUInt8>& out_layers) const
{
  out_layers.Clear();

  // the Sculpt tab's ring holds the Brushes panel's rows, by their index
  if (m_Settings.m_Tab == plTerrainEditTab::Sculpt)
  {
    plHybridArray<BrushRow, 16> brushes;
    GetBrushRows(brushes);
    for (plUInt32 i = 0; i < plMath::Min(brushes.GetCount(), 12u); ++i)
      out_layers.PushBack(static_cast<plUInt8>(i));
    return;
  }

  plHybridArray<plUInt8, 32> rows;
  GetPanelLayers(rows);

  out_layers.PushBack(GetBaseLayer());
  for (plUInt32 i = 0; i < plMath::Min(rows.GetCount(), 11u); ++i)
    out_layers.PushBack(rows[i]);
}

plVec2 plTerrainEditContext::GetRingEntryOffset(plUInt32 uiEntry, plUInt32 uiCount)
{
  // clockwise from the top
  const plAngle a = plAngle::MakeFromRadian(plMath::Pi<float>() * 2.0f * uiEntry / plMath::Max(uiCount, 1u) - plMath::Pi<float>() * 0.5f);
  return plVec2(plMath::Cos(a), plMath::Sin(a)) * s_fRingRadius;
}

plInt32 plTerrainEditContext::FindRingEntry(const plVec2& vViewPosition) const
{
  if (!m_bRingOpen)
    return -1;

  plHybridArray<plUInt8, 12> layers;
  GetRingLayers(layers);

  for (plUInt32 i = 0; i < layers.GetCount(); ++i)
  {
    const plVec2 vEntry = m_vRingCenter + GetRingEntryOffset(i, layers.GetCount());
    if ((vViewPosition - vEntry).GetLength() <= s_fRingEntrySize * 0.5f + 2.0f)
      return static_cast<plInt32>(i);
  }
  return -1;
}

bool plTerrainEditContext::OpenRing()
{
  // the view the brush was last drawn in, while the cursor is still over it
  if (m_pHoverView == nullptr || GetOwnerView() != m_pHoverView)
    return false;

  return OpenRingAt(m_pHoverView, m_vMouse);
}

bool plTerrainEditContext::OpenRingAt(plEngineViewWidget* pView, const plVec2& vPosition)
{
  const bool bRingTab = m_Settings.m_Tab == plTerrainEditTab::Paint || m_Settings.m_Tab == plTerrainEditTab::Sculpt;
  if (!IsEditing() || m_bStroke || !bRingTab || pView == nullptr)
    return false;

  // centred on the brush, moved in so the whole ring is inside the view
  const plVec2 vView = pView->GetViewportSize();
  const float fReach = s_fRingRadius + s_fRingEntrySize * 0.5f + 4.0f;
  const float fRight = plMath::Max(fReach, vView.x - fReach);
  const float fBottom = plMath::Max(fReach, vView.y - fReach);

  m_bRingOpen = true;
  m_pRingView = pView;
  m_vRingCenter = plVec2(plMath::Clamp(vPosition.x, fReach, fRight), plMath::Clamp(vPosition.y, fReach, fBottom));
  m_fRingRadius = m_Settings.m_fRadius;
  m_fRingStrength = m_Settings.m_fStrength;
  m_fRingFalloff = m_Settings.m_fFalloff;
  Broadcast();
  return true;
}

void plTerrainEditContext::PickRingLayer(plUInt8 uiLayer)
{
  if (m_Settings.m_Tab == plTerrainEditTab::Sculpt)
  {
    plHybridArray<BrushRow, 16> brushes;
    GetBrushRows(brushes);
    if (uiLayer < brushes.GetCount())
    {
      const plStatus used = UseBrush(brushes[uiLayer]);
      if (used.Failed())
        plLog::Warning("Terrain: {}", used.m_sMessage);
    }
    return;
  }

  if (uiLayer == GetBaseLayer())
  {
    SetOp(plTerrainBrushOp::Erase);
    return;
  }

  m_Settings.m_uiLayer = uiLayer;
  SetOp(plTerrainBrushOp::Paint);
}

void plTerrainEditContext::CloseRing(bool bPickUnderCursor, bool bRevert)
{
  if (!m_bRingOpen)
    return;

  if (bPickUnderCursor)
  {
    // the cursor may be over the ring's own picture, which has the mouse there: ask the screen
    plVec2 vPosition;
    if (plEngineViewWidget::FindEngineShellViewAt(plEngineViewWidget::GetCursorScreenPosition(), vPosition) == m_pRingView)
    {
      const plInt32 iEntry = FindRingEntry(vPosition);
      if (iEntry >= 0)
      {
        plHybridArray<plUInt8, 12> layers;
        GetRingLayers(layers);
        PickRingLayer(layers[iEntry]);
      }
    }
  }

  m_bRingOpen = false;
  m_pRingView = nullptr;

  if (bRevert)
  {
    m_Settings.m_fRadius = m_fRingRadius;
    m_Settings.m_fStrength = m_fRingStrength;
    m_Settings.m_fFalloff = m_fRingFalloff;
  }

  Notify();
}

//////////////////////////////////////////////////////////////////////////
// layers

void plTerrainEditContext::UpdateLayerSource()
{
  // the layers come from the material of the first editable tile; one terrain shares one material
  plString sMaterial;
  if (const Target* pReference = GetReferenceTarget())
  {
    plScene2Document* pScene2 = GetScene2(m_pDocument);
    plPartitionEditing* pPartition = (pScene2 != nullptr && pScene2->IsPartitionMode()) ? pScene2->GetPartitionEditing() : nullptr;
    const plDocumentObject* pComponent = pPartition != nullptr ? pPartition->FindObject(pReference->m_Component) : m_pDocument->GetObjectManager()->GetObject(pReference->m_Component);
    if (pComponent != nullptr)
      sMaterial = pComponent->GetTypeAccessor().GetValue("Material").ConvertTo<plString>();
  }

  if (m_pLayerSource != nullptr && sMaterial == m_sLayerMaterial)
    return;

  m_sLayerMaterial = sMaterial;
  m_pLayerSource = plTerrainLayerSource::Create(sMaterial);
}

plTerrainLayerInfo plTerrainEditContext::GetLayerInfo(plUInt8 uiLayer) const
{
  if (m_pLayerSource != nullptr)
    return m_pLayerSource->GetLayer(uiLayer);

  plTerrainLayerInfo info;
  info.m_uiIndex = uiLayer;
  plStringBuilder sName;
  sName.SetFormat("Layer {}", uiLayer);
  info.m_sName = sName;
  info.m_Swatch = plColorGammaUB(128, 128, 128);
  return info;
}

plUInt8 plTerrainEditContext::GetBaseLayer() const
{
  const Target* pReference = GetReferenceTarget();
  return (pReference != nullptr && pReference->m_pTile != nullptr) ? pReference->m_pTile->m_uiBaseLayer : 0;
}

void plTerrainEditContext::GetUnderBrush(plDynamicArray<plUInt8>& out_layers, plDynamicArray<float>& out_shares, bool& out_bHole) const
{
  out_layers.Clear();
  out_shares.Clear();
  out_bHole = false;

  if (!m_Hover.m_bValid)
    return;

  float fHeight = 0.0f;
  plUInt32 uiTile = plInvalidIndex;
  if (!m_TileSet.SampleHeight(m_Hover.m_vPosition.GetAsVec2(), fHeight, &uiTile))
    return;

  const Target* pTarget = nullptr;
  for (const Target& target : m_Targets)
  {
    if (target.m_uiSetIndex == uiTile && target.m_pTile != nullptr)
      pTarget = &target;
  }
  if (pTarget == nullptr)
    return;

  // the vertex nearest the brush centre
  const plTerrainTileData& data = pTarget->m_pTile->m_Data;
  const plTerrainTileSet::Tile& tile = m_TileSet.GetTile(uiTile);
  const plVec2 vLocal = (m_Hover.m_vPosition.GetAsVec2() - tile.m_vOrigin.GetAsVec2()) / tile.m_fGridSpacing;
  const plUInt32 uiLast = data.GetCellsPerSide();
  const plUInt32 uiX = static_cast<plUInt32>(plMath::Clamp(plMath::Round(vLocal.x), 0.0f, static_cast<float>(uiLast)));
  const plUInt32 uiY = static_cast<plUInt32>(plMath::Clamp(plMath::Round(vLocal.y), 0.0f, static_cast<float>(uiLast)));

  if (!data.HasLayers())
  {
    out_layers.PushBack(pTarget->m_pTile->m_uiBaseLayer);
    out_shares.PushBack(1.0f);
    return;
  }

  const plUInt64 uiPacked = data.GetLayers(uiX, uiY);
  if (plTerrainTileData::IsHole(uiPacked))
  {
    out_bHole = true;
    return;
  }

  plUInt8 indices[3], weights[3];
  plTerrainTileData::UnpackLayers(uiPacked, indices, weights);

  plUInt32 uiTotal = 0;
  for (plUInt32 i = 0; i < 3; ++i)
    uiTotal += weights[i];
  if (uiTotal == 0)
    return;

  // strongest first
  plUInt32 order[3] = {0, 1, 2};
  for (plUInt32 i = 1; i < 3; ++i)
    for (plUInt32 j = i; j > 0 && weights[order[j]] > weights[order[j - 1]]; --j)
      plMath::Swap(order[j], order[j - 1]);

  for (plUInt32 o : order)
  {
    if (weights[o] == 0)
      continue;
    out_layers.PushBack(indices[o]);
    out_shares.PushBack(static_cast<float>(weights[o]) / uiTotal);
  }
}

plString plTerrainEditContext::ComputeUnderBrush() const
{
  plHybridArray<plUInt8, 3> layers;
  plHybridArray<float, 3> shares;
  bool bHole = false;
  GetUnderBrush(layers, shares, bHole);

  if (bHole)
    return "a hole";

  plStringBuilder s;
  for (plUInt32 i = 0; i < layers.GetCount(); ++i)
  {
    // rounded to 5 %, so the line does not change at every step of the mouse
    const plUInt32 uiPercent = static_cast<plUInt32>(plMath::Round(shares[i] * 20.0f)) * 5;
    if (uiPercent == 0)
      continue;
    if (!s.IsEmpty())
      s.Append(" \xC2\xB7 ");
    s.AppendFormat("{} {} %", GetLayerInfo(layers[i]).m_sName, uiPercent);
  }
  return s;
}

//////////////////////////////////////////////////////////////////////////
// brush

plTerrainBrushOp::Enum plTerrainEditContext::GetEffectiveOp(plUInt8 uiModifiers) const
{
  const plTerrainBrushOp::Enum op = m_Settings.GetOp();

  if ((uiModifiers & plEditorInputEvent::Shift) && m_Settings.m_Tab == plTerrainEditTab::Sculpt)
    return plTerrainBrushOp::Smooth;

  if (uiModifiers & plEditorInputEvent::Control)
  {
    switch (op)
    {
      case plTerrainBrushOp::Raise:
        return plTerrainBrushOp::Lower;
      case plTerrainBrushOp::Lower:
        return plTerrainBrushOp::Raise;
      case plTerrainBrushOp::Paint:
        return plTerrainBrushOp::Erase;
      case plTerrainBrushOp::Erase:
        return plTerrainBrushOp::Paint;
      case plTerrainBrushOp::Hole:
        return plTerrainBrushOp::FillHole;
      case plTerrainBrushOp::FillHole:
        return plTerrainBrushOp::Hole;
      default:
        break;
    }
  }

  return op;
}

plTerrainBrushStamp plTerrainEditContext::MakeStamp(const plVec2& vCenter, plTerrainBrushOp::Enum op) const
{
  plTerrainBrushStamp stamp;
  stamp.m_Op = op;
  stamp.m_vCenter = vCenter;
  stamp.m_fRadius = m_Settings.m_fRadius;
  stamp.m_fSoftness = m_Settings.m_fFalloff;
  stamp.m_fStrength = m_Settings.m_fStrength;
  stamp.m_fAmount = m_Settings.m_fRadius * s_fAmountPerDab;
  stamp.m_fTargetHeight = m_fStrokeTarget;
  stamp.m_fNoiseScale = m_Settings.m_fNoiseScale;
  stamp.m_uiLayer = m_Settings.m_uiLayer;
  // the base layer is what Erase paints; a lock on it is left over from another terrain
  const plUInt8 uiBase = GetBaseLayer();
  stamp.m_uiLockedLayers = m_Settings.m_uiLockedLayers & (uiBase < 32 ? ~(1u << uiBase) : ~0u);

  // the brush's own settings: the pattern, erosion
  const plTerrainBrushPreset& brush = m_Settings.m_Brush;
  const plAngle direction = plAngle::MakeFromRadian(plMath::ATan2(m_vStrokeDirection.y, m_vStrokeDirection.x).GetRadian());
  if (op == plTerrainBrushOp::Pattern || ((op == plTerrainBrushOp::Paint || op == plTerrainBrushOp::Erase) && brush.m_bPaintThroughPattern))
  {
    stamp.m_pPattern = &GetBrushPattern();
    stamp.m_PatternMapping = brush.GetPatternMapping(direction);
  }
  if (op == plTerrainBrushOp::Pattern)
  {
    stamp.m_fAmount = brush.m_fPatternAmount;
    stamp.m_bInvert = m_bStrokeInvert;
  }
  if (op == plTerrainBrushOp::Erode)
  {
    const plTerrainBrushStamp erosion = brush.MakeStamp(vCenter, nullptr);
    stamp.m_Erosion = erosion.m_Erosion;
    stamp.m_Erosion.m_uiSeed = m_uiStrokeSeed * 7919u + m_uiStrokeDabs;
    stamp.m_uiDepositLayer = erosion.m_uiDepositLayer;
  }
  return stamp;
}

plTerrainEditContext::Hit plTerrainEditContext::Raycast(const plVec2& vView) const
{
  Hit hit;
  plEngineViewWidget* pView = GetOwnerView();
  if (pView == nullptr)
    return hit;

  plVec3 vStart, vDir;
  if (pView->GetPickingRay(static_cast<plUInt16>(plMath::Max(vView.x, 0.0f)), static_cast<plUInt16>(plMath::Max(vView.y, 0.0f)), vStart, vDir).Failed())
    return hit;

  // against the tiles in memory, so the cursor follows the ground mid-stroke
  hit.m_bValid = m_TileSet.Raycast(vStart, vDir, 100000.0f, hit.m_vPosition, hit.m_vNormal);
  return hit;
}

//////////////////////////////////////////////////////////////////////////
// strokes

void plTerrainEditContext::BeginStroke(const Hit& hit, plTerrainBrushOp::Enum op)
{
  m_bStroke = true;
  m_StrokeOp = op;
  m_bStrokeInvert = op == plTerrainBrushOp::Pattern && (m_uiModifiers & plEditorInputEvent::Control) != 0;
  ++m_uiStrokeSeed;
  m_StrokeTime = plTime::MakeZero();
  m_uiStrokeDabs = 0;

  // flatten to the picked height, or to where the stroke starts
  m_fStrokeTarget = m_bHasFlattenTarget ? m_fFlattenTarget : hit.m_vPosition.z;

  for (Target& target : m_Targets)
  {
    target.m_bTouched = false;
    target.m_StrokeRect = plTerrainDirtyRect();
    target.m_PreviewRect = plTerrainDirtyRect();
  }

  m_vLastDab = hit.m_vPosition.GetAsVec2();
  m_LastPreview = plTime::MakeZero();
  Dab(m_vLastDab);
  SendPreviews(true);
}

void plTerrainEditContext::ContinueStroke(const Hit& hit)
{
  if (!m_bStroke || !hit.m_bValid)
    return;

  // dabs along the way, so a fast stroke stays continuous; Stamp patterns go one copy apart
  float fSpacing = plMath::Max(m_Settings.m_fRadius * s_fDabSpacing, 0.05f);
  const bool bPaintPattern = (m_StrokeOp == plTerrainBrushOp::Paint || m_StrokeOp == plTerrainBrushOp::Erase) && m_Settings.m_Brush.m_bPaintThroughPattern;
  if ((m_StrokeOp == plTerrainBrushOp::Pattern || bPaintPattern) && !m_Settings.m_Brush.m_bPatternTile)
    fSpacing = plMath::Max(fSpacing, 2.0f * m_Settings.m_fRadius * m_Settings.m_Brush.m_fPatternScale);
  const plVec2 vTarget = hit.m_vPosition.GetAsVec2();
  const plVec2 vDelta = vTarget - m_vLastDab;
  const float fLength = vDelta.GetLength();
  if (fLength > 0.001f)
    m_vStrokeDirection = vDelta / fLength;

  const plUInt32 uiSteps = static_cast<plUInt32>(fLength / fSpacing);
  for (plUInt32 i = 1; i <= uiSteps; ++i)
    Dab(m_vLastDab + vDelta * (i * fSpacing / fLength));

  if (uiSteps > 0)
    m_vLastDab += vDelta * (uiSteps * fSpacing / fLength);

  // smoothing and flattening keep working on the spot under the cursor
  if ((m_StrokeOp == plTerrainBrushOp::Smooth || m_StrokeOp == plTerrainBrushOp::Flatten) && uiSteps == 0)
    Dab(vTarget);

  SendPreviews(false);
}

void plTerrainEditContext::Dab(const plVec2& vCenter)
{
  plStopwatch timer;

  // the first dab that reaches a tile keeps a copy for the undo step; layer brushes give it layers first
  plHybridArray<plUInt32, 16> reached;
  m_TileSet.FindTiles(vCenter, m_Settings.m_fRadius, reached);
  for (Target& target : m_Targets)
  {
    if (target.m_bTouched || target.m_uiSetIndex == plInvalidIndex || !target.m_sProblem.IsEmpty() || !reached.Contains(target.m_uiSetIndex))
      continue;

    target.m_bTouched = true;
    target.m_Before = target.m_pTile->m_Data;

    // Pattern rises toward the ground as the stroke found it
    m_TileSet.ModifyTile(target.m_uiSetIndex).m_pStrokeBase = &target.m_Before;

    if (PaintsLayers(m_StrokeOp, m_Settings) && !target.m_pTile->m_Data.HasLayers())
    {
      target.m_pTile->m_Data.EnsureLayers(target.m_pTile->m_uiBaseLayer);
      target.m_pTile->m_bPreviewed = false; // the engine needs the new layers of the whole tile
    }
  }

  plTerrainBrushStamp stamp = MakeStamp(vCenter, m_StrokeOp);

  // Erase and Fill bring back the tile's own base layer
  for (Target& target : m_Targets)
  {
    if (target.m_uiSetIndex == plInvalidIndex || !reached.Contains(target.m_uiSetIndex))
      continue;
    stamp.m_uiBaseLayer = target.m_pTile->m_uiBaseLayer;
    break;
  }

  if (m_TileSet.ApplyStamp(stamp, m_DabDirty))
  {
    for (Target& target : m_Targets)
    {
      if (target.m_uiSetIndex == plInvalidIndex)
        continue;

      const plTerrainDirtyRect& rect = m_DabDirty[target.m_uiSetIndex];
      if (rect.IsEmpty())
        continue;

      target.m_StrokeRect.Add(rect);
      target.m_PreviewRect.Add(rect);
      target.m_pTile->m_bDirty = true;
    }
  }

  m_StrokeTime += timer.GetRunningTotal();
  ++m_uiStrokeDabs;
}

void plTerrainEditContext::SendPreviews(bool bForce)
{
  const plTime now = plTime::Now();
  if (!bForce && (now - m_LastPreview).GetMilliseconds() < s_iPreviewIntervalMs)
    return;

  m_LastPreview = now;

  for (Target& target : m_Targets)
  {
    if (target.m_pTile == nullptr || (target.m_PreviewRect.IsEmpty() && target.m_pTile->m_bPreviewed))
      continue;

    plTerrainTileStore::GetSingleton()->SendPreview(*target.m_pTile, target.m_PreviewRect);
    target.m_PreviewRect = plTerrainDirtyRect();
  }
}

void plTerrainEditContext::EndStroke(bool bCancel)
{
  if (!m_bStroke)
    return;

  m_bStroke = false;
  m_LastStrokeTime = m_StrokeTime;

  for (plUInt32 i = 0; i < m_TileSet.GetCount(); ++i)
    m_TileSet.ModifyTile(i).m_pStrokeBase = nullptr;
  m_uiLastStrokeDabs = m_uiStrokeDabs;

  if (bCancel)
  {
    // the tiles and the engine go back to how they were before the stroke
    for (Target& target : m_Targets)
    {
      if (!target.m_bTouched)
        continue;

      target.m_pTile->m_Data = target.m_Before;
      target.m_pTile->m_bPreviewed = false;
      target.m_PreviewRect = plTerrainDirtyRect();
      target.m_bTouched = false;
      plTerrainTileStore::GetSingleton()->SendPreview(*target.m_pTile, plTerrainDirtyRect());
    }

    UpdateInfoText();
    Broadcast();
    return;
  }

  SendPreviews(true);

  plScene2Document* pScene2 = GetScene2(m_pDocument);
  plPartitionEditing* pPartition = (pScene2 != nullptr && pScene2->IsPartitionMode()) ? pScene2->GetPartitionEditing() : nullptr;

  plObjectAccessorBase* pAccessor = m_pDocument->GetObjectAccessor();

  m_bOwnEdit = true;
  pAccessor->StartTransaction(GetUndoText(m_StrokeOp));

  bool bAny = false;
  for (Target& target : m_Targets)
  {
    if (!target.m_bTouched)
      continue;

    target.m_bTouched = false;
    if (target.m_StrokeRect.IsEmpty())
      continue;

    bAny |= CommitTarget(target, pAccessor, pPartition);
  }

  if (bAny)
    pAccessor->FinishTransaction();
  else
    pAccessor->CancelTransaction();
  m_bOwnEdit = false;

  if (IsLayerOp(m_StrokeOp))
    UpdateCoverage();

  UpdateInfoText();
  Broadcast();
}

bool plTerrainEditContext::CommitTarget(Target& ref_target, plObjectAccessorBase* pAccessor, plPartitionEditing* pPartition)
{
  plTerrainTileStore::Tile& tile = *ref_target.m_pTile;

  // a tile that reads other files moves to its own ones, in this undo step
  if (const plDocumentObject* pComponent = (pPartition != nullptr ? pPartition->FindObject(ref_target.m_Component) : m_pDocument->GetObjectManager()->GetObject(ref_target.m_Component)))
  {
    const plStatus adopted = plTerrainTileStore::GetSingleton()->Adopt(tile, pAccessor, pComponent);
    if (adopted.Failed())
      plLog::Error("Terrain tile '{}' keeps its files: {}", ref_target.m_sName, adopted.m_sMessage);
  }

  plTerrainTileEditCommand cmd;
  cmd.m_Component = ref_target.m_Component;
  {
    plTerrainTileRegion before;
    before.Capture(ref_target.m_Before, ref_target.m_StrokeRect, tile.m_uiBaseLayer);
    plMemoryStreamContainerWrapperStorage<plDataBuffer> storage(&cmd.m_Before);
    plMemoryStreamWriter writer(&storage);
    before.Write(writer);
  }
  {
    plTerrainTileRegion after;
    after.Capture(tile.m_Data, ref_target.m_StrokeRect, tile.m_uiBaseLayer);
    plMemoryStreamContainerWrapperStorage<plDataBuffer> storage(&cmd.m_After);
    plMemoryStreamWriter writer(&storage);
    after.Write(writer);
  }
  ref_target.m_Before = plTerrainTileData();

  // in a partitioned scene each tile's part goes to its cell's history; the parts are one linked undo step
  const plStatus added = (pPartition != nullptr && ref_target.m_Cell.IsValid()) ? pPartition->AddCommandToCell(ref_target.m_Cell, cmd) : m_pDocument->GetCommandHistory()->AddCommand(cmd);
  if (added.Failed())
  {
    plLog::Error("Terrain edit of '{}' could not be stored: {}", ref_target.m_sName, added.m_sMessage);
    return false;
  }

  return true;
}

//////////////////////////////////////////////////////////////////////////
// tiles and material

const plTerrainEditContext::Target* plTerrainEditContext::GetReferenceTarget() const
{
  for (const Target& target : m_Targets)
  {
    if (target.m_sProblem.IsEmpty() && target.m_uiSetIndex != plInvalidIndex)
      return &target;
  }
  return nullptr;
}

bool plTerrainEditContext::IsSlotFree(plInt32 iX, plInt32 iY) const
{
  const Target* pReference = GetReferenceTarget();
  if (pReference == nullptr)
    return false;

  const float fSize = m_TileSet.GetTileArea(pReference->m_uiSetIndex).width;
  const plVec2 vCenter((iX + 0.5f) * fSize, (iY + 0.5f) * fSize);

  // free: no tile covers its centre; beside the terrain: a tile covers the centre of a neighbouring slot
  bool bBeside = false;
  for (plUInt32 i = 0; i < m_TileSet.GetCount(); ++i)
  {
    const plRectFloat area = m_TileSet.GetTileArea(i);
    if (area.Contains(vCenter))
      return false;

    for (plInt32 dy = -1; dy <= 1; ++dy)
      for (plInt32 dx = -1; dx <= 1; ++dx)
        bBeside |= (dx != 0 || dy != 0) && area.Contains(vCenter + plVec2(static_cast<float>(dx), static_cast<float>(dy)) * fSize);
  }

  return bBeside;
}

bool plTerrainEditContext::FindTileSlot(const plVec2& vView, plInt32& out_iX, plInt32& out_iY) const
{
  const Target* pReference = GetReferenceTarget();
  plEngineViewWidget* pView = GetOwnerView();
  if (pReference == nullptr || pView == nullptr)
    return false;

  plVec3 vStart, vDir;
  if (pView->GetPickingRay(static_cast<plUInt16>(plMath::Max(vView.x, 0.0f)), static_cast<plUInt16>(plMath::Max(vView.y, 0.0f)), vStart, vDir).Failed())
    return false;

  // the slots lie on the plane of the reference tile
  const float fPlane = m_TileSet.GetTile(pReference->m_uiSetIndex).m_vOrigin.z;
  if (plMath::Abs(vDir.z) < 1e-5f)
    return false;
  const float t = (fPlane - vStart.z) / vDir.z;
  if (t <= 0.0f)
    return false;

  const plVec3 vPoint = vStart + vDir * t;
  const float fSize = m_TileSet.GetTileArea(pReference->m_uiSetIndex).width;
  out_iX = static_cast<plInt32>(plMath::Floor(vPoint.x / fSize));
  out_iY = static_cast<plInt32>(plMath::Floor(vPoint.y / fSize));
  return IsSlotFree(out_iX, out_iY);
}

plStatus plTerrainEditContext::AddTile(plInt32 iX, plInt32 iY)
{
  if (!IsEditing() || m_bStroke)
    return plStatus("The Terrain mode is not active, or a stroke is running.");

  if (m_bDirty)
    Refresh();

  const Target* pReference = GetReferenceTarget();
  if (pReference == nullptr)
    return plStatus("There is no editable tile to make the new one like.");
  if (!IsSlotFree(iX, iY))
    return plStatus(plFmt("The slot {}, {} is taken or not beside the terrain.", iX, iY));

  plScene2Document* pScene2 = GetScene2(m_pDocument);
  plPartitionEditing* pPartition = (pScene2 != nullptr && pScene2->IsPartitionMode()) ? pScene2->GetPartitionEditing() : nullptr;
  const plDocumentObject* pRefComponent = pPartition != nullptr ? pPartition->FindObject(pReference->m_Component) : m_pDocument->GetObjectManager()->GetObject(pReference->m_Component);
  if (pRefComponent == nullptr)
    return plStatus("The neighbouring tile is not loaded.");

  const plIReflectedTypeAccessor& acc = pRefComponent->GetTypeAccessor();
  const plTerrainTileSet::Tile& refTile = m_TileSet.GetTile(pReference->m_uiSetIndex);
  const float fSize = m_TileSet.GetTileArea(pReference->m_uiSetIndex).width;

  plTerrainDialogs::TileDesc desc;
  desc.m_iX = iX;
  desc.m_iY = iY;
  desc.m_vPosition = plVec3(iX * fSize, iY * fSize, refTile.m_vOrigin.z);
  desc.m_uiCells = acc.GetValue("Resolution").ConvertTo<plUInt32>();
  desc.m_fSize = acc.GetValue("Size").ConvertTo<float>();
  desc.m_fHeightScale = plMath::Max(acc.GetValue("HeightScale").ConvertTo<float>(), 1.0f);
  desc.m_sMaterial = acc.GetValue("Material").ConvertTo<plString>();
  desc.m_uiBaseLayer = acc.GetValue("BaseMaterialIndex").ConvertTo<plUInt8>();
  desc.m_bEnableCollider = acc.GetValue("EnableCollider").ConvertTo<bool>();

  // the heights continue the terrain: each vertex takes the height of the nearest point on the tiles there
  plTerrainTileData heights;
  heights.Reset(desc.m_uiCells);
  const float fSpacing = fSize / static_cast<float>(desc.m_uiCells);
  for (plUInt32 y = 0; y <= desc.m_uiCells; ++y)
  {
    for (plUInt32 x = 0; x <= desc.m_uiCells; ++x)
    {
      const plVec2 v(desc.m_vPosition.x + x * fSpacing, desc.m_vPosition.y + y * fSpacing);
      float fBest = plMath::MaxValue<float>();
      float fHeight = desc.m_vPosition.z;
      for (plUInt32 i = 0; i < m_TileSet.GetCount(); ++i)
      {
        const plRectFloat area = m_TileSet.GetTileArea(i);
        const plVec2 vOn(plMath::Clamp(v.x, area.x, area.Right()), plMath::Clamp(v.y, area.y, area.Bottom()));
        const float fDistance = (vOn - v).GetLengthSquared();
        float fSampled = 0.0f;
        if (fDistance < fBest && m_TileSet.SampleHeight(vOn, fSampled))
        {
          fBest = fDistance;
          fHeight = fSampled;
        }
      }
      heights.SetHeight(x, y, fHeight - desc.m_vPosition.z);
    }
  }

  plObjectAccessorBase* pAccessor = m_pDocument->GetObjectAccessor();
  m_bOwnEdit = true;
  pAccessor->StartTransaction("Add Terrain Tile");

  const plStatus created = plTerrainDialogs::CreateTiles(m_pDocument, plArrayPtr<const plTerrainDialogs::TileDesc>(&desc, 1));
  if (created.Failed())
  {
    pAccessor->CancelTransaction();
    m_bOwnEdit = false;
    return created;
  }

  // the new tile joins the targets (whatever is selected), then takes the heights as an edit in the same undo step
  m_bTargetAll = true;
  Refresh();
  m_bTargetAll = false;
  m_bDirty = true; // the next update goes back to the selection

  Target* pNew = nullptr;
  for (Target& target : m_Targets)
  {
    if (target.m_pTile != nullptr && target.m_sProblem.IsEmpty() && target.m_pTile->m_Data.GetCellsPerSide() == desc.m_uiCells)
    {
      const plVec3 vOrigin = m_TileSet.GetTile(target.m_uiSetIndex).m_vOrigin;
      if (plMath::IsEqual(vOrigin.x, desc.m_vPosition.x, 0.01f) && plMath::IsEqual(vOrigin.y, desc.m_vPosition.y, 0.01f))
        pNew = &target;
    }
  }

  if (pNew != nullptr)
  {
    pNew->m_Before = pNew->m_pTile->m_Data;
    for (plUInt32 y = 0; y <= desc.m_uiCells; ++y)
      for (plUInt32 x = 0; x <= desc.m_uiCells; ++x)
        pNew->m_pTile->m_Data.SetHeight(x, y, heights.GetHeight(x, y));

    pNew->m_StrokeRect = plTerrainDirtyRect();
    pNew->m_StrokeRect.Add(0, 0);
    pNew->m_StrokeRect.Add(desc.m_uiCells, desc.m_uiCells);
    pNew->m_pTile->m_bDirty = true;
    pNew->m_pTile->m_bPreviewed = false;
    CommitTarget(*pNew, pAccessor, pPartition);
    pNew->m_StrokeRect = plTerrainDirtyRect();
  }

  pAccessor->FinishTransaction();
  m_bOwnEdit = false;

  if (pNew != nullptr)
    plTerrainTileStore::GetSingleton()->SendPreview(*pNew->m_pTile, plTerrainDirtyRect());

  UpdateInfoText();
  Broadcast();
  return plStatus(PL_SUCCESS);
}

plStatus plTerrainEditContext::PaintStroke(plArrayPtr<const plVec2> points)
{
  if (!IsEditing() || points.IsEmpty() || m_bStroke)
    return plStatus("The Terrain mode is not active, or a stroke is running.");

  if (m_bDirty)
    Refresh();

  Hit hit;
  hit.m_bValid = m_TileSet.SampleHeight(points[0], hit.m_vPosition.z);
  if (!hit.m_bValid)
    return plStatus("No heightfield is under the first point of the stroke.");

  hit.m_vPosition.x = points[0].x;
  hit.m_vPosition.y = points[0].y;
  BeginStroke(hit, m_Settings.GetOp());

  for (plUInt32 i = 1; i < points.GetCount(); ++i)
  {
    hit.m_vPosition.x = points[i].x;
    hit.m_vPosition.y = points[i].y;
    ContinueStroke(hit);
  }

  EndStroke(false);
  return plStatus(PL_SUCCESS);
}

//////////////////////////////////////////////////////////////////////////
// input

plEditorInput plTerrainEditContext::DoMousePressEvent(const plEditorInputEvent& e)
{
  if (!IsEditing() || e.m_uiButton != plEditorInputEvent::LeftButton || e.HasModifier(plEditorInputEvent::Alt))
    return plEditorInput::MayBeHandledByOthers;

  // a click in the view beside the ring's layers closes it, keeping the layer
  if (m_bRingOpen)
  {
    CloseRing(false, false);
    return plEditorInput::WasExclusivelyHandled;
  }

  if (m_bDirty)
    Refresh();

  m_vMouse = e.m_vPosition;
  m_uiModifiers = e.m_uiModifiers;

  // the Tiles tab adds a tile in the free slot under the cursor
  if (m_Settings.m_Tab == plTerrainEditTab::Tiles)
  {
    plInt32 iX = 0, iY = 0;
    if (!FindTileSlot(m_vMouse, iX, iY))
      return plEditorInput::MayBeHandledByOthers;

    const plStatus added = AddTile(iX, iY);
    if (added.Failed())
      plLog::Warning("Terrain: no tile added at {}, {}: {}", iX, iY, added.m_sMessage);

    m_bSlotValid = FindTileSlot(m_vMouse, m_iSlotX, m_iSlotY);
    UpdateBrushVisuals();
    return plEditorInput::WasExclusivelyHandled;
  }

  const Hit hit = Raycast(m_vMouse);

  // a click beside the terrain selects as usual
  if (!hit.m_bValid)
    return plEditorInput::MayBeHandledByOthers;

  // Ctrl+click with Flatten picks the height to flatten to
  if (m_Settings.m_Tab == plTerrainEditTab::Sculpt && m_Settings.m_SculptOp == plTerrainBrushOp::Flatten && e.HasModifier(plEditorInputEvent::Control))
  {
    SetFlattenTarget(hit.m_vPosition.z);
    return plEditorInput::WasExclusivelyHandled;
  }

  m_Hover = hit;
  BeginStroke(hit, GetEffectiveOp(e.m_uiModifiers));
  UpdateBrushVisuals();

  MakeActiveInputContext();
  return plEditorInput::WasExclusivelyHandled;
}

plEditorInput plTerrainEditContext::DoMouseReleaseEvent(const plEditorInputEvent& e)
{
  if (!m_bStroke || e.m_uiButton != plEditorInputEvent::LeftButton)
    return IsActiveInputContext() ? plEditorInput::WasExclusivelyHandled : plEditorInput::MayBeHandledByOthers;

  EndStroke(false);
  SetActiveInputContext(nullptr);
  return plEditorInput::WasExclusivelyHandled;
}

plEditorInput plTerrainEditContext::DoMouseMoveEvent(const plEditorInputEvent& e)
{
  if (!IsEditing())
    return plEditorInput::MayBeHandledByOthers;

  // the brush stays where the ring opened, so the ring's centre shows its size there
  if (m_bRingOpen)
    return plEditorInput::MayBeHandledByOthers;

  if (m_bDirty && !m_bStroke)
    Refresh();

  m_vMouse = e.m_vPosition;
  m_uiModifiers = e.m_uiModifiers;

  if (m_Settings.m_Tab == plTerrainEditTab::Tiles && !m_bStroke)
  {
    m_Hover = Hit();
    m_bSlotValid = FindTileSlot(m_vMouse, m_iSlotX, m_iSlotY);
    UpdateBrushVisuals();
    return plEditorInput::MayBeHandledByOthers;
  }

  m_bSlotValid = false;
  m_pHoverView = GetOwnerView();
  m_Hover = Raycast(m_vMouse);

  if (m_bStroke)
    ContinueStroke(m_Hover);

  // the Paint tab names the layers under the brush, on a card that follows the cursor
  if (m_Settings.m_Tab == plTerrainEditTab::Paint)
  {
    const plString sUnderBrush = ComputeUnderBrush();
    if (sUnderBrush != m_sUnderBrush)
    {
      m_sUnderBrush = sUnderBrush;
      UpdateInfoText();
      Broadcast();
    }
    else
    {
      Broadcast(true);
    }
  }

  UpdateBrushVisuals();
  return m_bStroke ? plEditorInput::WasExclusivelyHandled : plEditorInput::MayBeHandledByOthers;
}

plEditorInput plTerrainEditContext::DoWheelEvent(const plEditorInputEvent& e)
{
  if (!IsEditing() || e.m_fWheel == 0.0f)
    return plEditorInput::MayBeHandledByOthers;

  const float fSteps = e.m_fWheel > 0.0f ? 1.0f : -1.0f;

  if (e.HasModifier(plEditorInputEvent::Control))
  {
    SetRadius(m_Settings.m_fRadius * plMath::Pow(1.1f, fSteps));
    return plEditorInput::WasExclusivelyHandled;
  }

  if (e.HasModifier(plEditorInputEvent::Shift))
  {
    SetStrength(m_Settings.m_fStrength + 0.05f * fSteps);
    return plEditorInput::WasExclusivelyHandled;
  }

  return plEditorInput::MayBeHandledByOthers;
}

plEditorInput plTerrainEditContext::DoKeyPressEvent(const plEditorInputEvent& e)
{
  if (!IsEditing())
    return plEditorInput::MayBeHandledByOthers;

  if (e.m_Key == plEditorPlatformKey::Escape)
  {
    if (m_bRingOpen)
      CloseRing(false, true);
    else if (m_bStroke)
      EndStroke(true);
    else
      m_ExitRequested.Broadcast(*this);

    return plEditorInput::WasExclusivelyHandled;
  }

  // holding Space in the Paint tab shows the quick-pick ring
  if (e.m_Key == plEditorPlatformKey::Space && (m_Settings.m_Tab == plTerrainEditTab::Paint || m_Settings.m_Tab == plTerrainEditTab::Sculpt) && !e.HasModifier(plEditorInputEvent::Control) && !e.HasModifier(plEditorInputEvent::Alt))
  {
    if (m_bRingOpen || e.m_bAutoRepeat)
      return m_bRingOpen ? plEditorInput::WasExclusivelyHandled : plEditorInput::MayBeHandledByOthers;

    return OpenRing() ? plEditorInput::WasExclusivelyHandled : plEditorInput::MayBeHandledByOthers;
  }

  // the brush follows the modifiers while it hovers
  if (e.m_Key == plEditorPlatformKey::Shift || e.m_Key == plEditorPlatformKey::Control)
  {
    m_uiModifiers = e.m_uiModifiers | (e.m_Key == plEditorPlatformKey::Shift ? plEditorInputEvent::Shift : plEditorInputEvent::Control);
    UpdateBrushVisuals();
    return plEditorInput::MayBeHandledByOthers;
  }

  if (m_bStroke)
    return plEditorInput::WasExclusivelyHandled;

  // Ctrl+[ and Ctrl+] change the softness
  if (e.HasModifier(plEditorInputEvent::Control) && !e.HasModifier(plEditorInputEvent::Alt) && (e.GetLetter() == '[' || e.GetLetter() == ']'))
  {
    SetFalloff(m_Settings.m_fFalloff + (e.GetLetter() == ']' ? 0.1f : -0.1f));
    return plEditorInput::WasExclusivelyHandled;
  }

  if (e.HasModifier(plEditorInputEvent::Control) || e.HasModifier(plEditorInputEvent::Alt))
    return plEditorInput::MayBeHandledByOthers;

  const bool bShift = e.HasModifier(plEditorInputEvent::Shift);
  const plUInt32 uiLetter = e.GetLetter();

  switch (uiLetter)
  {
    case '[':
      if (bShift)
        SetStrength(m_Settings.m_fStrength - 0.1f);
      else
        SetRadius(m_Settings.m_fRadius / 1.25f);
      return plEditorInput::WasExclusivelyHandled;

    case ']':
      if (bShift)
        SetStrength(m_Settings.m_fStrength + 0.1f);
      else
        SetRadius(m_Settings.m_fRadius * 1.25f);
      return plEditorInput::WasExclusivelyHandled;

    case 'Q':
      SetTab(plTerrainEditTab::Sculpt);
      return plEditorInput::WasExclusivelyHandled;

    case 'W':
      SetTab(plTerrainEditTab::Paint);
      return plEditorInput::WasExclusivelyHandled;

    case 'E':
      SetTab(plTerrainEditTab::Holes);
      return plEditorInput::WasExclusivelyHandled;

    case 'R':
      SetTab(plTerrainEditTab::Tiles);
      return plEditorInput::WasExclusivelyHandled;

    default:
      break;
  }

  // the Paint tab: 1 to 8 pick the layer panel's rows, and Paint with it
  if (m_Settings.m_Tab == plTerrainEditTab::Paint && uiLetter >= '1' && uiLetter <= '8')
  {
    plHybridArray<plUInt8, 32> layers;
    GetPanelLayers(layers);
    const plUInt32 uiRow = uiLetter - '1';
    if (uiRow >= layers.GetCount())
      return plEditorInput::MayBeHandledByOthers;

    m_Settings.m_uiLayer = layers[uiRow];
    SetOp(plTerrainBrushOp::Paint);
    return plEditorInput::WasExclusivelyHandled;
  }

  // the Sculpt tab: 1 to 8 pick the Brushes panel's rows
  if (m_Settings.m_Tab == plTerrainEditTab::Sculpt && uiLetter >= '1' && uiLetter <= '8')
  {
    plHybridArray<BrushRow, 16> rows;
    GetBrushRows(rows);
    const plUInt32 uiRow = uiLetter - '1';
    if (uiRow >= rows.GetCount())
      return plEditorInput::MayBeHandledByOthers;

    const plStatus used = UseBrush(rows[uiRow]);
    if (used.Failed())
      plLog::Warning("Terrain: {}", used.m_sMessage);
    return plEditorInput::WasExclusivelyHandled;
  }

  // 1 to 5: the brushes of the tab
  if (uiLetter >= '1' && uiLetter <= '5')
  {
    const plUInt32 uiIndex = uiLetter - '1';
    static const plTerrainBrushOp::Enum s_Sculpt[] = {plTerrainBrushOp::Raise, plTerrainBrushOp::Lower, plTerrainBrushOp::Smooth, plTerrainBrushOp::Flatten, plTerrainBrushOp::Noise};
    static const plTerrainBrushOp::Enum s_Holes[] = {plTerrainBrushOp::Hole, plTerrainBrushOp::FillHole};

    if (m_Settings.m_Tab == plTerrainEditTab::Sculpt)
      SetOp(s_Sculpt[uiIndex]);
    else if (m_Settings.m_Tab == plTerrainEditTab::Holes && uiIndex < 2)
      SetOp(s_Holes[uiIndex]);
    else
      return plEditorInput::MayBeHandledByOthers;

    return plEditorInput::WasExclusivelyHandled;
  }

  return plEditorInput::MayBeHandledByOthers;
}

plEditorInput plTerrainEditContext::DoKeyReleaseEvent(const plEditorInputEvent& e)
{
  if (e.m_Key == plEditorPlatformKey::Space && m_bRingOpen)
  {
    CloseRing(true, false);
    return plEditorInput::WasExclusivelyHandled;
  }

  return plEditorInput::MayBeHandledByOthers;
}

void plTerrainEditContext::DoFocusLost(bool bCancel)
{
  if (m_bStroke)
    EndStroke(bCancel);

  // the Space release goes elsewhere now
  CloseRing(false, false);
}

//////////////////////////////////////////////////////////////////////////
// visuals

void plTerrainEditContext::OnSetOwner(plEngineDocumentWindow* pOwnerWindow, plEngineViewWidget* pOwnerView)
{
  PL_IGNORE_UNUSED(pOwnerView);

  auto* pDocument = pOwnerWindow->GetDocument();
  pDocument->AddSyncObject(&m_hBrush);
  pDocument->AddSyncObject(&m_hBrushInner);
  pDocument->AddSyncObject(&m_hBrushOff);
  pDocument->AddSyncObject(&m_hSlot);
}

void plTerrainEditContext::OnVisibleChanged(bool bVisible)
{
  PL_IGNORE_UNUSED(bVisible);
  UpdateBrushVisuals();
}

void plTerrainEditContext::OnTransformationChanged(const plTransform& transform)
{
  // the brush is placed in world space
  PL_IGNORE_UNUSED(transform);
}

void plTerrainEditContext::UpdateBrushVisuals()
{
  plHybridArray<plVec3, s_uiCircleSamples * 2 + 2> outer;
  plHybridArray<plVec3, s_uiCircleSamples * 2> inner;
  plHybridArray<plVec3, s_uiCircleSamples * 2> off;

  const bool bWasOff = m_bBrushOffTerrain;
  m_bBrushOffTerrain = false;

  const bool bShow = IsVisible() && IsEditing() && m_Hover.m_bValid && GetOwnerWindow() != nullptr;
  if (bShow)
  {
    const plVec2 vCenter = m_Hover.m_vPosition.GetAsVec2();
    const float fLift = m_Settings.m_fRadius * 0.01f + 0.05f;

    // the ring lies on the ground; where there is no ground under it, it is drawn red at the cursor's height
    auto circle = [&](float fRadius, plDynamicArray<plVec3>& out_lines, plDynamicArray<plVec3>* pOffLines)
    {
      plVec3 vPrev;
      bool bPrevOn = false;
      for (plUInt32 k = 0; k <= s_uiCircleSamples; ++k)
      {
        const plAngle a = plAngle::MakeFromRadian(plMath::Pi<float>() * 2.0f * k / s_uiCircleSamples);
        const plVec2 v = vCenter + plVec2(plMath::Cos(a), plMath::Sin(a)) * fRadius;
        float fHeight = m_Hover.m_vPosition.z;
        const bool bOn = m_TileSet.SampleHeight(v, fHeight);
        const plVec3 p(v.x, v.y, fHeight + fLift);

        if (k > 0)
        {
          plDynamicArray<plVec3>& lines = (bOn && bPrevOn) || pOffLines == nullptr ? out_lines : *pOffLines;
          lines.PushBack(vPrev);
          lines.PushBack(p);
          if (!(bOn && bPrevOn) && pOffLines != nullptr)
            m_bBrushOffTerrain = true;
        }

        vPrev = p;
        bPrevOn = bOn;
      }
    };

    circle(m_Settings.m_fRadius, outer, &off);
    outer.PushBack(m_Hover.m_vPosition + plVec3(0, 0, fLift));
    outer.PushBack(m_Hover.m_vPosition + m_Hover.m_vNormal * (m_Settings.m_fRadius * 0.5f));

    const float fInner = m_Settings.m_fRadius * (1.0f - m_Settings.m_fFalloff);
    if (fInner > m_Settings.m_fRadius * 0.02f && fInner < m_Settings.m_fRadius * 0.98f)
      circle(fInner, inner, nullptr);
  }

  // the brush shows what a click does
  const plTerrainBrushOp::Enum op = m_bStroke ? m_StrokeOp : GetEffectiveOp(m_uiModifiers);
  plColor color = plColor::White;
  switch (op)
  {
    case plTerrainBrushOp::Raise:
    case plTerrainBrushOp::Paint:
      color = plColorScheme::LightUI(plColorScheme::Green);
      break;
    case plTerrainBrushOp::Lower:
    case plTerrainBrushOp::Erase:
      color = plColorScheme::LightUI(plColorScheme::Orange);
      break;
    case plTerrainBrushOp::Smooth:
      color = plColorScheme::LightUI(plColorScheme::Cyan);
      break;
    case plTerrainBrushOp::Flatten:
      color = plColorScheme::LightUI(plColorScheme::Yellow);
      break;
    case plTerrainBrushOp::Hole:
    case plTerrainBrushOp::FillHole:
      color = plColorScheme::LightUI(plColorScheme::Violet);
      break;
    default:
      break;
  }

  // Paint and Erase draw the brush in the colour of the layer a stroke would paint, lifted so it reads on the ground
  if (op == plTerrainBrushOp::Paint || op == plTerrainBrushOp::Erase)
  {
    const plColorGammaUB swatch = GetLayerInfo(op == plTerrainBrushOp::Erase ? GetBaseLayer() : m_Settings.m_uiLayer).m_Swatch;
    color = plColorGammaUB(static_cast<plUInt8>(plMath::Min(255, swatch.r + 60)), static_cast<plUInt8>(plMath::Min(255, swatch.g + 60)), static_cast<plUInt8>(plMath::Min(255, swatch.b + 60)));
  }

  m_hBrush.SetColor(color);
  m_hBrushInner.SetColor(color * 0.6f);

  m_hBrush.SetLines(outer);
  m_hBrush.SetTransformation(plTransform::MakeIdentity());
  m_hBrush.SetVisible(!outer.IsEmpty());

  m_hBrushInner.SetLines(inner);
  m_hBrushInner.SetTransformation(plTransform::MakeIdentity());
  m_hBrushInner.SetVisible(!inner.IsEmpty());

  m_hBrushOff.SetLines(off);
  m_hBrushOff.SetTransformation(plTransform::MakeIdentity());
  m_hBrushOff.SetVisible(!off.IsEmpty());

  // the Tiles tab: the outline of the tile a click adds, with a plus in its middle
  plHybridArray<plVec3, 16> slot;
  const Target* pReference = GetReferenceTarget();
  if (IsVisible() && IsEditing() && m_Settings.m_Tab == plTerrainEditTab::Tiles && m_bSlotValid && pReference != nullptr)
  {
    const float fSize = m_TileSet.GetTileArea(pReference->m_uiSetIndex).width;
    const float z = m_TileSet.GetTile(pReference->m_uiSetIndex).m_vOrigin.z + 0.1f;
    const plVec3 c[4] = {
      plVec3(m_iSlotX * fSize, m_iSlotY * fSize, z),
      plVec3((m_iSlotX + 1) * fSize, m_iSlotY * fSize, z),
      plVec3((m_iSlotX + 1) * fSize, (m_iSlotY + 1) * fSize, z),
      plVec3(m_iSlotX * fSize, (m_iSlotY + 1) * fSize, z),
    };
    for (plUInt32 i = 0; i < 4; ++i)
    {
      slot.PushBack(c[i]);
      slot.PushBack(c[(i + 1) % 4]);
    }

    const plVec3 vMid = (c[0] + c[2]) * 0.5f;
    const float fArm = fSize * 0.1f;
    slot.PushBack(vMid - plVec3(fArm, 0, 0));
    slot.PushBack(vMid + plVec3(fArm, 0, 0));
    slot.PushBack(vMid - plVec3(0, fArm, 0));
    slot.PushBack(vMid + plVec3(0, fArm, 0));
  }

  m_hSlot.SetLines(slot);
  m_hSlot.SetTransformation(plTransform::MakeIdentity());
  m_hSlot.SetVisible(!slot.IsEmpty());

  if (bWasOff != m_bBrushOffTerrain)
  {
    UpdateInfoText();
    Broadcast();
  }
}

void plTerrainEditContext::UpdateInfoText()
{
  if (!IsEditing())
  {
    m_sInfo.Clear();
    return;
  }

  plStringBuilder sInfo;

  const Target* pProblem = nullptr;
  for (const Target& target : m_Targets)
  {
    if (!target.m_sProblem.IsEmpty())
    {
      pProblem = &target;
      break;
    }
  }

  const plUInt32 uiEditable = GetEditableCount();
  if (m_Targets.IsEmpty())
  {
    sInfo = "No heightfields: add a Terrain Heightfield, or select one";
  }
  else
  {
    sInfo.SetFormat("{} {}", uiEditable, uiEditable == 1 ? "tile" : "tiles");

    const plUInt32 uiUnsaved = plTerrainTileStore::GetSingleton()->GetUnsavedCount(m_pDocument);
    if (uiUnsaved > 0)
      sInfo.AppendFormat(" ({} unsaved)", uiUnsaved);

    const plTerrainBrushOp::Enum op = m_Settings.GetOp();
    if (m_Settings.m_Tab == plTerrainEditTab::Tiles)
    {
      sInfo.Append(" \xC2\xB7 click a free square beside the terrain to add a tile like its neighbour");
    }
    else if (m_Settings.m_Tab == plTerrainEditTab::Sculpt)
    {
      sInfo.AppendFormat(" \xC2\xB7 drag to {}", GetOpVerb(op));

      if (op == plTerrainBrushOp::Flatten)
      {
        if (m_bHasFlattenTarget)
          sInfo.AppendFormat(" to {} m \xC2\xB7 Ctrl+click picks another height", plArgF(m_fFlattenTarget, 2));
        else
          sInfo.Append(" to where the stroke starts \xC2\xB7 Ctrl+click picks a height");
      }
      else if (op == plTerrainBrushOp::Raise || op == plTerrainBrushOp::Lower)
        sInfo.Append(" \xC2\xB7 Ctrl inverts \xC2\xB7 Shift smooths");
    }
    else if (m_Settings.m_Tab == plTerrainEditTab::Paint)
    {
      // the layer panel shows the layers and their coverage, and the card at the cursor what is under the brush
    }
    else
    {
      sInfo.AppendFormat(" \xC2\xB7 drag to {} \xC2\xB7 Ctrl fills", GetOpVerb(op));
    }

    if (m_bBrushOffTerrain)
      sInfo.Append(" \xC2\xB7 red: no loaded terrain under that part of the brush, it is skipped");

    if (m_uiLastStrokeDabs > 0)
      sInfo.AppendFormat(" \xC2\xB7 last stroke {} dabs, {} ms per dab", m_uiLastStrokeDabs, plArgF(m_LastStrokeTime.GetMilliseconds() / m_uiLastStrokeDabs, 2));

    if (pProblem != nullptr)
      sInfo.AppendFormat(" \xC2\xB7 '{}' is not edited: {}", pProblem->m_sName.IsEmpty() ? plString("heightfield") : pProblem->m_sName, pProblem->m_sProblem);
  }

  m_sInfo = sInfo;
}

//////////////////////////////////////////////////////////////////////////
// document events

void plTerrainEditContext::Subscribe()
{
  Unsubscribe();

  m_pObjectManager = m_pDocument->GetObjectManager();
  m_pSelectionManager = m_pDocument->GetSelectionManager();

  m_StructureSubscription = m_pObjectManager->m_StructureEvents.AddEventHandler(plMakeDelegate(&plTerrainEditContext::StructureEventHandler, this));
  m_PropertySubscription = m_pObjectManager->m_PropertyEvents.AddEventHandler(plMakeDelegate(&plTerrainEditContext::PropertyEventHandler, this));
  m_SelectionSubscription = m_pSelectionManager->m_Events.AddEventHandler(plMakeDelegate(&plTerrainEditContext::SelectionEventHandler, this));
}

void plTerrainEditContext::Unsubscribe()
{
  if (m_pObjectManager != nullptr)
  {
    m_pObjectManager->m_StructureEvents.RemoveEventHandler(m_StructureSubscription);
    m_pObjectManager->m_PropertyEvents.RemoveEventHandler(m_PropertySubscription);
  }

  if (m_pSelectionManager != nullptr)
    m_pSelectionManager->m_Events.RemoveEventHandler(m_SelectionSubscription);

  m_pObjectManager = nullptr;
  m_pSelectionManager = nullptr;
  m_StructureSubscription = 0;
  m_PropertySubscription = 0;
  m_SelectionSubscription = 0;
}

void plTerrainEditContext::StructureEventHandler(const plDocumentObjectStructureEvent& e)
{
  PL_IGNORE_UNUSED(e);
  if (!m_bOwnEdit)
    m_bDirty = true;
}

void plTerrainEditContext::PropertyEventHandler(const plDocumentObjectPropertyEvent& e)
{
  PL_IGNORE_UNUSED(e);
  if (!m_bOwnEdit)
    m_bDirty = true;
}

void plTerrainEditContext::SelectionEventHandler(const plSelectionManagerEvent& e)
{
  PL_IGNORE_UNUSED(e);
  m_bDirty = true;
}
