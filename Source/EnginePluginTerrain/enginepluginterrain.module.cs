using System.IO;
using PlasmaBuild.Core.Configuration;
using PlasmaBuild.Core.Rules;

public class EnginePluginTerrainModule : ModuleRules
{
    public EnginePluginTerrainModule(BuildContext context) : base(context)
    {
        PlasmaPackageSdk.ConfigurePackageModule(this, context, "Source/EnginePluginTerrain", "EnginePluginTerrainPCH.h",
            "BUILDSYSTEM_BUILDING_ENGINEPLUGINTERRAIN_LIB");

        PlasmaPackageSdk.AddImportLibrary(this, context, "EditorEngineProcessFramework");
        // the runtime headers include the terrain shaders' shared headers, which include the engine's
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Data", "Base"));
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Data", "Plugins"));
        PlasmaPackageSdk.AddPackagePluginImport(this, context, "Source/TerrainPlugin", "plTerrainPlugin");
    }
}
