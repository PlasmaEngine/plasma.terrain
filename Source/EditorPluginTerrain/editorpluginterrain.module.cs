using System.IO;
using PlasmaBuild.Core.Configuration;
using PlasmaBuild.Core.Rules;

public class EditorPluginTerrainModule : ModuleRules
{
    public EditorPluginTerrainModule(BuildContext context) : base(context)
    {
        PlasmaPackageSdk.ConfigurePackageModule(this, context, "Source/EditorPluginTerrain",
            "EditorPluginTerrainPCH.h", "BUILDSYSTEM_BUILDING_EDITORPLUGINTERRAIN_LIB");

        PlasmaPackageSdk.ConfigureEditorSdkConsumer(this, context);

        // The component icons are registered with EditorUi as an icon folder; the strips and dialogs are EditorUi too.
        PlasmaPackageSdk.AddImportLibrary(this, context, "plEditorUi");
        PlasmaPackageSdk.AddImportLibrary(this, context, "plGameUiPlugin");

        // The tiles of a world partition are edited through the scene plugin's partition editing.
        PlasmaPackageSdk.AddImportLibrary(this, context, "plEditorPluginScene");
        PlasmaPackageSdk.AddImportLibrary(this, context, "plSharedPluginScene");
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Code", "EditorPlugins", "Scene"));

        // the runtime headers include the terrain shaders' shared headers, which include the engine's
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Data", "Base"));
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Data", "Plugins"));
        PlasmaPackageSdk.AddPackagePluginImport(this, context, "Source/TerrainPlugin", "plTerrainPlugin");
    }
}
