#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <GuiFoundation/Action/BaseActions.h>

/// \brief The Terrain mode (Shift+T) in the scene's gizmo toolbar and menu, and Scene > Terrain with New Terrain,
/// Import Heightmap and Export Heightmap.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainActions
{
public:
  static void RegisterActions();
  static void UnregisterActions();

  /// Maps the actions into the scene plugin's menus and toolbars; logs when the scene plugin's maps are missing.
  static void MapActions();

  static plActionDescriptorHandle s_hTerrainMode;
  static plActionDescriptorHandle s_hTerrainMenu;
  static plActionDescriptorHandle s_hNewTerrain;
  static plActionDescriptorHandle s_hImport;
  static plActionDescriptorHandle s_hExport;
};

/// \brief New Terrain, Import Heightmap or Export Heightmap.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainDialogAction : public plButtonAction
{
  PL_ADD_DYNAMIC_REFLECTION(plTerrainDialogAction, plButtonAction);

public:
  enum class Kind : plUInt8
  {
    NewTerrain,
    Import,
    Export,
  };

  plTerrainDialogAction(const plActionContext& context, const char* szName, Kind kind);

  virtual void Execute(const plVariant& value) override;

private:
  Kind m_Kind;
};
