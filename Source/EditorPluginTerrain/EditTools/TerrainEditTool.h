#pragma once

#include <EditorFramework/EditTools/EditTool.h>
#include <EditorPluginTerrain/EditTools/TerrainEditContext.h>
#include <ToolsFoundation/Document/DocumentManager.h>

class plTerrainEditStrip;
class plTerrainLayerPanel;

/// \brief The Terrain mode: sculpts, paints and cuts holes in heightfields in the views, see plTerrainEditContext.
/// Started from the toolbar or the Terrain.Edit action (Shift+T); Esc leaves it.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainEditTool : public plGameObjectEditTool
{
  PL_ADD_DYNAMIC_REFLECTION(plTerrainEditTool, plGameObjectEditTool);

public:
  plTerrainEditTool();
  ~plTerrainEditTool();

  virtual plEditorInputContext* GetEditorInputContextOverride() override;
  virtual plEditToolSupportedSpaces GetSupportedSpaces() const override { return plEditToolSupportedSpaces::WorldSpaceOnly; }
  virtual bool GetSupportsMoveParentOnly() const override { return false; }

  plTerrainEditContext& GetContext() { return m_Context; }

  /// Starts the mode in the document.
  static bool Start(plGameObjectDocument* pDocument);

  /// Leaves the mode when it is active in the document.
  static void Stop(plGameObjectDocument* pDocument);

  static bool IsActiveIn(const plGameObjectDocument* pDocument);

  /// The active mode's context in the document, or nullptr.
  static plTerrainEditContext* GetActiveContext(plGameObjectDocument* pDocument);

protected:
  virtual void OnConfigured() override;
  virtual void OnActiveChanged(bool bIsActive) override;

private:
  void CreateStrips();
  void DestroyStrips();
  void ExitRequestedHandler(const plTerrainEditContext& context);
  void DocumentManagerEventHandler(const plDocumentManager::Event& e);

  plTerrainEditContext m_Context;
  plHybridArray<plUniquePtr<plTerrainEditStrip>, 4> m_Strips;
  plHybridArray<plUniquePtr<plTerrainLayerPanel>, 4> m_Panels;
};
