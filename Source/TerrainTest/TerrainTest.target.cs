using System.IO;
using PlasmaBuild.Core.Configuration;
using PlasmaBuild.Core.Rules;

public class TerrainTestTarget : TargetRules
{
    public TerrainTestTarget(BuildContext context) : base(context)
    {
        Type = TargetType.Executable;
        OutputName = "TerrainTest";
        // Kept out of the package binary directory, which is what installs and publishes draw from. The
        // test finds the engine DLLs through PATH.
        OutputDirectory = Path.Combine(context.ProjectRoot, "Bin", "Tests", $"{context.Platform}_x64_{context.Configuration}");
        UsePCHFiles = true;
        UseUnityBuild = true;
        UseAdaptiveUnityBuild = true;
        UseIncrementalLinking = true;
        GenerateDebugInfo = true;

        TargetDependencies.Add("TerrainPlugin");
        ExtraModules.Add("TerrainTestModule");
    }
}
