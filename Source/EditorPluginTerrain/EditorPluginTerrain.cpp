#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorPluginTerrain/Actions/TerrainActions.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushAsset.h>
#include <EditorPluginTerrain/EditTools/TerrainTileStore.h>
#include <EditorUi/Runtime.h>
#include <EditorUi/Widgets.h>
#include <Foundation/Configuration/Plugin.h>

namespace
{
  /// The package's editor icons ("EditorIcons/TypeIcons/..." for ":/TypeIcons/..."): the plugin binary sits in
  /// <package>/Bin/<config>, both in the source tree and in an installed copy.
  plString GetIconFolder()
  {
    plStringBuilder sBinary, sCopy;
    plPlugin::GetPluginPaths("plEditorPluginTerrain", sBinary, sCopy, 0);

    plStringBuilder sFolder = sBinary.GetFileDirectory();
    sFolder.PathParentDirectory(2);
    sFolder.AppendPath("EditorIcons");
    return sFolder;
  }

  plString s_sIconFolder;
  plTerrainTileStore* s_pTileStore = nullptr;

  // The MCP tools live in their own plugin, loaded only once the MCP package is: a hard link would make this plugin
  // fail to load in every project without plasma.mcp.
  constexpr const char* s_szMcpPlugin = "plEditorPluginPlasmaMcp";
  constexpr const char* s_szTerrainMcpPlugin = "plEditorPluginTerrainMcp";

  bool IsPluginLoaded(plStringView sName)
  {
    plDynamicArray<plPlugin::PluginInfo> infos;
    plPlugin::GetAllPluginInfos(infos);

    for (const auto& info : infos)
    {
      if (info.m_sName.GetFileName() == sName)
        return true;
    }

    return false;
  }

  void LoadMcpToolsIfPossible()
  {
    if (IsPluginLoaded(s_szMcpPlugin) && !IsPluginLoaded(s_szTerrainMcpPlugin) && plPlugin::ExistsPluginFile(s_szTerrainMcpPlugin))
      plPlugin::LoadPlugin(s_szTerrainMcpPlugin).IgnoreResult();
  }

  // Runs the deferred load; destroying it on unload cancels a load that has not run yet.
  plEditorUiTimerGroup* s_pDeferredLoad = nullptr;

  void PluginEventHandler(const plPluginEvent& e)
  {
    // this runs inside a plugin event broadcast, so the load waits for the next pass of the main loop
    if (e.m_EventType == plPluginEvent::AfterPluginChanges && s_pDeferredLoad != nullptr)
    {
      s_pDeferredLoad->Start(plTime::MakeZero(), []()
        { LoadMcpToolsIfPossible(); });
    }
  }
} // namespace

PL_PLUGIN_ON_LOADED()
{
  s_sIconFolder = GetIconFolder();
  plEditorUi::AddIconFolder(s_sIconFolder);

  s_pTileStore = PL_DEFAULT_NEW(plTerrainTileStore);

  plTerrainActions::RegisterActions();
  plTerrainActions::MapActions();
  plTerrainBrushAssetDocumentManager::RegisterActionMaps();

  s_pDeferredLoad = PL_DEFAULT_NEW(plEditorUiTimerGroup);
  plPlugin::Events().AddEventHandler(PluginEventHandler);
}

PL_PLUGIN_ON_UNLOADED()
{
  plPlugin::Events().RemoveEventHandler(PluginEventHandler);
  PL_DEFAULT_DELETE(s_pDeferredLoad);

  plTerrainActions::UnregisterActions();

  PL_DEFAULT_DELETE(s_pTileStore);

  plEditorUi::RemoveIconFolder(s_sIconFolder);
  s_sIconFolder.Clear();
}
