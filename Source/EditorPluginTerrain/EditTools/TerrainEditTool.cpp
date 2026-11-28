#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/DocumentWindow/GameObjectDocumentWindow.h>
#include <EditorPluginTerrain/EditTools/TerrainEditStrip.h>
#include <EditorPluginTerrain/EditTools/TerrainEditTool.h>
#include <EditorPluginTerrain/EditTools/TerrainLayerPanel.h>
#include <EditorUi/Runtime.h>
#include <GuiFoundation/PropertyGrid/ManipulatorManager.h>

PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainEditTool, 1, plRTTIDefaultAllocator<plTerrainEditTool>)
PL_END_DYNAMIC_REFLECTED_TYPE;

plTerrainEditTool::plTerrainEditTool()
{
  m_Context.m_ExitRequested.AddEventHandler(plMakeDelegate(&plTerrainEditTool::ExitRequestedHandler, this));
  plDocumentManager::s_Events.AddEventHandler(plMakeDelegate(&plTerrainEditTool::DocumentManagerEventHandler, this));
}

plTerrainEditTool::~plTerrainEditTool()
{
  plDocumentManager::s_Events.RemoveEventHandler(plMakeDelegate(&plTerrainEditTool::DocumentManagerEventHandler, this));
  m_Context.m_ExitRequested.RemoveEventHandler(plMakeDelegate(&plTerrainEditTool::ExitRequestedHandler, this));

  DestroyStrips();
  m_Context.End();
}

plEditorInputContext* plTerrainEditTool::GetEditorInputContextOverride()
{
  return IsActive() ? &m_Context : nullptr;
}

bool plTerrainEditTool::Start(plGameObjectDocument* pDocument)
{
  if (pDocument->IsActiveEditTool(plGetStaticRTTI<plTerrainEditTool>()))
    return true;

  pDocument->SetActiveEditTool(plGetStaticRTTI<plTerrainEditTool>());
  return pDocument->IsActiveEditTool(plGetStaticRTTI<plTerrainEditTool>());
}

void plTerrainEditTool::Stop(plGameObjectDocument* pDocument)
{
  if (pDocument->IsActiveEditTool(plGetStaticRTTI<plTerrainEditTool>()))
    pDocument->SetActiveEditTool(nullptr);
}

bool plTerrainEditTool::IsActiveIn(const plGameObjectDocument* pDocument)
{
  return pDocument->IsActiveEditTool(plGetStaticRTTI<plTerrainEditTool>());
}

plTerrainEditContext* plTerrainEditTool::GetActiveContext(plGameObjectDocument* pDocument)
{
  plTerrainEditTool* pTool = plDynamicCast<plTerrainEditTool*>(pDocument->GetActiveEditTool());
  return pTool != nullptr && pTool->m_Context.IsEditing() ? &pTool->m_Context : nullptr;
}

void plTerrainEditTool::OnConfigured()
{
  m_Context.SetOwner(GetWindow(), nullptr);
}

void plTerrainEditTool::OnActiveChanged(bool bIsActive)
{
  plManipulatorManager::GetSingleton()->HideActiveManipulator(GetDocument(), bIsActive);

  if (!bIsActive)
  {
    DestroyStrips();
    m_Context.End();
    return;
  }

  m_Context.Begin(GetDocument());
  CreateStrips();
}

void plTerrainEditTool::CreateStrips()
{
  DestroyStrips();

  for (plEngineViewWidget* pView : GetWindow()->GetViewWidgets())
  {
    m_Strips.PushBack(PL_DEFAULT_NEW(plTerrainEditStrip, pView, &m_Context));
    m_Panels.PushBack(PL_DEFAULT_NEW(plTerrainLayerPanel, pView, &m_Context));
  }
}

void plTerrainEditTool::DestroyStrips()
{
  m_Panels.Clear();
  m_Strips.Clear();
}

void plTerrainEditTool::ExitRequestedHandler(const plTerrainEditContext& context)
{
  PL_IGNORE_UNUSED(context);

  // after the frame: the request may come from a strip chip or the context's own input, which leaving would destroy
  const plUuid documentGuid = GetDocument()->GetGuid();
  plEditorUiRuntime::RunAfterFrame([documentGuid]()
    {
      if (plGameObjectDocument* pDocument = plDynamicCast<plGameObjectDocument*>(plDocumentManager::GetDocumentByGuid(documentGuid)))
        Stop(pDocument);
    });
}

void plTerrainEditTool::DocumentManagerEventHandler(const plDocumentManager::Event& e)
{
  // the scene swaps its object manager back while it is destroyed, before edit tools die: let go of it now
  if (e.m_Type == plDocumentManager::Event::Type::DocumentClosing && e.m_pDocument == GetDocument())
  {
    DestroyStrips();
    m_Context.End();
  }
}
