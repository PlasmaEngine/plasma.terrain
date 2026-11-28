using System;
using System.IO;
using PlasmaBuild.Core.Configuration;
using PlasmaBuild.Core.Rules;

public class EditorPluginTerrainMcpModule : ModuleRules
{
    public EditorPluginTerrainMcpModule(BuildContext context) : base(context)
    {
        PlasmaPackageSdk.ConfigurePackageModule(this, context, "Source/EditorPluginTerrainMcp",
            "EditorPluginTerrainMcpPCH.h", "BUILDSYSTEM_BUILDING_EDITORPLUGINTERRAINMCP_LIB");

        PlasmaPackageSdk.ConfigureEditorSdkConsumer(this, context);
        PlasmaPackageSdk.AddImportLibrary(this, context, "plEditorUi");
        PlasmaPackageSdk.AddImportLibrary(this, context, "plGameUiPlugin");
        PlasmaPackageSdk.AddImportLibrary(this, context, "plEditorPluginScene");
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Code", "EditorPlugins", "Scene"));
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Data", "Base"));
        PrivateIncludePaths.Add(Path.Combine(PlasmaPackageSdk.Root, "Data", "Plugins"));
        PlasmaPackageSdk.AddPackagePluginImport(this, context, "Source/TerrainPlugin", "plTerrainPlugin");
        PlasmaPackageSdk.AddPackagePluginImport(this, context, "Source/EditorPluginTerrain", "plEditorPluginTerrain");

        // the MCP package is a build-time sibling; at run time this plugin is only loaded when it is present
        var overridden = Environment.GetEnvironmentVariable("PLASMA_PACKAGE_PATH");
        var searchRoot = string.IsNullOrWhiteSpace(overridden)
            ? Directory.GetParent(Path.GetFullPath(context.ProjectRoot)).FullName
            : Path.GetFullPath(overridden);
        var mcpRoot = Path.Combine(searchRoot, "plasma.mcp");

        PublicIncludePaths.Add(Path.Combine(mcpRoot, "Source"));
        PublicLibraries.Add(Path.Combine(mcpRoot, "Bin", $"{context.Platform}_x64_{context.Configuration}", "plEditorPluginPlasmaMcp.lib"));
    }
}
