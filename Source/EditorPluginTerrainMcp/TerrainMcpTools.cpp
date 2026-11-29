#include <EditorPluginTerrainMcp/EditorPluginTerrainMcpPCH.h>

#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorFramework/DocumentWindow/EngineDocumentWindow.h>
#include <EditorFramework/DocumentWindow/EngineViewWidget.h>
#include <EditorPluginTerrain/Dialogs/TerrainDialogs.h>
#include <EditorPluginTerrain/EditTools/TerrainEditTool.h>
#include <plEditorPluginPlasmaMcp/McpTools/McpTool.h>

/// \brief MCP tools for the terrain package: strokes with any brush, height samples, new terrain, heightmap import and
/// export. They go through the Terrain mode and the dialogs' functions, so they are undoable like hand edits.
class plMcpTerrainTool : public plMcpToolProvider
{
  PL_ADD_DYNAMIC_REFLECTION(plMcpTerrainTool, plMcpToolProvider);

public:
  virtual void GetSupportedTools(plDynamicArray<plMcpToolDesc>& out_tools) const override;
  virtual void Execute(plStringView sToolName, const plVariantDictionary& arguments, plMcpToolResult& out_result) override;

private:
  void Stroke(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
  void Sample(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
  void NewTerrain(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
  void Import(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
  void Export(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
  void AddTile(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
  void Layers(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
  void Brushes(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result);
};

// clang-format off
PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plMcpTerrainTool, 1, plRTTIDefaultAllocator<plMcpTerrainTool>)
PL_END_DYNAMIC_REFLECTED_TYPE;
// clang-format on

namespace
{
  double GetNumber(const plVariantDictionary& args, plStringView sKey, double fFallback)
  {
    const plVariant* pValue = args.GetValue(sKey);
    return (pValue && pValue->CanConvertTo<double>()) ? pValue->ConvertTo<double>() : fFallback;
  }

  plString GetString(const plVariantDictionary& args, plStringView sKey)
  {
    const plVariant* pValue = args.GetValue(sKey);
    return (pValue && pValue->CanConvertTo<plString>()) ? pValue->ConvertTo<plString>() : plString();
  }

  struct OpName
  {
    const char* m_szName;
    plTerrainBrushOp::Enum m_Op;
  };

  constexpr OpName s_Ops[] = {
    {"raise", plTerrainBrushOp::Raise},
    {"lower", plTerrainBrushOp::Lower},
    {"smooth", plTerrainBrushOp::Smooth},
    {"flatten", plTerrainBrushOp::Flatten},
    {"noise", plTerrainBrushOp::Noise},
    {"paint", plTerrainBrushOp::Paint},
    {"erase", plTerrainBrushOp::Erase},
    {"hole", plTerrainBrushOp::Hole},
    {"fill", plTerrainBrushOp::FillHole},
    {"pattern", plTerrainBrushOp::Pattern},
    {"erode", plTerrainBrushOp::Erode},
  };

  /// Sets the brush settings an MCP call names ({"PatternShape": "Ridges", "Deposition": 0.4, ...}) on a preset; the
  /// names are plTerrainBrushPreset's properties. Returns the names it did not know.
  plString ApplyBrushSettings(const plVariant* pSettings, plTerrainBrushPreset& inout_preset)
  {
    if (pSettings == nullptr || !pSettings->IsA<plVariantDictionary>())
      return {};

    plStringBuilder sUnknown;
    for (auto it = pSettings->Get<plVariantDictionary>().GetIterator(); it.IsValid(); ++it)
    {
      const plAbstractProperty* pProperty = plGetStaticRTTI<plTerrainBrushPreset>()->FindPropertyByName(it.Key());
      if (pProperty == nullptr || pProperty->GetCategory() != plPropertyCategory::Member || it.Key() == "Kind")
      {
        sUnknown.AppendWithSeparator(", ", it.Key());
        continue;
      }

      const plAbstractMemberProperty* pMember = static_cast<const plAbstractMemberProperty*>(pProperty);
      plVariant value = it.Value();
      if (pProperty->GetFlags().IsAnySet(plPropertyFlags::IsEnum) && value.IsA<plString>())
      {
        plInt64 iValue = 0;
        plStringBuilder sFull(pProperty->GetSpecificType()->GetTypeName(), "::", value.Get<plString>());
        if (!plReflectionUtils::StringToEnumeration(pProperty->GetSpecificType(), sFull, iValue))
        {
          sUnknown.AppendWithSeparator(", ", it.Key());
          continue;
        }
        value = iValue;
      }
      plReflectionUtils::SetMemberPropertyValue(pMember, &inout_preset, value);
    }
    return sUnknown;
  }

  /// The Terrain mode of the document, started if it is not on.
  plTerrainEditContext* GetContext(plGameObjectDocument* pDocument, plMcpToolResult& out_result)
  {
    if (!plTerrainEditTool::Start(pDocument))
    {
      out_result.SetError("The Terrain mode could not be started in this document.");
      return nullptr;
    }

    plTerrainEditContext* pContext = plTerrainEditTool::GetActiveContext(pDocument);
    if (pContext == nullptr)
      out_result.SetError("The Terrain mode is not active.");
    else
      pContext->Update();
    return pContext;
  }

  void ReadGrid(const plVariantDictionary& args, plTerrainDialogs::NewTerrainDesc& inout_desc)
  {
    inout_desc.m_iFirstX = static_cast<plInt32>(GetNumber(args, "firstX", inout_desc.m_iFirstX));
    inout_desc.m_iFirstY = static_cast<plInt32>(GetNumber(args, "firstY", inout_desc.m_iFirstY));
    inout_desc.m_uiTilesX = static_cast<plUInt32>(GetNumber(args, "tilesX", inout_desc.m_uiTilesX));
    inout_desc.m_uiTilesY = static_cast<plUInt32>(GetNumber(args, "tilesY", inout_desc.m_uiTilesY));
    inout_desc.m_fTileSize = static_cast<float>(GetNumber(args, "tileSize", inout_desc.m_fTileSize));
    inout_desc.m_uiCells = static_cast<plUInt32>(GetNumber(args, "cells", inout_desc.m_uiCells));
    inout_desc.m_fHeight = static_cast<float>(GetNumber(args, "height", inout_desc.m_fHeight));
  }
} // namespace

#define PL_TERRAIN_DOC R"("document":{"type":"string","description":"Guid or path of the open scene."})"
#define PL_TERRAIN_GRID R"("firstX":{"type":"number"},"firstY":{"type":"number"},"tilesX":{"type":"number"},"tilesY":{"type":"number"},"tileSize":{"type":"number","description":"Metres, 16 to 256; ignored in a world partition, whose cells are the tiles"},"cells":{"type":"number","description":"Cells per tile: 32, 64, 128, 256 or 512"},"height":{"type":"number"})"

void plMcpTerrainTool::GetSupportedTools(plDynamicArray<plMcpToolDesc>& out_tools) const
{
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_stroke";
    d.m_sDescription = "One brush stroke of the Terrain mode through world XY points (heights come from the terrain), over every heightfield under it. "
                       "op: raise, lower, smooth, flatten, noise, paint, erase, hole, fill, pattern, erode; 'brush' sets the brush's own settings (plTerrainBrushPreset properties, e.g. PatternShape, PatternTile, PatternRotation, PatternScale, PatternAmount, ErosionType, ErosionIterations, Deposition, Talus, DepositLayer, PaintThroughPattern). One undo step; written to the tiles' DDS files when the scene saves. "
                       "Starts the Terrain mode in the document. Returns the tiles, the dabs and the CPU time.";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC R"(,"points":{"type":"array","items":{"type":"array","items":{"type":"number"}},"description":"[[x, y], ...] world metres"},"op":{"type":"string"},"radius":{"type":"number"},"strength":{"type":"number"},"falloff":{"type":"number"},"layer":{"type":"number","description":"paint: the layer slot 0 to 31"},"targetHeight":{"type":"number","description":"flatten: world Z; else where the stroke starts"},"noiseScale":{"type":"number"},"brush":{"type":"object","description":"the brush's own settings by property name"}},"required":["document","points","op"]})";
  }
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_sample";
    d.m_sDescription = "The terrain height (world Z) at world XY points, as the Terrain mode's brush sees it (including unsaved edits); null over holes or off the tiles.";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC R"(,"points":{"type":"array","items":{"type":"array","items":{"type":"number"}}}},"required":["document","points"]})";
  }
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_new";
    d.m_sDescription = "Adds a grid of flat heightfield tiles: in a world partition one per cell, in its cell; else root objects of the active layer. One undo step.";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC "," PL_TERRAIN_GRID R"(},"required":["document"]})";
  }
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_import";
    d.m_sDescription = "Imports a heightmap (16-bit PNG, TIFF, DDS, EXR or RAW r16) as tiles: resampled to tiles x cells + 1 samples, split with shared edges, "
                       "existing tiles at the grid positions updated in place, new ones created with their own DDS image data assets. One undo step.";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC R"(,"file":{"type":"string","description":"Absolute path"},"rawWidth":{"type":"number"},"minHeight":{"type":"number"},"maxHeight":{"type":"number"},"updateExisting":{"type":"boolean"},)" PL_TERRAIN_GRID R"(},"required":["document","file"]})";
  }
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_export";
    d.m_sDescription = "Stitches the heightfields on the grid of the first one into one heightmap: .r16 (16 bit over the heights' range, reported) or .dds (32-bit float metres).";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC R"(,"file":{"type":"string","description":"Absolute path"}},"required":["document","file"]})";
  }
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_add_tile";
    d.m_sDescription = "Extends the terrain by one tile at grid slot x, y (tiles from the world origin: the tile spans x*size to (x+1)*size), which must be free "
                       "and beside an existing tile. The new tile is made like its neighbour (cells, size, material, base layer, collision, height scale) and its "
                       "heights continue the neighbours' edges, so the shared edge matches. Starts the Terrain mode. One undo step.";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC R"(,"x":{"type":"number"},"y":{"type":"number"}},"required":["document","x","y"]})";
  }
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_brushes";
    d.m_sDescription = "The Sculpt tab's Brushes panel: its rows (the built-in brushes, then the project's Terrain Brush assets) with their key, asset "
                       "GUID and whether each is in use, and whether the panel is collapsed. Optionally first uses a row by index ('use'), saves the "
                       "mode's brush as a new Terrain Brush asset ('new', returns 'created') or into the asset it came from ('save'). Starts the Terrain mode.";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC R"(,"use":{"type":"number"},"new":{"type":"boolean"},"save":{"type":"boolean"}},"required":["document"]})";
  }
  {
    plMcpToolDesc& d = out_tools.ExpandAndGetRef();
    d.m_sName = "terrain_layers";
    d.m_sDescription = "The paint layers as the Terrain mode shows them: for the layer Paint adds, the tiles' base layer and every layer painted on the "
                       "tiles in view, the layer index, its name and swatch colour (from the terrain material) and its share of the vertices; the "
                       "layer panel's rows (key, lock, share) and whether it is collapsed; the quick-pick ring's state and entries; the brush. "
                       "Optionally does what the panel and the ring do first: lock or unlock a layer, collapse or expand the panel, open the ring, "
                       "pick a layer in it, close it or cancel it (which takes back the brush changes made while it was open). Starts the Terrain mode.";
    d.m_sInputSchema = R"({"type":"object","properties":{)" PL_TERRAIN_DOC R"(,)"
                       R"("lock":{"type":"number","description":"Layer index to lock"},"unlock":{"type":"number","description":"Layer index to unlock"},)"
                       R"("collapsed":{"type":"boolean","description":"Collapse the layer panel to a tab, or expand it"},)"
                       R"("ring":{"type":"string","enum":["open","close","cancel"],"description":"Open the ring in the hovered view's middle, close it, or cancel it"},)"
                       R"("pick":{"type":"number","description":"Layer index to pick in the open ring; the base layer picks Erase"}},"required":["document"]})";
  }
}

void plMcpTerrainTool::Execute(plStringView sToolName, const plVariantDictionary& arguments, plMcpToolResult& out_result)
{
  plGameObjectDocument* pDocument = plDynamicCast<plGameObjectDocument*>(FindOpenDocument(GetString(arguments, "document")));
  if (pDocument == nullptr)
  {
    out_result.SetError("'document' must name an open scene (guid or path).");
    return;
  }

  if (sToolName == "terrain_stroke")
    Stroke(pDocument, arguments, out_result);
  else if (sToolName == "terrain_sample")
    Sample(pDocument, arguments, out_result);
  else if (sToolName == "terrain_new")
    NewTerrain(pDocument, arguments, out_result);
  else if (sToolName == "terrain_import")
    Import(pDocument, arguments, out_result);
  else if (sToolName == "terrain_export")
    Export(pDocument, arguments, out_result);
  else if (sToolName == "terrain_add_tile")
    AddTile(pDocument, arguments, out_result);
  else if (sToolName == "terrain_layers")
    Layers(pDocument, arguments, out_result);
  else if (sToolName == "terrain_brushes")
    Brushes(pDocument, arguments, out_result);
  else
    out_result.SetError("Unknown terrain tool.");
}

void plMcpTerrainTool::Stroke(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  const plVariant* pPoints = args.GetValue("points");
  if (pPoints == nullptr || !pPoints->IsA<plVariantArray>())
  {
    out_result.SetError("'points' must be an array of [x, y].");
    return;
  }

  plHybridArray<plVec2, 64> points;
  for (const plVariant& point : pPoints->Get<plVariantArray>())
  {
    if (!point.IsA<plVariantArray>() || point.Get<plVariantArray>().GetCount() < 2)
    {
      out_result.SetError("Every point must be [x, y].");
      return;
    }
    const plVariantArray& xy = point.Get<plVariantArray>();
    points.PushBack(plVec2(xy[0].ConvertTo<float>(), xy[1].ConvertTo<float>()));
  }

  const plString sOp = GetString(args, "op");
  const OpName* pOp = nullptr;
  for (const OpName& op : s_Ops)
  {
    if (sOp.IsEqual_NoCase(op.m_szName))
      pOp = &op;
  }
  if (pOp == nullptr)
  {
    out_result.SetError("'op' must be raise, lower, smooth, flatten, noise, paint, erase, hole or fill.");
    return;
  }

  plTerrainEditContext* pContext = GetContext(pDocument, out_result);
  if (pContext == nullptr)
    return;

  pContext->SetOp(pOp->m_Op);
  if (const plVariant* p = args.GetValue("radius"))
    pContext->SetRadius(p->ConvertTo<float>());
  if (const plVariant* p = args.GetValue("strength"))
    pContext->SetStrength(p->ConvertTo<float>());
  if (const plVariant* p = args.GetValue("falloff"))
    pContext->SetFalloff(p->ConvertTo<float>());
  if (const plVariant* p = args.GetValue("layer"))
    pContext->SetLayer(static_cast<plUInt8>(p->ConvertTo<plUInt32>()));
  if (const plVariant* p = args.GetValue("noiseScale"))
    pContext->SetNoiseScale(p->ConvertTo<float>());
  if (const plVariant* p = args.GetValue("brush"))
  {
    plTerrainBrushPreset brush = pContext->GetSettings().m_Brush;
    const plString sUnknown = ApplyBrushSettings(p, brush);
    if (!sUnknown.IsEmpty())
    {
      plStringBuilder sError;
      sError.SetFormat("Unknown brush settings: {}. They are plTerrainBrushPreset's properties.", sUnknown);
      out_result.SetError(sError);
      return;
    }
    pContext->SetBrush(brush);
  }
  if (const plVariant* p = args.GetValue("targetHeight"))
    pContext->SetFlattenTarget(p->ConvertTo<float>());
  else if (pOp->m_Op == plTerrainBrushOp::Flatten)
    pContext->ClearFlattenTarget();

  const plStatus status = pContext->PaintStroke(points);
  if (status.Failed())
  {
    out_result.SetError(status.m_sMessage);
    return;
  }

  out_result.m_sText.SetFormat(R"({"op":"{}","tiles":{},"dabs":{},"msPerDab":{},"info":")", pOp->m_szName, pContext->GetEditableCount(), pContext->GetLastStrokeDabs(),
    pContext->GetLastStrokeDabs() > 0 ? pContext->GetLastStrokeTime().GetMilliseconds() / pContext->GetLastStrokeDabs() : 0.0);

  // the info line as a JSON string
  for (auto it = pContext->GetInfoText().GetIteratorFront(); it.IsValid(); ++it)
  {
    const plUInt32 c = it.GetCharacter();
    if (c == '"' || c == '\\')
      out_result.m_sText.Append('\\');
    out_result.m_sText.Append(c);
  }
  out_result.m_sText.Append("\"}");
}

void plMcpTerrainTool::AddTile(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  if (args.GetValue("x") == nullptr || args.GetValue("y") == nullptr)
  {
    out_result.SetError("'x' and 'y' name the grid slot of the new tile.");
    return;
  }

  plTerrainEditContext* pContext = GetContext(pDocument, out_result);
  if (pContext == nullptr)
    return;

  const plInt32 iX = static_cast<plInt32>(plMath::Floor(GetNumber(args, "x", 0.0)));
  const plInt32 iY = static_cast<plInt32>(plMath::Floor(GetNumber(args, "y", 0.0)));
  const plUInt32 uiBefore = pContext->GetTargetCount();

  const plStatus status = pContext->AddTile(iX, iY);
  if (status.Failed())
  {
    out_result.SetError(status.m_sMessage);
    return;
  }

  out_result.m_sText.SetFormat(R"({"added":[{},{}],"tilesBefore":{},"tilesAfter":{}})", iX, iY, uiBefore, pContext->GetTargetCount());
}

void plMcpTerrainTool::Layers(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  plTerrainEditContext* pContext = GetContext(pDocument, out_result);
  if (pContext == nullptr)
    return;

  // what the layer panel and the ring do on a click, before the state is read
  if (const plVariant* p = args.GetValue("lock"))
    pContext->SetLayerLocked(static_cast<plUInt8>(p->ConvertTo<plUInt32>()), true);
  if (const plVariant* p = args.GetValue("unlock"))
    pContext->SetLayerLocked(static_cast<plUInt8>(p->ConvertTo<plUInt32>()), false);
  if (const plVariant* p = args.GetValue("collapsed"))
    pContext->SetLayerPanelCollapsed(p->ConvertTo<bool>());

  const plString sRing = GetString(args, "ring");
  if (sRing == "open" && !pContext->IsRingOpen())
  {
    plEngineViewWidget* pView = plEngineViewWidget::GetEngineShellHoveredView();
    if (pView == nullptr && !pContext->GetOwnerWindow()->GetViewWidgets().IsEmpty())
      pView = pContext->GetOwnerWindow()->GetViewWidgets()[0];

    pContext->SetTab(plTerrainEditTab::Paint);
    if (pView == nullptr || !pContext->OpenRingAt(pView, pView->GetViewportSize() * 0.5f))
    {
      out_result.SetError("The ring did not open: no view in the Paint tab.");
      return;
    }
  }

  if (const plVariant* p = args.GetValue("pick"))
  {
    if (!pContext->IsRingOpen())
    {
      out_result.SetError("'pick' needs the ring open (ring: open).");
      return;
    }
    pContext->PickRingLayer(static_cast<plUInt8>(p->ConvertTo<plUInt32>()));
  }

  if (sRing == "close")
    pContext->CloseRing(false, false);
  else if (sRing == "cancel")
    pContext->CloseRing(false, true);

  auto appendLayer = [&](plStringBuilder& s, plUInt8 uiLayer, float fShare)
  {
    const plTerrainLayerInfo info = pContext->GetLayerInfo(uiLayer);
    s.AppendFormat(R"({"index":{},"name":")", uiLayer);
    for (auto it = info.m_sName.GetIteratorFront(); it.IsValid(); ++it)
    {
      const plUInt32 c = it.GetCharacter();
      if (c == '"' || c == '\\')
        s.Append('\\');
      s.Append(c);
    }
    s.AppendFormat(R"(","swatch":"#{}{}{}","fromTexture":{})", plArgU(info.m_Swatch.r, 2, true, 16), plArgU(info.m_Swatch.g, 2, true, 16), plArgU(info.m_Swatch.b, 2, true, 16), info.m_sTexture.IsEmpty() ? "false" : "true");
    if (fShare >= 0.0f)
      s.AppendFormat(R"(,"share":{})", plArgF(fShare, 4));
    s.Append("}");
  };

  plHybridArray<plUInt8, 32> layers;
  plHybridArray<float, 32> shares;
  pContext->GetLayerCoverage(layers, shares, 32);

  plStringBuilder& s = out_result.m_sText;
  s = R"({"active":)";
  appendLayer(s, pContext->GetSettings().m_uiLayer, -1.0f);
  s.Append(R"(,"base":)");
  appendLayer(s, pContext->GetBaseLayer(), -1.0f);
  s.Append(R"(,"painted":[)");
  for (plUInt32 i = 0; i < layers.GetCount(); ++i)
  {
    if (i > 0)
      s.Append(",");
    appendLayer(s, layers[i], shares[i]);
  }
  s.Append("]");

  // the layer panel: its rows in order, with their keys and locks, the base row last
  const plTerrainEditSettings& settings = pContext->GetSettings();
  plHybridArray<plUInt8, 32> rows;
  pContext->GetPanelLayers(rows);
  s.AppendFormat(R"(,"op":"{}","panel":{"collapsed":{},"rows":[)", settings.m_PaintOp == plTerrainBrushOp::Erase ? "erase" : "paint", settings.m_bLayerPanelCollapsed ? "true" : "false");
  for (plUInt32 i = 0; i < rows.GetCount(); ++i)
  {
    if (i > 0)
      s.Append(",");
    s.AppendFormat(R"({"index":{},"key":{},"locked":{},"share":{}})", rows[i], i < 8 ? i + 1 : 0, pContext->IsLayerLocked(rows[i]) ? "true" : "false", plArgF(pContext->GetLayerShare(rows[i]), 4));
  }
  s.AppendFormat(R"(],"base":{}})", pContext->GetBaseLayer());

  // the ring
  s.AppendFormat(R"(,"ring":{"open":{})", pContext->IsRingOpen() ? "true" : "false");
  if (pContext->IsRingOpen())
  {
    plHybridArray<plUInt8, 12> entries;
    pContext->GetRingLayers(entries);
    s.AppendFormat(R"(,"center":[{},{}],"entries":[)", plArgF(pContext->GetRingCenter().x, 1), plArgF(pContext->GetRingCenter().y, 1));
    for (plUInt32 i = 0; i < entries.GetCount(); ++i)
    {
      const plVec2 vOffset = plTerrainEditContext::GetRingEntryOffset(i, entries.GetCount());
      s.AppendFormat(R"({}{"index":{},"offset":[{},{}]})", i > 0 ? "," : "", entries[i], plArgF(vOffset.x, 1), plArgF(vOffset.y, 1));
    }
    s.Append("]");
  }

  // the brush
  s.AppendFormat(R"(},"brush":{"radius":{},"strength":{},"softness":{}}})", plArgF(settings.m_fRadius, 3), plArgF(settings.m_fStrength, 3), plArgF(settings.m_fFalloff, 3));
}

void plMcpTerrainTool::Brushes(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  plTerrainEditContext* pContext = GetContext(pDocument, out_result);
  if (pContext == nullptr)
    return;

  plHybridArray<plTerrainEditContext::BrushRow, 16> rows;
  pContext->GetBrushRows(rows);

  if (const plVariant* p = args.GetValue("use"))
  {
    const plUInt32 uiRow = p->ConvertTo<plUInt32>();
    if (uiRow >= rows.GetCount())
    {
      plStringBuilder sError;
      sError.SetFormat("'use' must be a row index below {}.", rows.GetCount());
      out_result.SetError(sError);
      return;
    }
    pContext->SetTab(plTerrainEditTab::Sculpt);
    const plStatus used = pContext->UseBrush(rows[uiRow]);
    if (used.Failed())
    {
      out_result.SetError(used.m_sMessage);
      return;
    }
  }

  plString sNew;
  if (const plVariant* p = args.GetValue("new"); p != nullptr && p->ConvertTo<bool>())
  {
    const plStatus saved = pContext->SaveBrushAsNew(sNew);
    if (saved.Failed())
    {
      out_result.SetError(saved.m_sMessage);
      return;
    }
    pContext->GetBrushRows(rows);
  }

  if (const plVariant* p = args.GetValue("save"); p != nullptr && p->ConvertTo<bool>())
  {
    const plStatus saved = pContext->SaveBrushToAsset();
    if (saved.Failed())
    {
      out_result.SetError(saved.m_sMessage);
      return;
    }
  }

  auto appendString = [](plStringBuilder& s, plStringView sText)
  {
    s.Append("\"");
    for (auto it = sText.GetIteratorFront(); it.IsValid(); ++it)
    {
      const plUInt32 c = it.GetCharacter();
      if (c == '"' || c == '\\')
        s.Append('\\');
      s.Append(c);
    }
    s.Append("\"");
  };

  plStringBuilder& s = out_result.m_sText;
  s = R"({"rows":[)";
  for (plUInt32 i = 0; i < rows.GetCount(); ++i)
  {
    s.AppendFormat(R"({}{"index":{},"key":{},"name":)", i > 0 ? "," : "", i, i < 8 ? i + 1 : 0);
    appendString(s, rows[i].m_sName);
    s.Append(R"(,"asset":)");
    appendString(s, rows[i].m_sAsset);
    s.AppendFormat(R"(,"active":{}})", pContext->IsBrushRowActive(rows[i]) ? "true" : "false");
  }
  s.Append(R"(],"collapsed":)");
  s.Append(pContext->GetSettings().m_bBrushPanelCollapsed ? "true" : "false");
  if (!sNew.IsEmpty())
  {
    s.Append(R"(,"created":)");
    appendString(s, sNew);
  }
  s.Append("}");
}

void plMcpTerrainTool::Sample(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  const plVariant* pPoints = args.GetValue("points");
  if (pPoints == nullptr || !pPoints->IsA<plVariantArray>())
  {
    out_result.SetError("'points' must be an array of [x, y].");
    return;
  }

  plTerrainEditContext* pContext = GetContext(pDocument, out_result);
  if (pContext == nullptr)
    return;

  out_result.m_sText = "[";
  bool bFirst = true;
  for (const plVariant& point : pPoints->Get<plVariantArray>())
  {
    if (!bFirst)
      out_result.m_sText.Append(",");
    bFirst = false;

    float fHeight = 0.0f;
    if (point.IsA<plVariantArray>() && point.Get<plVariantArray>().GetCount() >= 2 && pContext->SampleHeight(plVec2(point.Get<plVariantArray>()[0].ConvertTo<float>(), point.Get<plVariantArray>()[1].ConvertTo<float>()), fHeight))
      out_result.m_sText.AppendFormat("{}", fHeight);
    else
      out_result.m_sText.Append("null");
  }
  out_result.m_sText.Append("]");
}

void plMcpTerrainTool::NewTerrain(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  plTerrainDialogs::NewTerrainDesc desc;
  ReadGrid(args, desc);

  plString sReport;
  const plStatus status = plTerrainDialogs::CreateNewTerrain(pDocument, desc, sReport);
  if (status.Failed())
    out_result.SetError(status.m_sMessage);
  else
    out_result.m_sText = sReport;
}

void plMcpTerrainTool::Import(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  plTerrainDialogs::ImportDesc desc;
  desc.m_sFile = GetString(args, "file");
  desc.m_uiRawWidth = static_cast<plUInt32>(GetNumber(args, "rawWidth", 0));
  desc.m_fMinHeight = static_cast<float>(GetNumber(args, "minHeight", desc.m_fMinHeight));
  desc.m_fMaxHeight = static_cast<float>(GetNumber(args, "maxHeight", desc.m_fMaxHeight));
  if (const plVariant* p = args.GetValue("updateExisting"))
    desc.m_bUpdateExisting = p->ConvertTo<bool>();
  ReadGrid(args, desc.m_Grid);

  plString sReport;
  const plStatus status = plTerrainDialogs::Import(pDocument, desc, sReport);
  if (status.Failed())
    out_result.SetError(status.m_sMessage);
  else
    out_result.m_sText = sReport;
}

void plMcpTerrainTool::Export(plGameObjectDocument* pDocument, const plVariantDictionary& args, plMcpToolResult& out_result)
{
  plTerrainDialogs::ExportDesc desc;
  desc.m_sFile = GetString(args, "file");

  plString sReport;
  const plStatus status = plTerrainDialogs::Export(pDocument, desc, sReport);
  if (status.Failed())
    out_result.SetError(status.m_sMessage);
  else
    out_result.m_sText = sReport;
}
