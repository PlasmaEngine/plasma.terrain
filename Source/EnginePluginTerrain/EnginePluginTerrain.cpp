#include <EnginePluginTerrain/EnginePluginTerrainPCH.h>

#include <EditorEngineProcessFramework/EngineProcess/EngineProcessDocumentContext.h>
#include <Foundation/Configuration/Plugin.h>
#include <TerrainPlugin/Components/TerrainHeightfieldComponent.h>
#include <TerrainPlugin/Editing/TerrainTileEdit.h>

namespace
{
  /// The terrain tool's previews (plTerrainTilePreviewMsg): the edited part of a tile goes into the heightfield's
  /// in-memory source, which the patch bakes from until the tool clears it or the tile's images reload.
  void OnToolConfig(const plEngineProcessToolConfigEvent& e)
  {
    if (e.m_pContext == nullptr || e.m_pMsg == nullptr)
      return;

    const bool bPreview = e.m_pMsg->m_sWhatToDo == plTerrainTilePreviewMsg::s_szWhatToDo;
    const bool bClear = e.m_pMsg->m_sWhatToDo == plTerrainTilePreviewMsg::s_szClearWhatToDo;
    if ((!bPreview && !bClear) || !e.m_pMsg->m_PayloadValue.IsA<plDataBuffer>())
      return;

    plTerrainTilePreviewMsg msg;
    if (msg.FromBuffer(e.m_pMsg->m_PayloadValue.Get<plDataBuffer>()).Failed())
    {
      plLog::Warning("Terrain preview message could not be read");
      return;
    }

    plWorld* pWorld = e.m_pContext->GetWorld();
    if (pWorld == nullptr)
      return;

    // the message goes to the scene; a heightfield in one of its layers (a partition cell) is known to that layer's
    // context, which shares the scene's world
    plComponentHandle hComponent = e.m_pContext->m_Context.m_ComponentMap.GetHandle(msg.m_Component);
    if (hComponent.IsInvalidated())
    {
      for (auto it = plEngineProcessDocumentContext::GetAllDocumentContexts().GetIterator(); it.IsValid(); ++it)
      {
        if (it.Value()->GetWorld() != pWorld)
          continue;

        hComponent = it.Value()->m_Context.m_ComponentMap.GetHandle(msg.m_Component);
        if (!hComponent.IsInvalidated())
          break;
      }
    }

    PL_LOCK(pWorld->GetWriteMarker());

    plTerrainHeightfieldComponent* pComponent = nullptr;
    if (!pWorld->TryGetComponent(hComponent, pComponent))
      return;

    if (bClear)
      pComponent->ClearEditorSource();
    else
      pComponent->ApplyEditorRegion(msg.m_Region);
  }
} // namespace

PL_PLUGIN_ON_LOADED()
{
  plEngineProcessDocumentContext::s_ToolConfigEvents.AddEventHandler(OnToolConfig);
}

PL_PLUGIN_ON_UNLOADED()
{
  plEngineProcessDocumentContext::s_ToolConfigEvents.RemoveEventHandler(OnToolConfig);
}
