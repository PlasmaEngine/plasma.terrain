// #pl-version 1

using PlasmaBuild.Core.Configuration;
using PlasmaBuild.Core.Rules;

public class PlasmaTerrainWorkspace : WorkspaceRules
{
    public PlasmaTerrainWorkspace(BuildContext context) : base(context)
    {
        TargetNames.Add("TerrainPlugin");

        // Android builds the runtime plugin only.
        if (context.Platform != TargetPlatform.Android)
        {
            TargetNames.Add("EditorPluginTerrain");
            TargetNames.Add("EnginePluginTerrain");
            TargetNames.Add("EditorPluginTerrainMcp");
            TargetNames.Add("TerrainTest");
        }
    }
}
