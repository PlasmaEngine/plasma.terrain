#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Actions/TransformGizmoActions.h>
#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorPluginTerrain/Actions/TerrainActions.h>
#include <EditorPluginTerrain/Dialogs/TerrainDialogs.h>
#include <EditorPluginTerrain/EditTools/TerrainEditTool.h>
#include <GuiFoundation/Action/ActionManager.h>
#include <GuiFoundation/Action/ActionMapManager.h>

PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainDialogAction, 1, plRTTINoAllocator)
PL_END_DYNAMIC_REFLECTED_TYPE;

plActionDescriptorHandle plTerrainActions::s_hTerrainMode;
plActionDescriptorHandle plTerrainActions::s_hTerrainMenu;
plActionDescriptorHandle plTerrainActions::s_hNewTerrain;
plActionDescriptorHandle plTerrainActions::s_hImport;
plActionDescriptorHandle plTerrainActions::s_hExport;

namespace
{
  constexpr const char* s_szIcon = ":/TypeIcons/plTerrainHeightfieldComponent.svg";
}

void plTerrainActions::RegisterActions()
{
  s_hTerrainMode = PL_REGISTER_ACTION_1("Gizmo.Mode.Terrain", plActionScope::Document, "Gizmo", "Shift+T", plGizmoAction, plGetStaticRTTI<plTerrainEditTool>());
  s_hTerrainMenu = PL_REGISTER_MENU_WITH_ICON("Terrain.Menu", s_szIcon);
  s_hNewTerrain = PL_REGISTER_ACTION_1("Terrain.NewTerrain", plActionScope::Document, "Terrain", "", plTerrainDialogAction, plTerrainDialogAction::Kind::NewTerrain);
  s_hImport = PL_REGISTER_ACTION_1("Terrain.ImportHeightmap", plActionScope::Document, "Terrain", "", plTerrainDialogAction, plTerrainDialogAction::Kind::Import);
  s_hExport = PL_REGISTER_ACTION_1("Terrain.ExportHeightmap", plActionScope::Document, "Terrain", "", plTerrainDialogAction, plTerrainDialogAction::Kind::Export);
}

void plTerrainActions::UnregisterActions()
{
  plActionManager::UnregisterAction(s_hTerrainMode);
  plActionManager::UnregisterAction(s_hTerrainMenu);
  plActionManager::UnregisterAction(s_hNewTerrain);
  plActionManager::UnregisterAction(s_hImport);
  plActionManager::UnregisterAction(s_hExport);
}

void plTerrainActions::MapActions()
{
  // another plugin's maps: they exist only if the scene plugin loaded first
  const char* szMenuBars[] = {"EditorPluginScene_DocumentMenuBar", "EditorPluginScene_Scene2MenuBar"};
  for (const char* szMapping : szMenuBars)
  {
    if (plActionMap* pMap = plActionMapManager::GetActionMap(szMapping))
    {
      pMap->MapAction(s_hTerrainMode, "G.Gizmos", 7.5f);
      pMap->MapAction(s_hTerrainMenu, "G.Scene", 2.6f);
      pMap->MapAction(s_hNewTerrain, "G.Scene/Terrain.Menu", 1.0f);
      pMap->MapAction(s_hImport, "G.Scene/Terrain.Menu", 2.0f);
      pMap->MapAction(s_hExport, "G.Scene/Terrain.Menu", 3.0f);
    }
    else
    {
      plLog::Warning("Action map '{0}' not found - the Terrain mode will not appear in that menu.", szMapping);
    }
  }

  const char* szToolBars[] = {"EditorPluginScene_DocumentToolBar", "EditorPluginScene_Scene2ToolBar"};
  for (const char* szMapping : szToolBars)
  {
    if (plActionMap* pMap = plActionMapManager::GetActionMap(szMapping))
      pMap->MapAction(s_hTerrainMode, "GizmoCategory", 6.5f);
    else
      plLog::Warning("Action map '{0}' not found - the Terrain mode will not appear in that toolbar.", szMapping);
  }
}

plTerrainDialogAction::plTerrainDialogAction(const plActionContext& context, const char* szName, Kind kind)
  : plButtonAction(context, szName, false, "")
  , m_Kind(kind)
{
}

void plTerrainDialogAction::Execute(const plVariant& value)
{
  PL_IGNORE_UNUSED(value);

  plGameObjectDocument* pDocument = plDynamicCast<plGameObjectDocument*>(GetContext().m_pDocument);
  if (pDocument == nullptr)
    return;

  switch (m_Kind)
  {
    case Kind::NewTerrain:
      plTerrainDialogs::NewTerrain(pDocument);
      break;
    case Kind::Import:
      plTerrainDialogs::ImportHeightmap(pDocument);
      break;
    case Kind::Export:
      plTerrainDialogs::ExportHeightmap(pDocument);
      break;
  }
}
